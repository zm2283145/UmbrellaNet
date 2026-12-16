// SPDX-License-Identifier: GPL-3.0-or-later
#include "umbrellanet/http_portal.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>
#include <sstream>

namespace umbrellanet {

namespace {

std::string url_decode(std::string_view in) {
    std::string out;
    out.reserve(in.size());
    for (std::size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '+') {
            out.push_back(' ');
        } else if (in[i] == '%' && i + 2 < in.size()) {
            auto hex = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
                if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
                return -1;
            };
            const int hi = hex(in[i + 1]);
            const int lo = hex(in[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
            out.push_back(in[i]);
        } else {
            out.push_back(in[i]);
        }
    }
    return out;
}

std::map<std::string, std::string> parse_form_kv(std::string_view qs) {
    std::map<std::string, std::string> kv;
    std::size_t start = 0;
    while (start < qs.size()) {
        const std::size_t amp = qs.find('&', start);
        const std::string_view pair = (amp == std::string_view::npos) ? qs.substr(start) : qs.substr(start, amp - start);
        const std::size_t eq = pair.find('=');
        if (eq != std::string_view::npos) {
            kv[url_decode(pair.substr(0, eq))] = url_decode(pair.substr(eq + 1));
        } else if (!pair.empty()) {
            kv[url_decode(pair)] = "";
        }
        if (amp == std::string_view::npos) break;
        start = amp + 1;
    }
    return kv;
}

std::string html_escape(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
        case '&': out.append("&amp;"); break;
        case '<': out.append("&lt;"); break;
        case '>': out.append("&gt;"); break;
        case '"': out.append("&quot;"); break;
        default: out.push_back(c); break;
        }
    }
    return out;
}

}  // namespace

HttpPortal::HttpPortal(const ServerOptions& opts,
                       WorldState& world,
                       StatusJsonProvider status_provider,
                       LogCallback log)
    : opts_(opts),
      world_(world),
      status_provider_(std::move(status_provider)),
      log_(std::move(log)),
      f1_lbs_port_(opts.f1_lbs_tcp_port),
      f2_lbs_port_(opts.f2_lbs_tcp_port) {}

bool HttpPortal::start(std::uint32_t bind_ip_host, std::uint16_t port, std::string* error) {
    return tcp_.listen(bind_ip_host, port, error);
}

void HttpPortal::stop() {
    tcp_.stop();
    conns_.clear();
}

void HttpPortal::poll(int timeout_ms) {
    TcpListener::Handlers h;
    h.on_connect = [this](std::uint32_t cid, std::uint32_t) { conns_[cid] = HttpConn{}; };
    h.on_data = [this](std::uint32_t cid, std::span<const std::uint8_t> b) { on_data(cid, b); };
    h.on_disconnect = [this](std::uint32_t cid) { conns_.erase(cid); };
    tcp_.poll(timeout_ms, h);
}

