// SPDX-License-Identifier: GPL-3.0-or-later
#include "umbrellanet/app01_gate.hpp"
#include "umbrellanet/crypto.hpp"

#include <algorithm>
#include <cstring>

namespace umbrellanet {

namespace {
// SLUS_207.65 app01 state 1 (0x001F6284..0x001F6318) checks Ave_TcpStat(sock) == 4 (ESTABLISHED)
// BEFORE draining the TCP receive buffer. Keep the socket ESTABLISHED after sending (0x02, 0x10, 0x04..0x07)
// so the PS2 reads the reply and closes from its side (~17 ms later); 5000 ms cleans up stalled peers.
constexpr std::uint64_t kClientCloseGraceMs = 5000u;
}  // namespace

App01Gate::App01Gate(const ServerOptions& opts, WorldState& world, LogCallback log)
    : opts_(opts), world_(world), log_(std::move(log)) {}

bool App01Gate::start(std::uint32_t bind_ip_host, std::uint16_t port, std::string* error) {
    return tcp_.listen(bind_ip_host, port, error);
}

void App01Gate::stop() {
    tcp_.stop();
    sessions_.clear();
}

void App01Gate::poll(int timeout_ms) {
    TcpListener::Handlers h;
    h.on_connect = [this](std::uint32_t cid, std::uint32_t pip) { on_connect(cid, pip); };
    h.on_data = [this](std::uint32_t cid, std::span<const std::uint8_t> b) { on_data(cid, b); };
    h.on_disconnect = [this](std::uint32_t cid) { on_disconnect(cid); };
    tcp_.poll(timeout_ms, h);

    const std::uint64_t now = steady_millis();
    std::vector<std::uint32_t> expired;
    for (auto& [cid, sess] : sessions_) {
        if (sess.close_at_ms != 0 && now >= sess.close_at_ms) {
            sess.close_at_ms = 0;
            expired.push_back(cid);
        }
    }
    for (std::uint32_t cid : expired) {
        tcp_.close_after_write(cid);
    }
}

void App01Gate::on_connect(std::uint32_t conn_id, std::uint32_t peer_ip) {
    ClientSession sess;
    sess.conn_id = conn_id;
    sess.peer_ip = peer_ip;
    sess.salt = static_cast<std::uint16_t>(0x4B00u + (conn_id & 0x0FFFu));
    sess.server_seq = 1u;
    auto [it, _] = sessions_.emplace(conn_id, std::move(sess));

    if (log_ && opts_.verbose_wire_log) {
        log_("[app01] connect conn=" + std::to_string(conn_id) + " ip=" + format_ipv4(peer_ip));
    }
    // Server speaks first: (0x10, 0x01) Hello request (pkt_type=0x01, seq=1, body_len=0)
    send_packet(it->second, 0x01u, 0x10u, 0x01u, it->second.server_seq++, 0, {});
}

void App01Gate::on_disconnect(std::uint32_t conn_id) {
    sessions_.erase(conn_id);
    if (log_ && opts_.verbose_wire_log) {
        log_("[app01] disconnect conn=" + std::to_string(conn_id));
    }
}

void App01Gate::on_data(std::uint32_t conn_id, std::span<const std::uint8_t> bytes) {
    auto it = sessions_.find(conn_id);
    if (it == sessions_.end()) return;
    ClientSession& sess = it->second;
    sess.rx_buf.insert(sess.rx_buf.end(), bytes.begin(), bytes.end());

    while (sess.rx_buf.size() >= 8u) {
        const std::uint16_t body_len = read_u16_be(sess.rx_buf.data());
        if (body_len > 32768u) {
            tcp_.abort(conn_id);
            sessions_.erase(conn_id);
            return;
        }
        if (sess.rx_buf.size() < 8u + body_len) break;

        const std::uint8_t pkt_type = sess.rx_buf[2];
        const std::uint8_t major = sess.rx_buf[3];
        const std::uint8_t minor = sess.rx_buf[4];
        const std::uint8_t seq = sess.rx_buf[5];
        const auto status = static_cast<std::int8_t>(sess.rx_buf[6]);
        std::vector<std::uint8_t> body(sess.rx_buf.begin() + 8, sess.rx_buf.begin() + 8 + body_len);
        sess.rx_buf.erase(sess.rx_buf.begin(), sess.rx_buf.begin() + 8 + body_len);

        if (log_ && opts_.verbose_wire_log) {
            char hdr_desc[128];
            std::snprintf(hdr_desc,
                          sizeof(hdr_desc),
                          "[app01] RX conn=%u type=0x%02X cmd=(0x%02X,0x%02X) seq=%u len=%u ",
                          conn_id,
                          pkt_type,
                          major,
                          minor,
                          seq,
                          body_len);
            log_(std::string(hdr_desc) + hex_preview(body, 24));
        }
        handle_packet(sess, pkt_type, major, minor, seq, status, body);
        if (sessions_.find(conn_id) == sessions_.end()) return;
    }
}

void App01Gate::send_packet(ClientSession& sess,
                            std::uint8_t pkt_type,
                            std::uint8_t major,
                            std::uint8_t minor,
                            std::uint8_t seq,
                            std::int8_t status,
                            std::span<const std::uint8_t> body) {
    std::vector<std::uint8_t> frame;
    frame.reserve(8u + body.size());
    append_u16_be(frame, static_cast<std::uint16_t>(body.size()));
    frame.push_back(pkt_type);
    frame.push_back(major);
    frame.push_back(minor);
    frame.push_back(seq);
    frame.push_back(static_cast<std::uint8_t>(status));
    frame.push_back(0xFFu);
    frame.insert(frame.end(), body.begin(), body.end());

    if (log_ && opts_.verbose_wire_log) {
        char hdr_desc[128];
        std::snprintf(hdr_desc,
                      sizeof(hdr_desc),
                      "[app01] TX conn=%u type=0x%02X cmd=(0x%02X,0x%02X) seq=%u len=%zu ",
                      sess.conn_id,
                      pkt_type,
                      major,
                      minor,
                      seq,
                      body.size());
        log_(std::string(hdr_desc) + hex_preview(body, 24));
    }
    tcp_.send(sess.conn_id, frame);
}

std::string App01Gate::notice_body_for_path(std::string_view raw_path) const {
    std::string_view p = raw_path;
    if (p.starts_with("lbs://lbs/")) p.remove_prefix(10u);
    else if (p.starts_with("lbs://")) p.remove_prefix(6u);
    while (!p.empty() && p.front() == '/') p.remove_prefix(1u);

    // Language-indexed PAL (06/00..05/TOP_INFOR.HTM) and US (01/TOP_INFOR.HTM, 04/TOP_INFOR.HTM) notices
    if (p.find("TOP_INFOR") != std::string_view::npos) {
        if (p.starts_with("04/") || p.starts_with("06/")) return opts_.f2_top_infor;
        return opts_.f1_top_infor;
    }

    // Multi-page lbs://lbs/01/*, lbs://lbs/04/*, and PAL lbs://lbs/06[/00..05]/* DATABASE & RANK_* pages
    if (p.starts_with("01/") || p.starts_with("04/") || p.starts_with("06/")) {
        const bool is_f2 = !p.starts_with("01/");
        std::string link_prefix = is_f2 ? "lbs://lbs/04/" : "lbs://lbs/01/";
        std::string_view sub = p.substr(3u);
        if (p.starts_with("06/")) {
            // PAL SLES-53319 formats "lbs://lbs/06/%02d/DATABASE.HTM" (00=EN, 01=FR, 02=DE, 03=IT, 04=ES)
            const std::size_t slash = sub.find('/');
            if (slash != std::string_view::npos && slash <= 3u) {
                link_prefix = "lbs://lbs/06/" + std::string(sub.substr(0u, slash + 1u));
                sub.remove_prefix(slash + 1u);
            } else {
                link_prefix = "lbs://lbs/06/";
            }
        }
        if (sub.find("DATABASE") != std::string_view::npos || sub.find("RANK_") != std::string_view::npos) {
            std::string out = world_.render_database_page(
                is_f2 ? GameTitle::File2 : GameTitle::File1,
                sub,
                link_prefix,
                "mmbb://BACK_TO_MENU",
                is_f2 ? opts_.f2_database : opts_.f1_database);
            if (out.size() > 0x8000u) out.resize(0x8000u);  // Respect 32 KiB lbs:// buffer cap (0x001F5BD4 / 0x005F48B8)
            return out;
        }
    }
    return {};
}

void App01Gate::handle_packet(ClientSession& sess,
                              std::uint8_t pkt_type,
                              std::uint8_t major,
                              std::uint8_t minor,
                              std::uint8_t seq,
                              std::int8_t /*status*/,
                              std::span<const std::uint8_t> body) {
    // 1. (0x10, 0x01) Hello ACK -> send (0x10, 0x02) [u16_be salt]
    if (major == 0x10u && minor == 0x01u && pkt_type == 0x02u) {
        std::uint8_t salt_be[2];
        write_u16_be(salt_be, sess.salt);
        send_packet(sess, 0x01u, 0x10u, 0x02u, sess.server_seq++, 0, salt_be);
        return;
    }

    // 2. (0x10, 0x02) Salt reply or client keepalive
    if (major == 0x10u && minor == 0x02u) {
        if (pkt_type == 0x02u && !sess.salt_completed) {
            sess.salt_completed = true;
            std::size_t off = 0;
            const auto serial = decode_minamioh_str(body, off, sess.salt, seq);
            if (serial && off + 2 <= body.size()) {
                sess.game_no = body[off];  // 0x01 = File 1, 0x04 = File 2
                off += 2;
                (void)decode_minamioh_str(body, off, sess.salt, seq);
            }
            // In File 1, optionally push (0x61, 0x10) if custom snap_udp_port != 9090
            if (sess.game_no == 1u && opts_.snap_udp_port != 9090u && opts_.snap_udp_port != 0u) {
                const std::uint8_t push_seq = sess.server_seq++;
                std::vector<std::uint8_t> cfg_body;
                append_u16_be(cfg_body, opts_.snap_udp_port);
                append_minamioh_str(cfg_body, "", sess.salt, push_seq);
                append_minamioh_str(cfg_body, "", sess.salt, push_seq);
                send_packet(sess, 0x10u, 0x61u, 0x10u, push_seq, 0, cfg_body);
            }
            // Required server push (0x60, 0x01): [0x00] = no live patch required
            const std::uint8_t no_patch[1] = {0x00u};
            send_packet(sess, 0x10u, 0x60u, 0x01u, sess.server_seq++, 0, no_patch);
        } else if (pkt_type == 0x01u) {
            send_packet(sess, 0x02u, 0x10u, 0x02u, seq, 0, {});
        }
        return;
    }

    // 3. (0x10, 0x04..0x07) Graceful Session Close
    // Let the client close first after reading (0x02, 0x10, 0x04) so SLUS_207.65 /
    // PCSX2 DEV9 does not observe TCP FIN before processing the reply (ERR:D907).
    if (major == 0x10u && minor >= 0x04u && minor <= 0x07u) {
        if (pkt_type == 0x01u) {
            send_packet(sess, 0x02u, 0x10u, minor, seq, 0, {});
            sess.close_at_ms = steady_millis() + kClientCloseGraceMs;
        }
        return;
    }

    // 4. (0x61, 0x10) Endpoint Override Query (File 2 SLUS-20984 / SLES-53319 queries via pkt_type=0x01)
    // Verified at SLUS_209.84 0x001FB68C..0x001FB774: non-empty string #1 overwrites the ROM's leftover
    // "stage6.sega.com/mhweb/index.jsp?DNAS=" default with our UmbrellaNet regweb signup URL!
    if (major == 0x61u && minor == 0x10u && pkt_type == 0x01u) {
        std::vector<std::uint8_t> out;
        const std::uint16_t port_override = (opts_.snap_udp_port != 9090u) ? opts_.snap_udp_port : 0u;
        append_u16_be(out, port_override);
        append_minamioh_str(out, "http://regweb.reo.capcom.sf.yav4.com/reweb/signup", sess.salt, seq);
        append_minamioh_str(out, "", sess.salt, seq);  // empty uses 0x6503 World host / ROM snap01 hostname
        send_packet(sess, 0x02u, 0x61u, 0x10u, seq, 0, out);
        return;
    }

    // 5. (0x61, 0x01) & (0x61, 0x02) Notice File (TOP_INFOR.HTM) Header & Chunk Read
    if (major == 0x61u && minor == 0x01u && pkt_type == 0x01u) {
        std::size_t off = 4u;
        std::string path = "01/TOP_INFOR.HTM";
        if (body.size() >= 8u) {
            if (auto p = decode_minamioh_str(body, off, sess.salt, seq)) path = *p;
        }
        const std::string content = notice_body_for_path(path);
        std::vector<std::uint8_t> out;
        out.push_back(0x01u);      // exists = 1 (0x00 triggers -62 in SLUS_207.65; size=0 skips 0x61,0x02)
        append_u32_be(out, 0u);    // flags = 0
        append_minamioh_str(out, path, sess.salt, seq);
        append_u32_be(out, static_cast<std::uint32_t>(content.size()));
        send_packet(sess, 0x02u, 0x61u, 0x01u, seq, 0, out);
        return;
    }
    if (major == 0x61u && minor == 0x02u && pkt_type == 0x01u) {
        std::size_t off = 0;
        const auto path_opt = decode_minamioh_str(body, off, sess.salt, seq);
        if (!path_opt || off + 6u > body.size()) {
            send_packet(sess, 0x02u, 0x61u, 0x02u, seq, -1, {});
            return;
        }
        const std::uint32_t file_off = read_u32_be(body.data() + off);
        const std::uint16_t max_chunk = read_u16_be(body.data() + off + 4u);
        const std::string content = notice_body_for_path(*path_opt);
        const std::size_t safe_off = std::min<std::size_t>(file_off, content.size());
        const std::size_t n = std::min<std::size_t>(max_chunk, content.size() - safe_off);

        std::vector<std::uint8_t> out;
        append_minamioh_str(out, *path_opt, sess.salt, seq);
        append_u32_be(out, static_cast<std::uint32_t>(safe_off));
        append_minamioh_blob(
            out,
            std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(content.data() + safe_off), n),
            sess.salt,
            seq);
        send_packet(sess, 0x02u, 0x61u, 0x02u, seq, 0, out);
        return;
    }
    if (major == 0x61u && (minor == 0x03u || minor == 0x05u) && pkt_type == 0x01u) {
        const std::uint8_t zero16[2] = {0x00u, 0x00u};
        send_packet(sess, 0x02u, 0x61u, minor, seq, 0, zero16);
        return;
    }

