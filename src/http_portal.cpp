// SPDX-License-Identifier: GPL-3.0-or-later
#include "umbrellanet/http_portal.hpp"
#include "umbrellanet/admin_ui_html.hpp"
#include "umbrellanet/reweb_bg.hpp"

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

std::string trim_ascii(std::string_view s) {
    std::size_t b = 0;
    std::size_t e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return std::string(s.substr(b, e - b));
}

bool is_valid_regweb_id(std::string_view s) {
    if (s.empty() || s.size() > 14u) return false;
    for (unsigned char c : s) {
        if (c <= 0x20u || c >= 0x7Fu) return false;
        if (c == '<' || c == '>' || c == '"' || c == '&' || c == '@') return false;
    }
    return true;
}

bool is_valid_regweb_password(std::string_view s) {
    if (s.empty() || s.size() > 14u) return false;
    for (unsigned char c : s) {
        if (c < 0x20u || c >= 0x7Fu) return false;
    }
    return true;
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
                       LogCallback log,
                       AdminApiHandler admin_handler)
    : opts_(opts),
      world_(world),
      status_provider_(std::move(status_provider)),
      admin_handler_(std::move(admin_handler)),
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
    std::string auth_hdr;
    std::string admin_tok_hdr;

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
        } else if (key == "authorization") {
            auth_hdr = val;
        } else if (key == "x-admin-token") {
            admin_tok_hdr = val;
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
    dispatch_request(conn_id, method, target, host_hdr, user_agent, auth_hdr, admin_tok_hdr, body);
}