void HttpPortal::on_data(std::uint32_t conn_id, std::span<const std::uint8_t> bytes) {
    auto it = conns_.find(conn_id);
    if (it == conns_.end() || it->second.handled) return;
    HttpConn& hc = it->second;
    hc.rx.append(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (hc.rx.size() > 65536u) {
        tcp_.abort(conn_id);
        conns_.erase(conn_id);
        return;
    }

    const std::size_t hdr_end = hc.rx.find("\r\n\r\n");
    if (hdr_end == std::string::npos) return;

    std::size_t content_len = 0;
    std::string host_hdr;
    std::string user_agent;

    std::istringstream iss(hc.rx.substr(0, hdr_end));
    std::string req_line;
    std::getline(iss, req_line);
    if (!req_line.empty() && req_line.back() == '\r') req_line.pop_back();

    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string key = line.substr(0, colon);
        for (char& c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        std::size_t vstart = colon + 1;
        while (vstart < line.size() && line[vstart] == ' ') ++vstart;
        const std::string val = line.substr(vstart);
        if (key == "content-length") {
            content_len = static_cast<std::size_t>(std::strtoul(val.c_str(), nullptr, 10));
        } else if (key == "host") {
            host_hdr = val;
        } else if (key == "user-agent") {
            user_agent = val;
        }
    }

    if (hc.rx.size() < hdr_end + 4u + content_len) return;
    hc.handled = true;

    const std::size_t sp1 = req_line.find(' ');
    const std::size_t sp2 = (sp1 == std::string::npos) ? std::string::npos : req_line.find(' ', sp1 + 1);
    if (sp1 == std::string::npos || sp2 == std::string::npos) {
        send_http(conn_id, 400, "Bad Request", "text/plain", "Bad Request", true);
        return;
    }

    const std::string method = req_line.substr(0, sp1);
    const std::string target = req_line.substr(sp1 + 1, sp2 - sp1 - 1);
    const std::string body = hc.rx.substr(hdr_end + 4u, content_len);
    dispatch_request(conn_id, method, target, host_hdr, user_agent, body);
}

void HttpPortal::send_http(std::uint32_t conn_id,
                           int status_code,
                           std::string_view status_text,
                           std::string_view content_type,
                           std::string_view body,
                           bool force_http10) {
    std::ostringstream oss;
    oss << (force_http10 ? "HTTP/1.0 " : "HTTP/1.1 ") << status_code << ' ' << status_text << "\r\n"
        << "Content-Type: " << content_type << "\r\n"
        << "Content-Length: " << body.size() << "\r\n"
        << "Connection: close\r\n\r\n"
        << body;
    const std::string wire = oss.str();
    tcp_.send(conn_id, std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(wire.data()), wire.size()));
    tcp_.close_after_write(conn_id);
}