    // 6. (0x64, 0x01..0x04) EULA Check -> [u16_be 0] uses built-in disc EULA;
    // (0x64, 0x02) chunked EULA read expects [u16_be idx][u32_be offset][minamioh_blob].
    if (major == 0x64u && pkt_type == 0x01u) {
        if (minor == 0x02u && body.size() >= 6u) {
            std::vector<std::uint8_t> out(body.begin(), body.begin() + 6u);
            append_minamioh_str(out, "", sess.salt, seq);
            send_packet(sess, 0x02u, 0x64u, 0x02u, seq, 0, out);
            return;
        }
        const std::uint8_t zero16[2] = {0x00u, 0x00u};
        send_packet(sess, 0x02u, 0x64u, minor, seq, 0, zero16);
        return;
    }

    // 7. (0x62, 0x01..0x20) NETBIO Data Blobs, PAL Auth Config & Runtime Timeouts
    if (major == 0x62u && pkt_type == 0x01u) {
        if (minor == 0x01u) {
            // File 1 (SLUS-20765 0x001F50B0..0x001F5220) NETBIO Header:
            //   [u8 has_files=1][minamioh_str path][u16_be count=2][u32_be size0][u32_be size1]
            std::size_t off = 0;
            const std::string req_path = decode_minamioh_str(body, off, sess.salt, seq).value_or("01/NETBIO");
            const auto f0 = WorldState::build_f1_netbio_file0();
            const auto f1 = WorldState::build_f1_netbio_file1();
            std::vector<std::uint8_t> out;
            out.push_back(0x01u);
            append_minamioh_str(out, req_path, sess.salt, seq);
            append_u16_be(out, 2u);
            append_u32_be(out, static_cast<std::uint32_t>(f0.size()));
            append_u32_be(out, static_cast<std::uint32_t>(f1.size()));
            send_packet(sess, 0x02u, 0x62u, 0x01u, seq, 0, out);
        } else if (minor == 0x02u) {
            // File 1 (SLUS-20765 0x001F5310..0x001F5504) NETBIO Chunk Read (max_chunk <= 754 = 0x02F2):
            //   Req:  [u16_be file_idx][u32_be offset][u16_be max_chunk]
            //   Resp: [u16_be file_idx][u32_be offset][minamioh_blob]
            if (body.size() < 8u) {
                send_packet(sess, 0x02u, 0x62u, 0x02u, seq, -1, {});
                return;
            }
            const std::uint16_t file_idx = read_u16_be(body.data());
            const std::uint32_t file_off = read_u32_be(body.data() + 2u);
            const std::uint16_t max_chunk = read_u16_be(body.data() + 6u);
            const std::vector<std::uint8_t> blob =
                (file_idx == 0u) ? WorldState::build_f1_netbio_file0() : WorldState::build_f1_netbio_file1();
            const std::size_t safe_off = std::min<std::size_t>(file_off, blob.size());
            const std::size_t n = std::min<std::size_t>(std::min<std::size_t>(max_chunk, 754u), blob.size() - safe_off);

            std::vector<std::uint8_t> out;
            append_u16_be(out, file_idx);
            append_u32_be(out, static_cast<std::uint32_t>(safe_off));
            append_minamioh_blob(out, std::span<const std::uint8_t>(blob.data() + safe_off, n), sess.salt, seq);
            send_packet(sess, 0x02u, 0x62u, 0x02u, seq, 0, out);
        } else if (minor == 0x03u) {
            // File 2 (SLUS-20984 0x001F9740..0x001F9A50) NETBIO Header:
            //   [u8 status=1][minamioh_str path][u16_be count=1][u32_be size=6012]
            std::size_t off = 0;
            const std::string req_path = decode_minamioh_str(body, off, sess.salt, seq).value_or("04/NETBIO");
            const auto blob = world_.build_f2_netbio_blob();
            std::vector<std::uint8_t> out;
            out.push_back(0x01u);
            append_minamioh_str(out, req_path, sess.salt, seq);
            append_u16_be(out, 1u);
            append_u32_be(out, static_cast<std::uint32_t>(blob.size()));
            send_packet(sess, 0x02u, 0x62u, 0x03u, seq, 0, out);
        } else if (minor == 0x04u) {
            // File 2 (SLUS-20984 0x001F9B20..0x001F9D64) NETBIO Chunk Read (max_chunk <= 754 = 0x02F2)
            if (body.size() < 8u) {
                send_packet(sess, 0x02u, 0x62u, 0x04u, seq, -1, {});
                return;
            }
            const std::uint16_t file_idx = read_u16_be(body.data());
            const std::uint32_t file_off = read_u32_be(body.data() + 2u);
            const std::uint16_t max_chunk = read_u16_be(body.data() + 6u);
            const auto blob = world_.build_f2_netbio_blob();
            const std::size_t safe_off = std::min<std::size_t>(file_off, blob.size());
            const std::size_t n = std::min<std::size_t>(std::min<std::size_t>(max_chunk, 754u), blob.size() - safe_off);

            std::vector<std::uint8_t> out;
            append_u16_be(out, file_idx);
            append_u32_be(out, static_cast<std::uint32_t>(safe_off));
            append_minamioh_blob(out, std::span<const std::uint8_t>(blob.data() + safe_off, n), sess.salt, seq);
            send_packet(sess, 0x02u, 0x62u, 0x04u, seq, 0, out);
        } else if (minor == 0x20u) {
            // PAL File 2 (SLES-53319 0x001C6AA4..0x001C6B50): [u8 ok=1][u32_be count=0] -> keep @cee-auth
            const std::uint8_t pal_auth_keep[5] = {0x01u, 0x00u, 0x00u, 0x00u, 0x00u};
            send_packet(sess, 0x02u, 0x62u, 0x20u, seq, 0, pal_auth_keep);
        } else if (minor == 0x10u) {
            std::vector<std::uint8_t> zeros(68u, 0u);  // 17 * u32_be = keep ROM defaults
            send_packet(sess, 0x02u, 0x62u, 0x10u, seq, 0, zeros);
        } else if (minor == 0x11u || minor == 0x12u) {
            const std::uint8_t zero32[4] = {0, 0, 0, 0};
            send_packet(sess, 0x02u, 0x62u, minor, seq, 0, zero32);
        } else if (minor == 0x13u) {
            std::vector<std::uint8_t> timeouts(16u, 0u);  // 8 * u16_be = keep ROM defaults
            send_packet(sess, 0x02u, 0x62u, 0x13u, seq, 0, timeouts);
        } else {
            const std::uint8_t zero[1] = {0x00u};
            send_packet(sess, 0x02u, 0x62u, minor, seq, 0, zero);
        }
        return;
    }