bool HttpPortal::is_admin_authorized(std::string_view query,
                                     std::string_view auth_hdr,
                                     std::string_view admin_tok_hdr) const {
    if (opts_.admin_token.empty()) return true;

    auto ct_eq = [](std::string_view a, std::string_view b) noexcept {
        if (a.size() != b.size()) return false;
        unsigned char diff = 0;
        for (std::size_t i = 0; i < a.size(); ++i) {
            diff |= static_cast<unsigned char>(a[i] ^ b[i]);
        }
        return diff == 0;
    };

    if (!admin_tok_hdr.empty() && ct_eq(trim_ascii(admin_tok_hdr), opts_.admin_token)) {
        return true;
    }
    if (auth_hdr.size() > 7u) {
        std::string pfx(auth_hdr.substr(0, 7u));
        for (char& c : pfx) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (pfx == "bearer " && ct_eq(trim_ascii(auth_hdr.substr(7u)), opts_.admin_token)) {
            return true;
        }
    }
    if (!query.empty()) {
        auto kv = parse_form_kv(query);
        if (auto it = kv.find("token"); it != kv.end() && ct_eq(it->second, opts_.admin_token)) {
            return true;
        }
    }
    return false;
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
                                  std::string_view auth_hdr,
                                  std::string_view admin_tok_hdr,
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
    if (path == "/players" || path == "/players/") {
        const std::string html = build_players_dashboard_html();
        send_http(conn_id, 200, "OK", "text/html; charset=utf-8", html, false);
        return;
    }
    if (path == "/admin" || path == "/admin/") {
        const std::string html = build_admin_dashboard_html();
        send_http(conn_id, 200, "OK", "text/html; charset=utf-8", html, false);
        return;
    }
    if (path.starts_with("/api/admin/")) {
        if (!is_admin_authorized(query, auth_hdr, admin_tok_hdr)) {
            send_http(conn_id, 401, "Unauthorized", "application/json", "{\"ok\":false,\"error\":\"unauthorized\"}\n", false);
            return;
        }
        if (!admin_handler_) {
            send_http(conn_id, 501, "Not Implemented", "application/json", "{\"ok\":false,\"error\":\"admin_unavailable\"}\n", false);
            return;
        }
        const AdminApiResponse resp = admin_handler_(method, path, query, body);
        const char* st_txt = (resp.status_code == 200)   ? "OK"
                             : (resp.status_code == 400) ? "Bad Request"
                             : (resp.status_code == 404) ? "Not Found"
                                                         : "Error";
        send_http(conn_id, resp.status_code, st_txt, "application/json", resp.body, false);
        return;
    }

    if (path == "/reweb/bg.png") {
        const std::string hdr =
            "HTTP/1.0 200 OK\r\nContent-Type: image/png\r\nContent-Length: " +
            std::to_string(sizeof(kRewebBgPng)) + "\r\nConnection: close\r\n\r\n";
        tcp_.send(conn_id, std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(hdr.data()), hdr.size()));
        tcp_.send(conn_id, std::span<const std::uint8_t>(kRewebBgPng, sizeof(kRewebBgPng)));
        tcp_.close_after_write(conn_id);
        return;
    }

    // --- US & PAL Mini-Browser Notice Board, Rankings & Account Portal (regweb.reo.capcom.sf.yav4.com/reweb/*) ---
    if (path == "/reweb/index.jsp" || path == "/reweb/" || path == "/") {
        const std::string html =
            "<HTML><HEAD><TITLE>UmbrellaNet Notice Board &amp; Portal</TITLE></HEAD>"
            "<!--<GAME-STYLE>\"BACK=ON:AMUSA_MENU_BACK\"</GAME-STYLE>-->"
            "<BODY BGCOLOR=\"#000000\" TEXT=\"#FFFFFF\" LINK=\"#66CCFF\" VLINK=\"#66CCFF\">"
            "<CENTER><IMG SRC=\"http://regweb.reo.capcom.sf.yav4.com/reweb/bg.png\" WIDTH=\"256\" HEIGHT=\"112\"><BR>"
            "<H3>UMBRELLANET NOTICE BOARD &amp; PORTAL</H3>"
            "<P><A HREF=\"/reweb/signup\">[ Account Setup ]</A> | "
            "<A HREF=\"/reweb/rankings/f1/DATABASE.HTM\">[ Outbreak Rankings ]</A> | "
            "<A HREF=\"/reweb/rankings/f2/DATABASE.HTM\">[ File #2 Rankings ]</A></P>"
            "<P>Create or update your Resident Evil Outbreak SNAP login:</P>"
            "<FORM METHOD=\"POST\" ACTION=\"/reweb/register\">"
            "<TABLE BORDER=\"0\" CELLPADDING=\"4\">"
            "<TR><TD>User ID:</TD><TD><!--INPUT-ID-->"
            "<INPUT TYPE=\"TEXT\" NAME=\"username\" SIZE=\"16\" MAXLENGTH=\"14\"></TD></TR>"
            "<TR><TD>Password:</TD><TD><!--INPUT-PWD-->"
            "<INPUT TYPE=\"PASSWORD\" NAME=\"password\" SIZE=\"16\" MAXLENGTH=\"14\"></TD></TR>"
            "<TR><TD COLSPAN=\"2\" ALIGN=\"CENTER\">"
            "<INPUT TYPE=\"SUBMIT\" NAME=\"submit\" VALUE=\"Save Account\"></TD></TR>"
            "</TABLE></FORM>"
            "<P><A HREF=\"AMUSA_MENU_BACK\">Return to Menu</A></P>"
            "</CENTER></BODY></HTML>";
        send_http(conn_id, 200, "OK", "text/html", html, true);
        return;
    }
    if (path == "/reweb/signup") {
        const std::string html =
            "<HTML><HEAD><TITLE>UmbrellaNet Account Registration</TITLE></HEAD>"
            "<!--<GAME-STYLE>\"BACK=ON:AMUSA_MENU_BACK\"</GAME-STYLE>-->"
            "<BODY BGCOLOR=\"#000000\" TEXT=\"#FFFFFF\" LINK=\"#66CCFF\" VLINK=\"#66CCFF\">"
            "<CENTER><IMG SRC=\"http://regweb.reo.capcom.sf.yav4.com/reweb/bg.png\" WIDTH=\"256\" HEIGHT=\"112\"><BR>"
            "<H3>UMBRELLANET ACCOUNT SETUP</H3>"
            "<P>Register a new SNAP User ID or update your password:</P>"
            "<FORM METHOD=\"POST\" ACTION=\"/reweb/register\">"
            "<TABLE BORDER=\"0\" CELLPADDING=\"4\">"
            "<TR><TD>User ID:</TD><TD><!--INPUT-ID-->"
            "<INPUT TYPE=\"TEXT\" NAME=\"username\" SIZE=\"16\" MAXLENGTH=\"14\"></TD></TR>"
            "<TR><TD>Password:</TD><TD><!--INPUT-PWD-->"
            "<INPUT TYPE=\"PASSWORD\" NAME=\"password\" SIZE=\"16\" MAXLENGTH=\"14\"></TD></TR>"
            "<TR><TD COLSPAN=\"2\" ALIGN=\"CENTER\">"
            "<INPUT TYPE=\"SUBMIT\" NAME=\"submit\" VALUE=\"Save Account\"></TD></TR>"
            "</TABLE></FORM>"
            "<P><A HREF=\"/reweb/index.jsp\">Notice Board &amp; Rankings</A> | "
            "<A HREF=\"AMUSA_MENU_BACK\">Return to Menu</A></P>"
            "</CENTER></BODY></HTML>";
        send_http(conn_id, 200, "OK", "text/html", html, true);
        return;
    }
    if (path == "/reweb/rankings" || path == "/reweb/rankings/") {
        const std::string html =
            "<HTML><HEAD><TITLE>UmbrellaNet Rankings</TITLE></HEAD>"
            "<!--<GAME-STYLE>\"BACK=ON:AMUSA_MENU_BACK\"</GAME-STYLE>-->"
            "<BODY BGCOLOR=\"#000000\" TEXT=\"#FFFFFF\" LINK=\"#66CCFF\"><CENTER>"
            "<H3>UMBRELLANET SURVIVOR RANKINGS</H3>"
            "<P><A HREF=\"/reweb/rankings/f1/DATABASE.HTM\">Resident Evil Outbreak (File #1)</A></P>"
            "<P><A HREF=\"/reweb/rankings/f2/DATABASE.HTM\">Resident Evil Outbreak File #2</A></P>"
            "<P><A HREF=\"/reweb/index.jsp\">Back to Notice Board</A> | "
            "<A HREF=\"AMUSA_MENU_BACK\">Return to Menu</A></P>"
            "</CENTER></BODY></HTML>";
        send_http(conn_id, 200, "OK", "text/html", html, true);
        return;
    }
    if (path.starts_with("/reweb/rankings/f1") || path.starts_with("/reweb/rankings/f2")) {
        const bool is_f2 = path.starts_with("/reweb/rankings/f2");
        const std::string_view pfx = is_f2 ? "/reweb/rankings/f2" : "/reweb/rankings/f1";
        std::string_view sub = path.substr(pfx.size());
        if (!sub.empty() && sub.front() == '/') sub.remove_prefix(1);
        if (sub.empty()) sub = "DATABASE.HTM";
        const std::string html = world_.render_database_page(
            is_f2 ? GameTitle::File2 : GameTitle::File1,
            sub,
            is_f2 ? "/reweb/rankings/f2/" : "/reweb/rankings/f1/",
            "/reweb/index.jsp");
        send_http(conn_id, 200, "OK", "text/html", html, true);
        return;
    }
    if (path == "/reweb/register") {
        auto kv = parse_form_kv(method == "POST" ? body : query);
        const std::string user = trim_ascii(kv["username"]);
        const std::string pass = kv["password"];
        if (!is_valid_regweb_id(user) || !is_valid_regweb_password(pass)) {
            send_http(conn_id,
                      200,
                      "OK",
                      "text/html",
                      "<HTML><HEAD><TITLE>Registration Error</TITLE></HEAD>"
                      "<!--<GAME-STYLE>\"BACK=ON:AMUSA_MENU_BACK\"</GAME-STYLE>-->"
                      "<BODY BGCOLOR=\"#000000\" TEXT=\"#FF6666\" LINK=\"#66CCFF\"><CENTER>"
                      "<P>Enter a valid ASCII User ID (1-14 chars, no spaces) and Password (1-14 chars).</P>"
                      "<P><A HREF=\"/reweb/index.jsp\">Back</A></P>"
                      "<P><A HREF=\"AMUSA_MENU_BACK\">Return to Menu</A></P>"
                      "</CENTER></BODY></HTML>",
                      true);
            return;
        }
        if (const AccountRecord* existing = world_.find_account_by_name(user); existing && existing->banned) {
            send_http(conn_id,
                      200,
                      "OK",
                      "text/html",
                      "<HTML><BODY BGCOLOR=\"#000000\" TEXT=\"#FF6666\" LINK=\"#66CCFF\"><CENTER>"
                      "<P>This account has been suspended by an administrator.</P>"
                      "<P><A HREF=\"AMUSA_MENU_BACK\">Return to Menu</A></P>"
                      "</CENTER></BODY></HTML>",
                      true);
            return;
        }
        if (opts_.account_db_callback && !opts_.account_db_callback(user, pass, true)) {
            send_http(conn_id,
                      200,
                      "OK",
                      "text/html",
                      "<HTML><BODY BACKGROUND=\"/reweb/bg.png\" BGCOLOR=\"#000000\" TEXT=\"#FF6666\"><CENTER>"
                      "<P>Account error: invalid name/password or wrong password for existing account.</P>"
                      "<A HREF=\"/reweb/index.jsp\">Back</A></CENTER></BODY></HTML>",
                      true);
            return;
        }
        world_.register_or_update_account(user, pass);
        // Verified against SLUS_207.65 (0x005ACE5C, 0x005AD0EC..0x005AD154, 0x00597024..0x00597124),
        // SLUS_209.84 (0x005C726C..0x005C72D4), and SLES_533.19 (0x005E7514..0x005E7564):
        // 1. <!--AM-USA-COMP-SIGNUP--> sets gHtml->pageKind = 37 (0x25) without opening the JP modal.
        // 2. <!--INPUT-IDS-->{user}<!--INPUT-IDE--> triggers keyword 9: Html_Comment computes
        //    s1 = gHtml->cur + 10 + 2 = gHtml->cur + 12 (skipping exact 12B "INPUT-IDS-->") up to
        //    strstr(cur, "<!--INPUT-IDE-->") and calls Form_SetLoginId(buf) -> writes 0x008A6540 / 0x008A6950.
        // 3. Clicking <A HREF="AMUSA_GAME_BACK"> sets exit_code (0x0067DA98) = 2, causing 0x00608488..0x006086CC
        //    to copy 0x008A6540 -> 0x0038D800 + 0x008A64F0, save to Memory Card, and unlock "Go Online".
        const std::string escaped_u = html_escape(user);
        const std::string html =
            "<HTML><HEAD><!--AM-USA-COMP-SIGNUP--><!--INPUT-IDS-->" +
            user +
            "<!--INPUT-IDE-->"
            "<TITLE>Account Saved</TITLE></HEAD>"
            "<!--<GAME-STYLE>\"BACK=ON:AMUSA_MENU_BACK\"</GAME-STYLE>-->"
            "<BODY BGCOLOR=\"#000000\" TEXT=\"#FFFFFF\" LINK=\"#66FF99\"><CENTER>"
            "<IMG SRC=\"http://regweb.reo.capcom.sf.yav4.com/reweb/bg.png\" WIDTH=\"256\" HEIGHT=\"112\"><BR>"
            "<H3>ACCOUNT SAVED</H3>"
            "<P>User ID: " +
            escaped_u +
            "</P>"
            "<P><A HREF=\"AMUSA_GAME_BACK\">Continue to Login</A></P>"
            "<P><A HREF=\"AMUSA_MENU_BACK\">Return to Menu</A></P>"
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
                if (opts_.account_db_callback && !opts_.account_db_callback(user, pass, opts_.auto_register_on_login)) {
                    const std::string err_html =
                        "<html><head><!--CRS-error--></head>"
                        "<!--<CSV>\"102-0002\",\"Invalid ID or password\",</CSV>--></html>";
                    send_http(conn_id, 200, "OK", "text/html; charset=EUC-JP", err_html, true);
                    return;
                }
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