void HttpPortal::dispatch_request(std::uint32_t conn_id,
                                  std::string_view method,
                                  std::string_view target,
                                  std::string_view /*host_hdr*/,
                                  std::string_view user_agent,
                                  std::string_view body) {
    const std::size_t qpos = target.find('?');
    const std::string_view path = (qpos == std::string_view::npos) ? target : target.substr(0, qpos);
    const std::string_view query = (qpos == std::string_view::npos) ? std::string_view{} : target.substr(qpos + 1);
    const bool ps2_http10 =
        (user_agent.find("open sesame") != std::string_view::npos) ||
        (user_agent.find("KDDI") != std::string_view::npos);

    if (log_ && opts_.verbose_wire_log) {
        log_("[http] " + std::string(method) + " " + std::string(target));
    }

    if (path == "/healthz") {
        send_http(conn_id, 200, "OK", "text/plain", "ok\n", ps2_http10);
        return;
    }
    if (path == "/api/status") {
        const std::string json = status_provider_ ? status_provider_() : "{}";
        send_http(conn_id, 200, "OK", "application/json", json, ps2_http10);
        return;
    }

    // --- US & PAL Mini-Browser Account Registration (regweb.reo.capcom.sf.yav4.com/reweb/index.jsp) ---
    if (path == "/reweb/index.jsp" || path == "/reweb/" || path == "/") {
        const std::string html =
            "<HTML><HEAD><TITLE>UmbrellaNet Account Registration</TITLE></HEAD>"
            "<BODY BGCOLOR=\"#000000\" TEXT=\"#FFFFFF\" LINK=\"#66CCFF\">"
            "<CENTER><H3>UMBRELLANET ACCOUNT PORTAL</H3>"
            "<P>Create or update your Resident Evil Outbreak SNAP login:</P>"
            "<FORM ACTION=\"/reweb/register\" METHOD=\"POST\">"
            "<TABLE BORDER=\"0\" CELLPADDING=\"4\">"
            "<TR><TD>User ID:</TD><TD><!--INPUT-ID-->"
            "<INPUT TYPE=\"TEXT\" NAME=\"username\" SIZE=\"16\" MAXLENGTH=\"14\"></TD></TR>"
            "<TR><TD>Password:</TD><TD><!--INPUT-PWD-->"
            "<INPUT TYPE=\"PASSWORD\" NAME=\"password\" SIZE=\"16\" MAXLENGTH=\"14\"></TD></TR>"
            "<TR><TD COLSPAN=\"2\" ALIGN=\"CENTER\">"
            "<INPUT TYPE=\"SUBMIT\" NAME=\"submit\" VALUE=\"Save Account\"></TD></TR>"
            "</TABLE></FORM></CENTER></BODY></HTML>";
        send_http(conn_id, 200, "OK", "text/html", html, true);
        return;
    }
    if (path == "/reweb/register") {
        auto kv = parse_form_kv(method == "POST" ? body : query);
        const std::string user = kv["username"];
        const std::string pass = kv["password"];
        if (user.empty() || pass.empty()) {
            send_http(conn_id,
                      200,
                      "OK",
                      "text/html",
                      "<HTML><BODY BGCOLOR=\"#000000\" TEXT=\"#FF6666\"><CENTER>"
                      "<P>Username and password are required (1-14 chars).</P>"
                      "<A HREF=\"/reweb/index.jsp\">Back</A></CENTER></BODY></HTML>",
                      true);
            return;
        }
        world_.register_or_update_account(user, pass);
        // lbs://exit?user-id=...&connection-id=... auto-populates the PS2 SNAP credential buffer and exits browser!
        const std::string escaped_u = html_escape(user);
        const std::string escaped_p = html_escape(pass);
        const std::string html =
            "<HTML><HEAD><!--COMP-SIGNUP-->"
            "<META HTTP-EQUIV=\"REFRESH\" CONTENT=\"1;URL=lbs://exit?user-id=" +
            escaped_u + "&connection-id=" + escaped_p + "\"></HEAD>"
            "<BODY BGCOLOR=\"#000000\" TEXT=\"#66FF99\"><CENTER>"
            "<H3>Account Saved</H3><P>User: " +
            escaped_u + "</P>"
            "<A HREF=\"lbs://exit?user-id=" +
            escaped_u + "&connection-id=" + escaped_p + "\">Return to Game Login</A>"
            "</CENTER></BODY></HTML>";
        send_http(conn_id, 200, "OK", "text/html", html, true);
        return;
    }

    // --- JP KDDI MMBB CRS Portal (/00000002/... File 1, /00000010/... File 2) ---
    const bool is_f1_crs = path.starts_with("/00000002/");
    const bool is_f2_crs = path.starts_with("/00000010/");
    if (is_f1_crs || is_f2_crs) {
        const GameTitle game = is_f1_crs ? GameTitle::File1 : GameTitle::File2;
        const std::string dir = is_f1_crs ? "/00000002" : "/00000010";
        const std::string_view leaf = path.substr(dir.size());

        if (leaf == "/CRS-top.jsp" || leaf == "/CRS-login.jsp" || leaf == "/login.php") {
            if (method == "POST") {
                auto kv = parse_form_kv(body);
                const std::string user = kv["username"];
                const std::string pass = kv["password"];
                const auto auth = world_.authenticate(user, pass, opts_.auto_register_on_login);
                if (!auth.account) {
                    const std::string err_html =
                        "<html><head><!--CRS-error--></head>"
                        "<!--<CSV>\"102-0002\",\"Invalid ID or password\",</CSV>--></html>";
                    send_http(conn_id, 200, "OK", "text/html; charset=EUC-JP", err_html, true);
                    return;
                }
                const std::string sess8 = world_.issue_jp_web_session(auth.account->user_id, game);
                std::string url_prefix = "http://" + opts_.public_ip;
                if (tcp_.port() != 80u) url_prefix += ":" + std::to_string(tcp_.port());
                url_prefix += dir;
                // CRITICAL: <!--CRS-game-start--> and <!--<CSV>...</CSV>--> MUST be in TWO SEPARATE HTML comments!
                const std::string start_html =
                    "<html><head><!--CRS-game-start-->"
                    "<META HTTP-EQUIV=Content-Type CONTENT=text/html;CHARSET=EUC-JP></head>"
                    "<!--<CSV>\n"
                    "\"OK\",\n"
                    "\"" +
                    sess8 + "\",\n"
                    "\"" +
                    url_prefix + "/CRS-lbs-info-get.jsp\",\n"
                    "\"" +
                    url_prefix + "/CRS-game-end.jsp\",\n"
                    "</CSV>--></html>";
                send_http(conn_id, 200, "OK", "text/html; charset=EUC-JP", start_html, true);
                return;
            }

            const std::string form_html =
                "<html><head><!--CRS-top--><!--INP-LOGIN-->"
                "<META HTTP-EQUIV=Content-Type CONTENT=text/html;CHARSET=EUC-JP></head>"
                "<body><center><h3>UmbrellaNet KDDI Portal</h3>"
                "<form method=\"post\" action=\"" +
                dir + "/CRS-login.jsp\">"
                "ID: <!--INPUT-ID--><input type=\"text\" name=\"username\" size=\"14\" maxlength=\"14\"><br>"
                "PW: <!--INPUT-PWD--><input type=\"password\" name=\"password\" size=\"14\" maxlength=\"14\"><br>"
                "<input type=\"submit\" value=\"Login\">"
                "</form></center></body></html>";
            send_http(conn_id, 200, "OK", "text/html; charset=EUC-JP", form_html, true);
            return;
        }

        if (leaf == "/CRS-lbs-info-get.jsp" || leaf == "/enterareas.html") {
            auto kv = parse_form_kv(method == "POST" ? body : query);
            const std::string sess8 = kv["connection-id"];
            if (!sess8.empty() && !world_.find_jp_web_session(sess8)) {
                const std::string err_html =
                    "<html><head><!--CRS-lbs-info-get--></head>"
                    "<!--<CSV>\"NG\",\"Session expired\",</CSV>--></html>";
                send_http(conn_id, 200, "OK", "text/html; charset=EUC-JP", err_html, true);
                return;
            }
            const std::uint16_t lbs_port = (game == GameTitle::File1) ? f1_lbs_port_ : f2_lbs_port_;
            const std::string endpoint = opts_.public_ip + ":" + std::to_string(lbs_port);
            std::string csv_html;
            if (game == GameTitle::File1) {
                csv_html =
                    "<html><head><!--CRS-lbs-info-get--></head>"
                    "<!--<CSV>\n"
                    "\"OK\",\n"
                    "\"" +
                    endpoint + "\",\"0\",\"999\",\"0ad601082008,EAST TOWN,1\",\"<BODY>Scenario Mode Server<END>\",\" \",\n"
                    "\"" +
                    endpoint + "\",\"0\",\"999\",\"0ad601082008,WEST TOWN,2\",\"<BODY>Free Mode Server<END>\",\" \",\n"
                    "</CSV>--></html>";
            } else {
                csv_html =
                    "<html><head><!--CRS-lbs-info-get--></head>"
                    "<!--<CSV>\n"
                    "\"OK\",\n"
                    "\"" +
                    endpoint + "\",\"0\",\"999\",\"0ad601082008,UMBRELLA SERVER\",\"<BODY>Outbreak File 2 Server<END>\",\" \",\n"
                    "</CSV>--></html>";
            }
            send_http(conn_id, 200, "OK", "text/html; charset=EUC-JP", csv_html, true);
            return;
        }

        if (leaf == "/CRS-game-end.jsp") {
            const std::string end_html =
                "<html><head><!--CRS-game-end--></head>"
                "<!--<CSV>\"OK\",</CSV>--></html>";
            send_http(conn_id, 200, "OK", "text/html; charset=EUC-JP", end_html, true);
            return;
        }
    }

    send_http(conn_id, 404, "Not Found", "text/plain", "Not Found\n", ps2_http10);
}

}  // namespace umbrellanet