    // 8. (0x63, 0x01..0x07) Client Post-Game Score / Telemetry Upload
    // Verified against SLUS_207.65 (0x0059BA40 + 0x001F5CC0) & SLUS_209.84 (0x001FD530):
    //   [0] u8 cleared, [1] u8 mode, [2] u8 scenario_id, minamioh_str(login),
    //   u8 alive_status, u8 character_id, u32_be clear_ticks (30 fps), u32_be result_points,
    //   3 x { minamioh_str(mate_name), u8 mate_alive, u8 mate_character }, 8 x u32_be net_diag[8]
    if (major == 0x63u && pkt_type == 0x01u) {
        if (minor == 0x01u && body.size() >= 15u) {
            MatchClearRecord rec;
            rec.game = (sess.game_no == 4u) ? GameTitle::File2 : GameTitle::File1;
            rec.cleared = (body[0] != 0u);
            rec.mode = body[1];
            rec.difficulty = body[1];
            rec.scenario_id = body[2];
            std::size_t off = 3u;
            if (auto login_str = decode_minamioh_str(body, off, sess.salt, seq)) {
                rec.login = *login_str;
                rec.gamesess = *login_str;
                if (off + 10u <= body.size()) {
                    rec.alive_status = body[off];
                    rec.character_id = body[off + 1u];
                    rec.clear_time_frames = read_u32_be(body.data() + off + 2u);
                    rec.result_points = read_u32_be(body.data() + off + 6u);
                    off += 10u;

                    for (std::size_t i = 0; i < 3u && off < body.size(); ++i) {
                        auto mate_name = decode_minamioh_str(body, off, sess.salt, seq);
                        if (!mate_name || off + 2u > body.size()) break;
                        rec.teammates[i].name = *mate_name;
                        rec.teammates[i].alive_status = body[off];
                        rec.teammates[i].character_id = body[off + 1u];
                        off += 2u;
                    }
                    for (std::size_t k = 0; k < 8u && off + 4u <= body.size(); ++k) {
                        rec.net_diagnostics[k] = read_u32_be(body.data() + off);
                        off += 4u;
                    }
                }
                world_.record_match_result(std::move(rec));
            }
        }
        send_packet(sess, 0x02u, 0x63u, minor, seq, 0, {});
        return;
    }

    // 9. (0x65, 0x01..0x10) File 2 Dynamic World & PlazaTable (SLUS-20984 & SLES-53319)
    // Verified at SLUS_209.84 0x001FBC30..0x001FBE08 & 0x005B5EF0..0x005B5F2C:
    //   0x6503 World entry: [minamioh_str world_host (max 62)][minamioh_str world_name (max 15)][8B rules][minamioh_str desc]
    //   0x6504 queries Plazas/Areas for world_host (returning all 10 File 2 Plazas matching the 6,012B NETBIO blob).
    if (major == 0x65u && pkt_type == 0x01u) {
        const auto& plazas = world_.plazas(GameTitle::File2);

        if (minor == 0x01u || minor == 0x02u) {
            // Table revision: [u8 changed=1][u32_be 0][u32_be rev=1]
            std::vector<std::uint8_t> out;
            out.push_back(0x01u);
            append_u32_be(out, 0u);
            append_u32_be(out, 1u);
            send_packet(sess, 0x02u, 0x65u, minor, seq, 0, out);
            return;
        }
        if (minor == 0x03u) {
            const std::uint16_t off_idx = (body.size() >= 2u) ? read_u16_be(body.data()) : 0u;
            const std::uint16_t max_cnt = (body.size() >= 4u) ? read_u16_be(body.data() + 2u) : 8u;
            const std::size_t total_worlds = 1u;
            const std::size_t start = std::min<std::size_t>(off_idx, total_worlds);
            const std::size_t cnt = std::min<std::size_t>(max_cnt, total_worlds - start);

            std::vector<std::uint8_t> out;
            append_u16_be(out, static_cast<std::uint16_t>(total_worlds));
            append_u16_be(out, static_cast<std::uint16_t>(start));
            out.push_back(static_cast<std::uint8_t>(cnt));
            for (std::size_t i = 0; i < cnt; ++i) {
                append_minamioh_str(out, opts_.public_ip, sess.salt, seq);  // +0x20: World SNAP host / IP
                append_minamioh_str(out, "UMBRELLANET", sess.salt, seq);    // +0x5F: World display name
                out.insert(out.end(), 8u, 0u);
                append_minamioh_str(
                    out, "<BODY>UmbrellaNet File #2 Cross-Region World<END>", sess.salt, seq);
            }
            send_packet(sess, 0x02u, 0x65u, 0x03u, seq, 0, out);
            return;
        }
        if (minor == 0x04u) {
            const std::uint16_t p_off = (body.size() >= 2u) ? read_u16_be(body.data()) : 0u;
            const std::uint16_t max_cnt = (body.size() >= 4u) ? read_u16_be(body.data() + 2u) : 10u;
            std::size_t off = 4u;
            const std::string world_or_cat = decode_minamioh_str(body, off, sess.salt, seq).value_or("");

            std::vector<const PlazaDefinition*> list;
            if (world_or_cat.empty() || world_or_cat == opts_.public_ip || world_or_cat == "UMBRELLANET") {
                for (const auto& p : plazas) list.push_back(&p);
            } else {
                for (const auto& p : plazas) {
                    if (p.category_name == world_or_cat) list.push_back(&p);
                }
                if (list.empty()) {
                    for (const auto& p : plazas) list.push_back(&p);
                }
            }
            const std::size_t start = std::min<std::size_t>(p_off, list.size());
            const std::size_t cnt = std::min<std::size_t>(max_cnt, list.size() - start);

            std::vector<std::uint8_t> out;
            append_u16_be(out, static_cast<std::uint16_t>(list.size()));
            append_u16_be(out, static_cast<std::uint16_t>(start));
            out.push_back(static_cast<std::uint8_t>(cnt));
            for (std::size_t i = 0; i < cnt; ++i) {
                const PlazaDefinition& p = *list[start + i];
                append_minamioh_str(out, p.snap_channel_prefix, sess.salt, seq);
                append_minamioh_str(out, p.display_name, sess.salt, seq);
                out.insert(out.end(), p.rules.begin(), p.rules.end());
                append_minamioh_str(out, p.description, sess.salt, seq);
                append_u16_be(out, 0u);    // flags_128
                append_u16_be(out, 100u);  // max_players
                append_u32_be(out, 0u);    // attr_130
            }
            send_packet(sess, 0x02u, 0x65u, 0x04u, seq, 0, out);
            return;
        }
        if (minor == 0x10u && !body.empty()) {
            const std::uint8_t count = body[0];
            std::size_t off = 1u;
            std::vector<std::string> prefixes;
            for (std::uint8_t i = 0; i < count; ++i) {
                prefixes.push_back(decode_minamioh_str(body, off, sess.salt, seq).value_or(""));
            }
            const std::string cat_name = decode_minamioh_str(body, off, sess.salt, seq).value_or("");

            std::vector<std::uint8_t> out;
            out.push_back(count);
            for (std::uint8_t i = 0; i < count; ++i) {
                std::uint16_t cur_pl = 0u;
                for (const auto& p : plazas) {
                    if (p.snap_channel_prefix == prefixes[i]) {
                        cur_pl = static_cast<std::uint16_t>(
                            std::min<std::uint32_t>(world_.count_players_in_plaza(GameTitle::File2, p.plaza_id), 65535u));
                        break;
                    }
                }
                append_u16_be(out, cur_pl);
            }
            append_minamioh_str(out, cat_name, sess.salt, seq);
            send_packet(sess, 0x02u, 0x65u, 0x10u, seq, 0, out);
            return;
        }
    }

    // Fallback: acknowledge unknown request cleanly so client never hangs on unexpected minor cmd.
    if (pkt_type == 0x01u) {
        send_packet(sess, 0x02u, major, minor, seq, 0, {});
    }
}

}  // namespace umbrellanet
