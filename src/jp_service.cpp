// SPDX-License-Identifier: GPL-3.0-or-later
#include "umbrellanet/jp_service.hpp"
#include "umbrellanet/crypto.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace umbrellanet {

namespace {

void append_user_wire_record(std::vector<std::uint8_t>& out,
                             std::string_view id6,
                             std::string_view handle,
                             const std::array<std::uint8_t, 240>& profile) {
    char id_buf[6] = {'0', '0', '0', '0', '0', '1'};
    std::memcpy(id_buf, id6.data(), std::min<std::size_t>(6u, id6.size()));
    append_jp_plain_bytes(out, std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(id_buf), 6u));
    append_jp_plain_str(out, handle.substr(0, 16u));
    append_jp_plain_bytes(out, std::span<const std::uint8_t>(profile.data(), 0xD0u));
}

struct RuleSpec {
    const char* label;
    bool editable;
    std::vector<const char*> choices;
};

std::vector<RuleSpec> rules_for_title(GameTitle title) {
    if (title == GameTitle::File1) {
        return {
            {"Max Players", true, {"1 Player", "2 Players", "3 Players", "4 Players"}},
            {"Wait Time", true, {"5 Min", "15 Min", "30 Min"}},
            {"Difficulty", true, {"Easy", "Normal", "Hard", "Very Hard"}},
            {"Friendly Fire", true, {"Off", "On"}},
        };
    }
    return {
        {"Max Players", true, {"1 Player", "2 Players", "3 Players", "4 Players"}},
        {"Wait Time", true, {"5 Min", "15 Min", "30 Min"}},
        {"Difficulty", true, {"Easy", "Normal", "Hard", "Very Hard"}},
        {"Friendly Fire", true, {"Off", "On"}},
        {"Nightmare", true, {"Off", "On"}},
        {"Infinity", true, {"Off", "On"}},
    };
}

}  // namespace

JpTitleService::JpTitleService(GameTitle title, const ServerOptions& opts, WorldState& world, LogCallback log)
    : title_(title), opts_(opts), world_(world), log_(std::move(log)) {}

bool JpTitleService::start(std::uint32_t bind_ip_host,
                           std::uint32_t public_ip_host,
                           std::uint16_t lbs_port,
                           std::uint16_t gs_port,
                           std::string* error) {
    public_ip_host_ = public_ip_host;
    if (!lbs_tcp_.listen(bind_ip_host, lbs_port, error)) return false;
    if (!gs_tcp_.listen(bind_ip_host, gs_port, error)) {
        lbs_tcp_.stop();
        return false;
    }
    return true;
}

void JpTitleService::stop() {
    lbs_tcp_.stop();
    gs_tcp_.stop();
    lbs_clients_.clear();
    gs_clients_.clear();
}

void JpTitleService::poll(int timeout_ms) {
    TcpListener::Handlers lh;
    lh.on_connect = [this](std::uint32_t cid, std::uint32_t pip) { on_lbs_connect(cid, pip); };
    lh.on_data = [this](std::uint32_t cid, std::span<const std::uint8_t> b) { on_lbs_data(cid, b); };
    lh.on_disconnect = [this](std::uint32_t cid) { on_lbs_disconnect(cid); };
    lbs_tcp_.poll(timeout_ms, lh);

    TcpListener::Handlers gh;
    gh.on_connect = [this](std::uint32_t cid, std::uint32_t pip) { on_gs_connect(cid, pip); };
    gh.on_data = [this](std::uint32_t cid, std::span<const std::uint8_t> b) { on_gs_data(cid, b); };
    gh.on_disconnect = [this](std::uint32_t cid) { on_gs_disconnect(cid); };
    gs_tcp_.poll(0, gh);

    // Periodic 30s 0x6202 HEARTBEAT & 60s 0x6001 CONNCHECK
    const std::uint64_t now = steady_millis();
    for (auto& [cid, cli] : lbs_clients_) {
        if (!cli.logged_in) continue;
        if (now - cli.last_heartbeat_ms >= 30000u) {
            cli.last_heartbeat_ms = now;
            static constexpr std::uint8_t kHb[8] = {0x00, 0x02, 0x00, 0x01, 0x03, 0xE7, 0x00, 0x01};
            send_lbs(cli, 0x10u, 0x6202u, cli.server_pkt_id++, 0x00u, kHb);
        }
        if (!cli.in_agl && now - cli.last_conncheck_ms >= 60000u) {
            cli.last_conncheck_ms = now;
            send_lbs(cli, 0x01u, 0x6001u, cli.server_pkt_id++, 0x00u, {});
        }
    }
}

std::vector<PlayerSessionView> JpTitleService::active_players() const {
    std::vector<PlayerSessionView> out;
    for (const auto& [cid, c] : lbs_clients_) {
        if (!c.logged_in) continue;
        PlayerSessionView v;
        v.user_id = c.user_id;
        v.username = c.username;
        v.nickname = c.nickname;
        v.jp_handle_id = c.handle_id6;
        v.game = title_;
        v.region = ClientRegion::NtscJ;
        v.transport = TransportKind::JpTcp;
        if (const AreaChannel* ch = world_.find_channel_by_plaza_area(
                title_, std::max<std::uint16_t>(1u, c.plaza_id), std::max<std::uint16_t>(1u, c.area_id))) {
            v.channel_oid = ch->channel_oid;
        }
        v.room_oid = c.room_oid;
        v.peer_ip = c.peer_ip;
        v.in_game = false;
        out.push_back(std::move(v));
    }
    for (const auto& [cid, rc] : gs_clients_) {
        if (!rc.gs_authenticated) continue;
        const AccountRecord* acc = world_.find_account_by_id(rc.user_id);
        PlayerSessionView v;
        v.user_id = rc.user_id;
        v.username = acc ? acc->username : ("uid-" + std::to_string(rc.user_id));
        v.nickname = v.username;
        v.game = title_;
        v.region = ClientRegion::NtscJ;
        v.transport = TransportKind::JpTcp;
        v.room_oid = rc.room_oid;
        v.peer_ip = rc.peer_ip;
        v.in_game = true;
        out.push_back(std::move(v));
    }
    return out;
}

bool JpTitleService::kick_user(std::uint32_t user_id) {
    bool kicked = false;
    std::vector<std::uint32_t> lbs_cids;
    for (const auto& [cid, cli] : lbs_clients_) {
        if (cli.user_id == user_id) lbs_cids.push_back(cid);
    }
    for (std::uint32_t cid : lbs_cids) {
        auto it = lbs_clients_.find(cid);
        if (it != lbs_clients_.end()) {
            if (it->second.room_oid != 0) {
                world_.leave_room(it->second.room_oid, user_id);
                it->second.room_oid = 0;
            }
            lbs_tcp_.abort(cid);
            lbs_clients_.erase(it);
            kicked = true;
        }
    }

    std::vector<std::uint32_t> gs_cids;
    for (const auto& [cid, rc] : gs_clients_) {
        if (rc.user_id == user_id) gs_cids.push_back(cid);
    }
    for (std::uint32_t cid : gs_cids) {
        auto it = gs_clients_.find(cid);
        if (it != gs_clients_.end()) {
            if (it->second.room_oid != 0) {
                world_.leave_room(it->second.room_oid, user_id);
                it->second.room_oid = 0;
            }
            gs_tcp_.abort(cid);
            gs_clients_.erase(it);
            kicked = true;
        }
    }
    user_last_gamesess_.erase(user_id);
    return kicked;
}

void JpTitleService::on_room_force_closed(std::uint32_t room_oid) {
    if (room_oid == 0) return;
    for (auto& [cid, cli] : lbs_clients_) {
        if (cli.room_oid == room_oid) {
            cli.room_oid = 0;
            cli.slot_id = 0;
        }
    }
    std::vector<std::uint32_t> gs_cids;
    for (const auto& [cid, rc] : gs_clients_) {
        if (rc.room_oid == room_oid) gs_cids.push_back(cid);
    }
    for (std::uint32_t cid : gs_cids) {
        gs_tcp_.abort(cid);
        gs_clients_.erase(cid);
    }
}

// --- cnLBS Lobby ---

void JpTitleService::on_lbs_connect(std::uint32_t conn_id, std::uint32_t peer_ip) {
    LbsClient cli;
    cli.conn_id = conn_id;
    cli.peer_ip = peer_ip;
    cli.xor_seed = 0x2837u;
    cli.server_pkt_id = 1u;
    cli.last_heartbeat_ms = steady_millis();
    cli.last_conncheck_ms = cli.last_heartbeat_ms;
    auto [it, _] = lbs_clients_.emplace(conn_id, std::move(cli));

    // Server speaks first: 0x6101 LOGIN query with 2-byte XOR seed
    std::uint8_t seed_be[2];
    write_u16_be(seed_be, it->second.xor_seed);
    send_lbs(it->second, 0x01u, 0x6101u, it->second.server_pkt_id++, 0x00u, seed_be);
}

void JpTitleService::on_lbs_disconnect(std::uint32_t conn_id) {
    auto it = lbs_clients_.find(conn_id);
    if (it == lbs_clients_.end()) return;
    LbsClient& cli = it->second;
    // Note: if player sent 0x6002 LOBBY_LEAVE right before joining Game Relay, cli.room_oid was already cleared
    // without removing them from the starting match! Only clean up room if they disconnected unexpectedly in lobby.
    if (cli.room_oid != 0) {
        world_.leave_room(cli.room_oid, cli.user_id);
    }
    lbs_clients_.erase(it);
}

void JpTitleService::on_lbs_data(std::uint32_t conn_id, std::span<const std::uint8_t> bytes) {
    auto it = lbs_clients_.find(conn_id);
    if (it == lbs_clients_.end()) return;
    LbsClient& cli = it->second;
    cli.rx_buf.insert(cli.rx_buf.end(), bytes.begin(), bytes.end());

    while (cli.rx_buf.size() >= 12u) {
        const std::uint8_t who = cli.rx_buf[0];
        const std::uint8_t qsw = cli.rx_buf[1];
        const std::uint16_t cmd = read_u16_be(cli.rx_buf.data() + 2u);
        const std::uint16_t len = read_u16_be(cli.rx_buf.data() + 4u);
        const std::uint16_t pkt_id = read_u16_be(cli.rx_buf.data() + 6u);
        const std::uint8_t err = cli.rx_buf[8];
        if (len > 32768u) {
            lbs_tcp_.abort(conn_id);
            lbs_clients_.erase(conn_id);
            return;
        }
        if (cli.rx_buf.size() < 12u + len) break;

        std::vector<std::uint8_t> payload(cli.rx_buf.begin() + 12, cli.rx_buf.begin() + 12 + len);
        cli.rx_buf.erase(cli.rx_buf.begin(), cli.rx_buf.begin() + 12 + len);

        if (log_ && opts_.verbose_wire_log) {
            char desc[128];
            std::snprintf(desc,
                          sizeof(desc),
                          "[jp-lbs:%s] RX conn=%u qsw=0x%02X cmd=0x%04X pid=%u len=%u ",
                          game_module_id(title_),
                          conn_id,
                          qsw,
                          cmd,
                          pkt_id,
                          len);
            log_(std::string(desc) + hex_preview(payload, 24));
        }

        handle_lbs_packet(cli, who, qsw, cmd, pkt_id, err, payload);
        if (lbs_clients_.find(conn_id) == lbs_clients_.end()) return;
    }
}

void JpTitleService::send_lbs(LbsClient& cli,
                              std::uint8_t qsw,
                              std::uint16_t cmd,
                              std::uint16_t pkt_id,
                              std::uint8_t err,
                              std::span<const std::uint8_t> payload) {
    std::vector<std::uint8_t> out;
    out.reserve(12u + payload.size());
    out.push_back(0x18u);  // who = Lobby Server -> Client
    out.push_back(qsw);
    append_u16_be(out, cmd);
    append_u16_be(out, static_cast<std::uint16_t>(payload.size()));
    append_u16_be(out, pkt_id);
    out.push_back(err);
    out.push_back(0xFFu);
    out.push_back(0xFFu);
    out.push_back(0xFFu);
    out.insert(out.end(), payload.begin(), payload.end());
    lbs_tcp_.send(cli.conn_id, out);
}

void JpTitleService::send_lbs_error(LbsClient& cli,
                                    std::uint16_t cmd,
                                    std::uint16_t pkt_id,
                                    std::string_view msg) {
    std::vector<std::uint8_t> out;
    append_jp_plain_str(out, msg);
    send_lbs(cli, 0x02u, cmd, pkt_id, 0xFFu, out);
}

void JpTitleService::broadcast_room_lbs(std::uint32_t room_oid,
                                        std::uint16_t cmd,
                                        std::span<const std::uint8_t> payload) {
    for (auto& [cid, peer] : lbs_clients_) {
        if (peer.logged_in && peer.room_oid == room_oid) {
            send_lbs(peer, 0x10u, cmd, peer.server_pkt_id++, 0x00u, payload);
        }
    }
}

void JpTitleService::broadcast_area_lbs(std::uint16_t plaza_id,
                                        std::uint16_t area_id,
                                        std::uint16_t cmd,
                                        std::span<const std::uint8_t> payload) {
    for (auto& [cid, peer] : lbs_clients_) {
        if (peer.logged_in && peer.plaza_id == plaza_id && peer.area_id == area_id) {
            send_lbs(peer, 0x10u, cmd, peer.server_pkt_id++, 0x00u, payload);
        }
    }
}

void JpTitleService::handle_lbs_packet(LbsClient& cli,
                                       std::uint8_t /*who*/,
                                       std::uint8_t qsw,
                                       std::uint16_t cmd,
                                       std::uint16_t pkt_id,
                                       std::uint8_t /*err*/,
                                       std::span<const std::uint8_t> payload) {
    switch (cmd) {
    case 0x6001u:  // CONNCHECK answer
        return;

    case 0x6002u: {  // LOBBY_LEAVE (right before connecting to Game Relay!)
        // Detach lobby socket WITHOUT deleting the player from the starting GameRoom!
        cli.room_oid = 0;
        cli.slot_id = 0;
        cli.area_id = 0;
        send_lbs(cli, 0x02u, 0x6002u, pkt_id, 0x00u, {});
        return;
    }

    case 0x6006u: {  // LOGOUT
        if (cli.room_oid != 0) {
            world_.leave_room(cli.room_oid, cli.user_id);
            cli.room_oid = 0;
        }
        user_last_gamesess_.erase(cli.user_id);
        send_lbs(cli, 0x02u, 0x6006u, pkt_id, 0x00u, {});
        return;
    }

    case 0x600Eu: {  // CHECKRND RTT Echo -> PlainStr("0") = 00 01 30
        static constexpr std::uint8_t kEcho[3] = {0x00, 0x01, 0x30};
        send_lbs(cli, 0x02u, 0x600Eu, pkt_id, 0x00u, kEcho);
        return;
    }

    case 0x6101u: {  // LOGIN answer: [u16_be 0x000A][u8 mmbbc[10]][EncStr pass]
        if (payload.size() < 12u) return;
        const std::string_view enc10(reinterpret_cast<const char*>(payload.data() + 2u), 10u);
        const auto sess8 = mmbbc_decode(enc10, pkt_id);
        if (!sess8) {
            static constexpr std::uint8_t kShutMsg[] = "<BODY>Invalid session token<END>";
            std::vector<std::uint8_t> b;
            append_jp_plain_str(b, std::string_view(reinterpret_cast<const char*>(kShutMsg), sizeof(kShutMsg) - 1));
            send_lbs(cli, 0x10u, 0x6003u, cli.server_pkt_id++, 0x00u, b);
            lbs_tcp_.close_after_write(cli.conn_id);
            return;
        }
        cli.sess8 = *sess8;
        if (const WebSessionTicket* ticket = world_.find_jp_web_session(*sess8)) {
            cli.user_id = ticket->user_id;
            cli.username = ticket->username;
        } else if (opts_.auto_register_on_login) {
            AccountRecord* acc = world_.register_or_update_account("jp_" + *sess8, "");
            if (acc) {
                cli.user_id = acc->user_id;
                cli.username = acc->username;
            }
        }
        const AccountRecord* acc_chk = (cli.user_id != 0) ? world_.find_account_by_id(cli.user_id) : nullptr;
        if (cli.user_id == 0 || (acc_chk && acc_chk->banned)) {
            lbs_tcp_.close_after_write(cli.conn_id);
            return;
        }
        if (auto git = user_last_gamesess_.find(cli.user_id); git != user_last_gamesess_.end()) {
            cli.active_gamesess = git->second;
        }
        // Query 0x6103 CHECKVERSION
        send_lbs(cli, 0x01u, 0x6103u, cli.server_pkt_id++, 0x00u, {});
        return;
    }

    case 0x61A0u: {  // File 2 LOGIN_NOTICE
        static constexpr std::uint8_t kNotice8[8] = {0x00, 0x09, 0x01, 0x2C, 0x00, 0x00, 0x02, 0x58};
        send_lbs(cli, 0x02u, 0x61A0u, pkt_id, 0x00u, kNotice8);
        return;
    }

    case 0x61A1u: {  // File 2 TIME_LIMITS (1/60s stall & timeout)
        static constexpr std::uint8_t kLimits8[8] = {0x00, 0x00, 0x03, 0x84, 0x00, 0x00, 0x07, 0x08};
        send_lbs(cli, 0x02u, 0x61A1u, pkt_id, 0x00u, kLimits8);
        return;
    }

    case 0x6103u: {  // CHECKVERSION answer -> push 0x6131 IDHNPAIRS (skips F1 patch -> already v1.01)
        const AccountRecord* acc = world_.find_account_by_id(cli.user_id);
        std::vector<std::uint8_t> out;
        if (!acc) {
            out.push_back(0u);
        } else {
            const auto& slots = (title_ == GameTitle::File1) ? acc->jp_slots_f1 : acc->jp_slots_f2;
            out.push_back(static_cast<std::uint8_t>(std::min<std::size_t>(slots.size(), 3u)));
            for (std::size_t i = 0; i < slots.size() && i < 3u; ++i) {
                append_jp_plain_str(out, slots[i].handle_id);
                append_jp_plain_str(out, slots[i].nickname);
                append_u16_be(out, 0u);  // empty mini during login
            }
        }
        send_lbs(cli, 0x10u, 0x6131u, cli.server_pkt_id++, 0x00u, out);
        return;
    }

    case 0x6132u: {  // HNSELECT: EncStr(id6) + EncStr(nick) -> [00 06][assigned_id] + 0x6104 LOGIN_DONE
        std::size_t off = 0;
        const auto req_id = decode_jp_enc_str(payload, off, cli.xor_seed, pkt_id).value_or("******");
        const auto nick = decode_jp_enc_str(payload, off, cli.xor_seed, pkt_id).value_or(cli.username);
        cli.handle_id6 = world_.allocate_or_select_jp_handle(cli.user_id, title_, req_id, nick);
        cli.nickname = nick.empty() ? cli.username : nick;
        cli.logged_in = true;

        std::vector<std::uint8_t> ans;
        append_jp_plain_str(ans, cli.handle_id6);
        send_lbs(cli, 0x02u, 0x6132u, pkt_id, 0x00u, ans);

        if (cli.active_gamesess != 0) {
            send_lbs(cli, 0x01u, 0x6138u, cli.server_pkt_id++, 0x00u, {});
        }
        send_lbs(cli, 0x10u, 0x6104u, cli.server_pkt_id++, 0x00u, {});

        if (log_) {
            log_("[jp-lbs:" + std::string(game_module_id(title_)) + "] login OK user=" + cli.username +
                 " id6=" + cli.handle_id6 + " nick=" + cli.nickname);
        }
        return;
    }

    case 0x6138u:  // POSTGAMEINFO answer
    case 0x6141u:  // LOGIN_FINISH broadcast
        return;

    case 0x614Cu: {  // MOTHEDAY
        const std::string& motd = (title_ == GameTitle::File1) ? opts_.f1_motd : opts_.f2_motd;
        std::vector<std::uint8_t> out;
        out.push_back(motd.empty() ? 0u : 1u);
        append_jp_plain_str(out, motd);
        send_lbs(cli, 0x02u, 0x614Cu, pkt_id, 0x00u, out);
        return;
    }

    case 0x6190u: {  // CHARSELECT (EncStr wrapping 0xD0 NetMiniData)
        std::size_t off = 0;
        if (auto mini = decode_jp_enc_bytes(payload, off, cli.xor_seed, pkt_id)) {
            if (AccountRecord* acc = world_.find_account_by_id(cli.user_id)) {
                const std::size_t n = std::min<std::size_t>(mini->size(), 0xD0u);
                std::memcpy(acc->profile.data(), mini->data(), n);
                if (cli.room_oid != 0) {
                    if (GameRoom* rm = world_.find_room_by_oid(cli.room_oid)) {
                        for (auto& m : rm->members) {
                            if (m.user_id == cli.user_id) m.profile = acc->profile;
                        }
                    }
                }
            }
        }
        send_lbs(cli, 0x02u, 0x6190u, pkt_id, 0x00u, {});
        return;
    }

    case 0x6881u: {  // DL_FILE_LIST
        if (title_ == GameTitle::File1) {
            // Return err=0xFF so online_front_end_short.c preserves the retail disc's Shift-JIS dictionary intact!
            send_lbs_error(cli, 0x6881u, pkt_id, "");
            return;
        }
        // File 2: 3 files = [0x0000025D, 0x00000004, 0x0000025D] (PlazaTable live, 4B zero, PlazaTable saved)
        std::vector<std::uint8_t> out;
        out.push_back(3u);
        append_u32_be(out, 0x0000025Du);
        append_u32_be(out, 0x00000004u);
        append_u32_be(out, 0x0000025Du);
        send_lbs(cli, 0x02u, 0x6881u, pkt_id, 0x00u, out);
        return;
    }

    case 0x6882u: {  // DL_FILE_DATA: [u8 file_idx][u32_be off][u32_be req_len]
        if (payload.size() < 9u) return;
        const std::uint8_t fidx = payload[0];
        const std::uint32_t off = read_u32_be(payload.data() + 1u);
        const std::uint32_t req_len = read_u32_be(payload.data() + 5u);

        std::vector<std::uint8_t> file_bytes;
        if (fidx == 0u || fidx == 2u) {
            file_bytes = world_.build_jp_f2_plaza_table_bytes();
        } else {
            file_bytes.assign(4u, 0u);
        }

        const std::size_t safe_off = std::min<std::size_t>(off, file_bytes.size());
        const std::size_t actual = std::min<std::size_t>(std::min<std::size_t>(req_len, 1024u), file_bytes.size() - safe_off);

        std::vector<std::uint8_t> out;
        out.push_back(fidx);
        append_u32_be(out, static_cast<std::uint32_t>(safe_off));
        append_u32_be(out, static_cast<std::uint32_t>(actual));
        append_u16_be(out, static_cast<std::uint16_t>(actual));
        out.insert(out.end(),
                   file_bytes.begin() + static_cast<std::ptrdiff_t>(safe_off),
                   file_bytes.begin() + static_cast<std::ptrdiff_t>(safe_off + actual));
        send_lbs(cli, 0x02u, 0x6882u, pkt_id, 0x00u, out);
        return;
    }

    // --- Towns / Plazas (0x6203..0x620A) ---
    case 0x6203u: {  // AREACOUNT
        const auto& pl = world_.plazas(title_);
        std::vector<std::uint8_t> out;
        append_u16_be(out, static_cast<std::uint16_t>(pl.size()));
        send_lbs(cli, 0x02u, 0x6203u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6204u: {  // AREANAME
        const std::uint16_t pid = (payload.size() >= 2u) ? read_u16_be(payload.data()) : 1u;
        const auto& pl = world_.plazas(title_);
        const std::string name =
            (pid >= 1u && pid <= pl.size()) ? pl[pid - 1u].display_name : ("AREA " + std::to_string(pid));
        std::vector<std::uint8_t> out;
        append_u16_be(out, pid);
        append_jp_plain_str(out, name);
        send_lbs(cli, 0x02u, 0x6204u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6205u: {  // AREAPLAYERCNT (10B satisfies both F1 and F2)
        const std::uint16_t pid = (payload.size() >= 2u) ? read_u16_be(payload.data()) : 1u;
        std::uint16_t count = 0;
        for (const auto& [cid, c] : lbs_clients_) {
            if (c.logged_in && c.plaza_id == pid) ++count;
        }
        std::vector<std::uint8_t> out;
        append_u16_be(out, pid);
        append_u16_be(out, count);
        append_u16_be(out, 0u);
        append_u16_be(out, 0xFFFFu);
        append_u16_be(out, 0u);
        send_lbs(cli, 0x02u, 0x6205u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6206u: {  // AREASTATUS
        const std::uint16_t pid = (payload.size() >= 2u) ? read_u16_be(payload.data()) : 1u;
        std::vector<std::uint8_t> out;
        append_u16_be(out, pid);
        out.push_back(3u);  // 3 = open
        send_lbs(cli, 0x02u, 0x6206u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6207u: {  // AREASELECT
        const std::uint16_t pid = (payload.size() >= 2u) ? read_u16_be(payload.data()) : 1u;
        cli.plaza_id = pid;
        cli.area_id = 0;
        std::vector<std::uint8_t> out;
        append_u16_be(out, pid);
        send_lbs(cli, 0x02u, 0x6207u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6209u: {  // EXITAREA / APPOINT_JUMP
        if (payload.size() >= 6u) {
            cli.plaza_id = read_u16_be(payload.data());
            cli.area_id = read_u16_be(payload.data() + 2u);
            cli.slot_id = read_u16_be(payload.data() + 4u);
        }
        send_lbs(cli, 0x02u, 0x6209u, pkt_id, 0x00u, {});
        return;
    }
    case 0x620Au: {  // AREADESCRIPT
        const std::uint16_t pid = (payload.size() >= 2u) ? read_u16_be(payload.data()) : 1u;
        const auto& pl = world_.plazas(title_);
        const std::string desc =
            (pid >= 1u && pid <= pl.size()) ? pl[pid - 1u].description : "<BODY>UmbrellaNet Area<END>";
        std::vector<std::uint8_t> out;
        append_u16_be(out, pid);
        append_jp_plain_str(out, desc);
        send_lbs(cli, 0x02u, 0x620Au, pkt_id, 0x00u, out);
        return;
    }

    // --- After-Game Lobby (0x6210..0x6213) ---
    case 0x6210u: {
        cli.in_agl = true;
        send_lbs(cli, 0x02u, 0x6210u, pkt_id, 0x00u, {});
        return;
    }
    case 0x6211u: {
        cli.in_agl = false;
        cli.active_gamesess = 0;
        user_last_gamesess_.erase(cli.user_id);
        send_lbs(cli, 0x02u, 0x6211u, pkt_id, 0x00u, {});
        return;
    }
    case 0x6212u: {
        std::uint16_t cnt = 0;
        for (const auto& [cid, c] : lbs_clients_) {
            if (c.in_agl && c.active_gamesess == cli.active_gamesess) ++cnt;
        }
        std::vector<std::uint8_t> out;
        append_u16_be(out, cnt);
        send_lbs(cli, 0x02u, 0x6212u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6213u: {
        std::vector<const LbsClient*> peers;
        for (const auto& [cid, c] : lbs_clients_) {
            if (c.in_agl && c.active_gamesess == cli.active_gamesess) peers.push_back(&c);
        }
        std::vector<std::uint8_t> out = {0x00, 0x00, 0x03, static_cast<std::uint8_t>(peers.size())};
        for (const LbsClient* p : peers) {
            const AccountRecord* acc = world_.find_account_by_id(p->user_id);
            static constexpr std::array<std::uint8_t, 240> kZero{};
            append_user_wire_record(out, p->handle_id6, p->nickname, acc ? acc->profile : kZero);
        }
        send_lbs(cli, 0x02u, 0x6213u, pkt_id, 0x00u, out);
        return;
    }

    // --- Floors / Areas inside a Town/Plaza (0x6301..0x630A) ---
    case 0x6301u: {  // ROOMSCOUNT
        const auto& pl = world_.plazas(title_);
        const std::uint16_t p = std::clamp<std::uint16_t>(cli.plaza_id, 1u, static_cast<std::uint16_t>(pl.size()));
        const std::uint16_t cnt = std::min<std::uint16_t>(pl[p - 1u].area_count, title_ == GameTitle::File1 ? 10u : 10u);
        std::vector<std::uint8_t> out;
        append_u16_be(out, cnt);
        send_lbs(cli, 0x02u, 0x6301u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6302u: {  // ROOMNAME
        const std::uint16_t aid = (payload.size() >= 2u) ? read_u16_be(payload.data()) : 1u;
        const AreaChannel* ch = world_.find_channel_by_plaza_area(title_, std::max<std::uint16_t>(1u, cli.plaza_id), aid);
        std::vector<std::uint8_t> out;
        append_u16_be(out, aid);
        append_jp_plain_str(out, ch ? ch->jp_name : ("AREA " + std::to_string(aid)));
        send_lbs(cli, 0x02u, 0x6302u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6303u: {  // ROOMPLAYERCNT (10B)
        const std::uint16_t aid = (payload.size() >= 2u) ? read_u16_be(payload.data()) : 1u;
        std::uint16_t in_area = 0;
        for (const auto& [cid, c] : lbs_clients_) {
            if (c.logged_in && c.plaza_id == cli.plaza_id && c.area_id == aid) ++in_area;
        }
        std::vector<std::uint8_t> out;
        append_u16_be(out, aid);
        append_u16_be(out, in_area);
        append_u16_be(out, 0u);
        append_u16_be(out, 0xFFFFu);
        append_u16_be(out, 0u);
        send_lbs(cli, 0x02u, 0x6303u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6304u: {  // ROOMSTATUS
        const std::uint16_t aid = (payload.size() >= 2u) ? read_u16_be(payload.data()) : 1u;
        std::vector<std::uint8_t> out;
        append_u16_be(out, aid);
        out.push_back(3u);
        send_lbs(cli, 0x02u, 0x6304u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6305u: {  // ENTERROOM
        const std::uint16_t aid = (payload.size() >= 2u) ? read_u16_be(payload.data()) : 1u;
        if (cli.plaza_id == 0) cli.plaza_id = 1u;
        cli.area_id = aid;
        std::vector<std::uint8_t> out;
        append_u16_be(out, aid);
        send_lbs(cli, 0x02u, 0x6305u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6306u: {  // PLAZA_EXIT
        cli.area_id = 0;
        send_lbs(cli, 0x02u, 0x6306u, pkt_id, 0x00u, {});
        return;
    }
    case 0x6308u: {  // LOBBY_EXPLAIN
        const std::uint16_t aid = (payload.size() >= 2u) ? read_u16_be(payload.data()) : 1u;
        std::vector<std::uint8_t> out;
        append_u16_be(out, aid);
        append_jp_plain_str(out, " ");
        send_lbs(cli, 0x02u, 0x6308u, pkt_id, 0x00u, out);
        return;
    }
    case 0x630Au: {  // LOBBY_MEMBER
        std::vector<const LbsClient*> members;
        for (const auto& [cid, c] : lbs_clients_) {
            if (c.logged_in && c.plaza_id == cli.plaza_id && c.area_id == cli.area_id) members.push_back(&c);
        }
        std::vector<std::uint8_t> out = {0x00, 0x00, 0x03, static_cast<std::uint8_t>(members.size())};
        for (const LbsClient* m : members) {
            const AccountRecord* acc = world_.find_account_by_id(m->user_id);
            static constexpr std::array<std::uint8_t, 240> kZero{};
            append_user_wire_record(out, m->handle_id6, m->nickname, acc ? acc->profile : kZero);
        }
        send_lbs(cli, 0x02u, 0x630Au, pkt_id, 0x00u, out);
        return;
    }

    // --- Game Slots / Rooms (0x6401..0x6414, 0x6501..0x650A, 0x6601..0x660E) ---
    case 0x6401u: {  // SLOTCOUNT (30 game slots per Area)
        std::vector<std::uint8_t> out;
        append_u16_be(out, 30u);
        send_lbs(cli, 0x02u, 0x6401u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6402u: {  // SLOTTITLE
        const std::uint16_t sid = (payload.size() >= 2u) ? read_u16_be(payload.data()) : 1u;
        const GameRoom* rm = world_.find_room_by_slot(title_, std::max<std::uint16_t>(1u, cli.plaza_id), cli.area_id, sid);
        std::vector<std::uint8_t> out;
        append_u16_be(out, sid);
        append_jp_plain_str(out, rm ? rm->name : "(free)");
        send_lbs(cli, 0x02u, 0x6402u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6403u: {  // SLOTPLRSTATUS (10B)
        const std::uint16_t sid = (payload.size() >= 2u) ? read_u16_be(payload.data()) : 1u;
        const GameRoom* rm = world_.find_room_by_slot(title_, std::max<std::uint16_t>(1u, cli.plaza_id), cli.area_id, sid);
        const std::uint16_t cur = rm ? static_cast<std::uint16_t>(rm->members.size()) : 0u;
        const std::uint16_t maxp = rm ? static_cast<std::uint16_t>(rm->max_players) : 4u;
        std::vector<std::uint8_t> out;
        append_u16_be(out, sid);
        append_u16_be(out, cur);
        append_u16_be(out, 0u);
        append_u16_be(out, maxp);
        append_u16_be(out, cur);
        send_lbs(cli, 0x02u, 0x6403u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6404u: {  // SLOTSTATUS
        const std::uint16_t sid = (payload.size() >= 2u) ? read_u16_be(payload.data()) : 1u;
        const GameRoom* rm = world_.find_room_by_slot(title_, std::max<std::uint16_t>(1u, cli.plaza_id), cli.area_id, sid);
        std::uint8_t st = 1u;  // 1 = free
        if (rm) {
            if (rm->jp_status == 4u || (rm->room_stat & 0x40000000u) != 0u || rm->members.size() >= rm->max_players) {
                st = 4u;  // busy/full/in-game
            } else {
                st = rm->jp_status;
            }
        }
        std::vector<std::uint8_t> out;
        append_u16_be(out, sid);
        out.push_back(st);
        send_lbs(cli, 0x02u, 0x6404u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6405u: {  // SLOTPWDPROT
        const std::uint16_t sid = (payload.size() >= 2u) ? read_u16_be(payload.data()) : 1u;
        const GameRoom* rm = world_.find_room_by_slot(title_, std::max<std::uint16_t>(1u, cli.plaza_id), cli.area_id, sid);
        std::vector<std::uint8_t> out;
        append_u16_be(out, sid);
        out.push_back((rm && !rm->password.empty()) ? 1u : 0u);
        send_lbs(cli, 0x02u, 0x6405u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6407u: {  // CREATESLOT
        const std::uint16_t sid = (payload.size() >= 2u) ? read_u16_be(payload.data()) : 1u;
        const std::uint16_t pid = std::max<std::uint16_t>(1u, cli.plaza_id);
        const std::uint16_t aid = std::max<std::uint16_t>(1u, cli.area_id);
        const AreaChannel* ch = world_.find_channel_by_plaza_area(title_, pid, aid);
        if (!ch || world_.find_room_by_slot(title_, pid, aid, sid) != nullptr) {
            send_lbs_error(cli, 0x6407u, pkt_id, "<BODY><CENTER>Slot is already in use.<END>");
            return;
        }
        RoomMember host;
        host.user_id = cli.user_id;
        host.transport = TransportKind::JpTcp;
        host.region = ClientRegion::NtscJ;
        host.handle_16 = cli.nickname;
        host.jp_id_6 = cli.handle_id6;
        host.transport_conn_id = cli.conn_id;
        if (const AccountRecord* acc = world_.find_account_by_id(cli.user_id)) host.profile = acc->profile;

        GameRoom* rm = world_.create_room(title_, ch->channel_oid, sid, cli.nickname, "", 4u, 1u, 0u, host);
        if (!rm) {
            send_lbs_error(cli, 0x6407u, pkt_id, "<BODY><CENTER>Cannot create room.<END>");
            return;
        }
        cli.slot_id = rm->slot_id;
        cli.room_oid = rm->room_oid;

        std::vector<std::uint8_t> out;
        append_u16_be(out, rm->slot_id);
        send_lbs(cli, 0x02u, 0x6407u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6406u: {  // JOINGAME: [u16_be slot_id] + optional EncStr password
        if (payload.size() < 2u) return;
        const std::uint16_t sid = read_u16_be(payload.data());
        std::string pass;
        if (payload.size() >= 6u) {
            std::size_t off = 2u;
            pass = decode_jp_enc_str(payload, off, cli.xor_seed, pkt_id).value_or("");
        }
        GameRoom* rm = world_.find_room_by_slot(
            title_, std::max<std::uint16_t>(1u, cli.plaza_id), std::max<std::uint16_t>(1u, cli.area_id), sid);
        if (!rm) {
            send_lbs_error(cli, 0x6406u, pkt_id, "<BODY><CENTER>Room not found.<END>");
            return;
        }

        RoomMember joiner;
        joiner.user_id = cli.user_id;
        joiner.transport = TransportKind::JpTcp;
        joiner.region = ClientRegion::NtscJ;
        joiner.handle_16 = cli.nickname;
        joiner.jp_id_6 = cli.handle_id6;
        joiner.transport_conn_id = cli.conn_id;
        if (const AccountRecord* acc = world_.find_account_by_id(cli.user_id)) joiner.profile = acc->profile;

        const auto st = world_.join_room(rm->room_oid, pass, joiner);
        if (st != WorldState::JoinRoomStatus::Ok) {
            send_lbs_error(cli,
                           0x6406u,
                           pkt_id,
                           st == WorldState::JoinRoomStatus::WrongPassword ? "<BODY><CENTER>Wrong password.<END>"
                                                                           : "<BODY><CENTER>Room is full.<END>");
            return;
        }
        cli.slot_id = sid;
        cli.room_oid = rm->room_oid;

        std::vector<std::uint8_t> ans;
        append_u16_be(ans, sid);
        send_lbs(cli, 0x02u, 0x6406u, pkt_id, 0x00u, ans);

        // Broadcast 0x6503 PLAYERSTATBC to existing JP members in slot
        std::vector<std::uint8_t> bc;
        append_user_wire_record(bc, joiner.jp_id_6, joiner.handle_16, joiner.profile);
        for (auto& [cid, peer] : lbs_clients_) {
            if (peer.conn_id != cli.conn_id && peer.room_oid == rm->room_oid) {
                send_lbs(peer, 0x10u, 0x6503u, peer.server_pkt_id++, 0x00u, bc);
            }
        }
        return;
    }
    case 0x6408u: {  // EXITSLOTLIST
        send_lbs(cli, 0x02u, 0x6408u, pkt_id, 0x00u, {});
        return;
    }
    case 0x6409u: {  // SLOTTIMER
        const std::uint16_t sid = (payload.size() >= 2u) ? read_u16_be(payload.data()) : 1u;
        std::vector<std::uint8_t> out;
        append_u16_be(out, sid);
        append_u16_be(out, 1800u);
        send_lbs(cli, 0x02u, 0x6409u, pkt_id, 0x00u, out);
        return;
    }
    case 0x640Au: {  // PLAYERSTATS (Room Members)
        const std::uint16_t sid = (payload.size() >= 2u) ? read_u16_be(payload.data()) : cli.slot_id;
        const GameRoom* rm = (cli.room_oid != 0)
                                 ? world_.find_room_by_oid(cli.room_oid)
                                 : world_.find_room_by_slot(title_, std::max<std::uint16_t>(1u, cli.plaza_id), cli.area_id, sid);
        std::vector<std::uint8_t> out;
        append_u16_be(out, sid);
        out.push_back(3u);
        out.push_back(rm ? static_cast<std::uint8_t>(rm->members.size()) : 0u);
        if (rm) {
            for (const auto& m : rm->members) {
                const std::string id6 = m.jp_id_6.empty() ? "USPEER" : m.jp_id_6;
                append_user_wire_record(out, id6, m.handle_16, m.profile);
            }
        }
        send_lbs(cli, 0x02u, 0x640Au, pkt_id, 0x00u, out);
        return;
    }
    case 0x640Bu: {  // SLOTATTRIB2 (12B)
        const std::uint16_t sid = (payload.size() >= 2u) ? read_u16_be(payload.data()) : cli.slot_id;
        const GameRoom* rm = world_.find_room_by_slot(title_, std::max<std::uint16_t>(1u, cli.plaza_id), cli.area_id, sid);
        const std::uint16_t maxp = rm ? static_cast<std::uint16_t>(rm->max_players) : 4u;
        std::vector<std::uint8_t> out;
        append_u16_be(out, sid);
        append_u16_be(out, maxp);
        append_u16_be(out, 4u);
        append_u16_be(out, 1u);
        append_u16_be(out, 4u);
        append_u16_be(out, 1u);
        send_lbs(cli, 0x02u, 0x640Bu, pkt_id, 0x00u, out);
        return;
    }
    case 0x6412u: {  // MATCH_ENTRY_USER (6B)
        const std::uint16_t sid = (payload.size() >= 2u) ? read_u16_be(payload.data()) : cli.slot_id;
        std::vector<std::uint8_t> out;
        append_u16_be(out, sid);
        append_u16_be(out, 1u);
        append_u16_be(out, 0u);
        send_lbs(cli, 0x02u, 0x6412u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6413u: {
        std::vector<std::uint8_t> out = {0x00, 0x00, 0x00};
        send_lbs(cli, 0x02u, 0x6413u, pkt_id, 0x00u, out);
        return;
    }

    case 0x6501u: {  // CANCELSLOT (Room Exit)
        const std::uint32_t old_roid = cli.room_oid;
        cli.room_oid = 0;
        cli.slot_id = 0;
        send_lbs(cli, 0x02u, 0x6501u, pkt_id, 0x00u, {});
        if (old_roid != 0) {
            bool was_host = false;
            const bool destroyed = world_.leave_room(old_roid, cli.user_id, &was_host);
            if (destroyed && was_host) {
                std::vector<std::uint8_t> msg;
                append_jp_plain_str(msg, "<LF=6><BODY><CENTER>Host cancelled game.<END>");
                broadcast_room_lbs(old_roid, 0x6505u, msg);
            } else {
                std::vector<std::uint8_t> lv;
                append_jp_plain_str(lv, cli.handle_id6);
                broadcast_room_lbs(old_roid, 0x6502u, lv);
            }
        }
        return;
    }

    case 0x6504u: {  // MATCH_ENTRY (ready / finalize creation)
        const std::uint8_t enter = payload.empty() ? 1u : payload[0];
        std::uint8_t player_num = 1u;
        if (GameRoom* rm = world_.find_room_by_oid(cli.room_oid)) {
            for (auto& m : rm->members) {
                if (m.user_id == cli.user_id) {
                    m.ready = (enter != 0u);
                    player_num = static_cast<std::uint8_t>(m.slot_index + 1u);
                }
            }
            if (rm->jp_status == 2u) rm->jp_status = 3u;
        }
        const std::uint8_t ans[1] = {enter};
        send_lbs(cli, 0x02u, 0x6504u, pkt_id, 0x00u, ans);

        const std::uint8_t ok_bc[4] = {0x00u, player_num, 0x00u, 0x00u};
        broadcast_room_lbs(cli.room_oid, 0x6506u, ok_bc);
        return;
    }

    case 0x6509u: {  // SCENESELECT (SetRoomProperty: [u32_be prop])
        std::uint32_t prop = (payload.size() >= 4u) ? read_u32_be(payload.data()) : 0x00110001u;
        std::uint16_t sid = cli.slot_id;
        if (GameRoom* rm = world_.find_room_by_oid(cli.room_oid)) {
            rm->jp_prop = prop;
            rm->scenario_id = static_cast<std::uint16_t>(prop & 0x00FFu);
            sid = rm->slot_id;
        }
        std::vector<std::uint8_t> out;
        append_u16_be(out, sid);
        append_u32_be(out, prop);
        send_lbs(cli, 0x02u, 0x6509u, pkt_id, 0x00u, out);
        broadcast_room_lbs(cli.room_oid, 0x650Au, out);
        return;
    }

    case 0x650Au: {  // SLOTSCENTYPE
        const std::uint16_t sid = (payload.size() >= 2u) ? read_u16_be(payload.data()) : cli.slot_id;
        const GameRoom* rm = world_.find_room_by_slot(title_, std::max<std::uint16_t>(1u, cli.plaza_id), cli.area_id, sid);
        std::vector<std::uint8_t> out;
        append_u16_be(out, sid);
        append_u32_be(out, rm ? rm->jp_prop : 0x00110001u);
        send_lbs(cli, 0x02u, 0x650Au, pkt_id, 0x00u, out);
        return;
    }

    // --- Room Rules Setup (0x6601..0x660E) ---
    case 0x6601u:
    case 0x6602u: {
        const std::uint16_t sid = (payload.size() >= 2u) ? read_u16_be(payload.data()) : cli.slot_id;
        std::vector<std::uint8_t> out = {0x01u};
        append_u16_be(out, sid);
        send_lbs(cli, 0x02u, cmd, pkt_id, 0x00u, out);
        return;
    }
    case 0x6603u: {
        const auto rspecs = rules_for_title(title_);
        const std::uint8_t cnt[1] = {static_cast<std::uint8_t>(rspecs.size())};
        send_lbs(cli, 0x02u, 0x6603u, pkt_id, 0x00u, cnt);
        return;
    }
    case 0x6604u: {
        const std::uint8_t ridx = (payload.size() >= 3u) ? payload[2] : 0u;
        const auto rspecs = rules_for_title(title_);
        std::vector<std::uint8_t> out = {ridx};
        append_jp_plain_str(out, ridx < rspecs.size() ? rspecs[ridx].label : "Rule");
        send_lbs(cli, 0x02u, 0x6604u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6605u: {
        const std::uint8_t ridx = (payload.size() >= 3u) ? payload[2] : 0u;
        const std::uint8_t out[2] = {ridx, 1u};
        send_lbs(cli, 0x02u, 0x6605u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6606u: {
        const std::uint8_t ridx = (payload.size() >= 3u) ? payload[2] : 0u;
        const GameRoom* rm = world_.find_room_by_oid(cli.room_oid);
        const std::uint8_t cur = (rm && ridx < rm->jp_rules.size()) ? rm->jp_rules[ridx] : 0u;
        const std::uint8_t out[2] = {ridx, cur};
        send_lbs(cli, 0x02u, 0x6606u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6607u: {
        const std::uint8_t ridx = (payload.size() >= 3u) ? payload[2] : 0u;
        const auto rspecs = rules_for_title(title_);
        const std::uint8_t n = (ridx < rspecs.size()) ? static_cast<std::uint8_t>(rspecs[ridx].choices.size()) : 1u;
        const std::uint8_t out[2] = {ridx, n};
        send_lbs(cli, 0x02u, 0x6607u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6608u: {
        const std::uint8_t ridx = (payload.size() >= 3u) ? payload[2] : 0u;
        const std::uint8_t cidx = (payload.size() >= 4u) ? payload[3] : 0u;
        const auto rspecs = rules_for_title(title_);
        const char* cname = (ridx < rspecs.size() && cidx < rspecs[ridx].choices.size())
                                ? rspecs[ridx].choices[cidx]
                                : "Default";
        std::vector<std::uint8_t> out = {ridx, cidx};
        append_jp_plain_str(out, cname);
        send_lbs(cli, 0x02u, 0x6608u, pkt_id, 0x00u, out);
        return;
    }
    case 0x660Eu: {
        const std::uint8_t ridx = (payload.size() >= 3u) ? payload[2] : 0u;
        const std::uint8_t cidx = (payload.size() >= 4u) ? payload[3] : 0u;
        const std::uint8_t out[3] = {ridx, cidx, 0u};
        send_lbs(cli, 0x02u, 0x660Eu, pkt_id, 0x00u, out);
        return;
    }
    case 0x6609u: {  // SLOTNAME
        std::size_t off = 0;
        const auto title_str = decode_jp_enc_str(payload, off, cli.xor_seed, pkt_id).value_or("ROOM");
        if (GameRoom* rm = world_.find_room_by_oid(cli.room_oid)) {
            rm->name = title_str;
            std::vector<std::uint8_t> bc;
            append_u16_be(bc, rm->slot_id);
            append_jp_plain_str(bc, rm->name);
            broadcast_area_lbs(rm->plaza_id, rm->area_id, 0x6402u, bc);
        }
        send_lbs(cli, 0x02u, 0x6609u, pkt_id, 0x00u, {});
        return;
    }
    case 0x660Au: {  // SLOTPASSWD
        std::size_t off = 0;
        const auto pw = decode_jp_enc_str(payload, off, cli.xor_seed, pkt_id).value_or("");
        if (GameRoom* rm = world_.find_room_by_oid(cli.room_oid)) {
            rm->password = pw;
        }
        send_lbs(cli, 0x02u, 0x660Au, pkt_id, 0x00u, {});
        return;
    }
    case 0x660Bu: {  // SETRULE
        if (payload.size() >= 2u) {
            const std::uint8_t ridx = payload[0];
            const std::uint8_t cidx = payload[1];
            if (GameRoom* rm = world_.find_room_by_oid(cli.room_oid)) {
                if (ridx < rm->jp_rules.size()) rm->jp_rules[ridx] = cidx;
                if (ridx == 0u) rm->max_players = std::clamp<std::uint32_t>(cidx + 1u, 1u, 4u);
                else if (ridx == 2u) rm->difficulty = cidx;
                else if (ridx == 3u) rm->friendly_fire = cidx;
                else if (ridx == 4u) rm->nightmare = cidx;
                else if (ridx == 5u) rm->infinity = cidx;
            }
        }
        const std::uint8_t ok1[1] = {0x01u};
        send_lbs(cli, 0x02u, 0x660Bu, pkt_id, 0x00u, ok1);
        return;
    }
    case 0x660Cu: {  // ROOM_SET_FINISH
        send_lbs(cli, 0x02u, 0x660Cu, pkt_id, 0x00u, {});
        return;
    }

    // --- Chat, Mail, Gestures & lbs:// Info Pages ---
    case 0x6701u: {  // CHATIN (qsw = 0x10)
        std::size_t off = 0;
        const auto msg = decode_jp_enc_str(payload, off, cli.xor_seed, pkt_id).value_or("");
        std::vector<std::uint8_t> bc;
        append_jp_plain_str(bc, cli.handle_id6);
        append_jp_plain_str(bc, cli.nickname);
        append_jp_plain_str(bc, msg);
        // a=0, b=0, c=0, d=0 displays across both lobby and pre-game room screens
        bc.insert(bc.end(), {0x00u, 0x00u, 0x00u, 0x00u});
        if (cli.room_oid != 0) {
            broadcast_room_lbs(cli.room_oid, 0x6702u, bc);
        } else {
            broadcast_area_lbs(cli.plaza_id, cli.area_id, 0x6702u, bc);
        }
        return;
    }
    case 0x670Du: {  // EVENTDAT (avatar gestures / room sync)
        std::size_t off = 0;
        const auto rcpt_id = decode_jp_enc_str(payload, off, cli.xor_seed, pkt_id).value_or("");
        const auto blob = decode_jp_enc_bytes(payload, off, cli.xor_seed, pkt_id).value_or(std::vector<std::uint8_t>{});
        std::vector<std::uint8_t> ans;
        append_jp_plain_str(ans, rcpt_id.size() == 6u ? rcpt_id : "000000");
        send_lbs(cli, 0x02u, 0x670Du, pkt_id, 0x00u, ans);

        std::vector<std::uint8_t> bc;
        append_jp_plain_str(bc, cli.handle_id6);
        append_jp_plain_bytes(bc, blob);
        for (auto& [cid, peer] : lbs_clients_) {
            if (peer.handle_id6 == rcpt_id) {
                send_lbs(peer, 0x10u, 0x670Eu, peer.server_pkt_id++, 0x00u, bc);
                break;
            }
        }
        return;
    }
    case 0x6801u:
    case 0x6802u: {  // lbs:// GETINFO / POSTINFO -> [PlainStr url][PlainStr html]
        std::size_t off = 0;
        const auto path = decode_jp_enc_str(payload, off, cli.xor_seed, pkt_id).value_or("DATABASE.HTM");
        std::string html;
        if (path.find("DATABASE") != std::string::npos || path.find("RANK") != std::string::npos) {
            html = world_.render_database_html(title_, title_ == GameTitle::File1 ? opts_.f1_database : opts_.f2_database);
        } else {
            html =
                "<HTML><BODY BGCOLOR=\"#000000\" TEXT=\"#FFFFFF\"><CENTER>"
                "<H3>UmbrellaNet Information</H3><P>" +
                path + "</P></CENTER></BODY></HTML>";
        }
        std::vector<std::uint8_t> out;
        append_jp_plain_str(out, path);
        append_jp_plain_str(out, html);
        send_lbs(cli, 0x02u, cmd, pkt_id, 0x00u, out);
        return;
    }

    // --- Match Launch & Burst Job 7 (0x6508 -> 0x6910..0x6917) ---
    case 0x6508u: {  // STARTGAME (host sends qsw = 0x10)
        if (cli.room_oid == 0) return;
        const std::uint32_t gsess = world_.start_match(cli.room_oid);
        if (gsess == 0) return;
        for (auto& [cid, peer] : lbs_clients_) {
            if (peer.room_oid == cli.room_oid) {
                peer.active_gamesess = gsess;
                user_last_gamesess_[peer.user_id] = gsess;
            }
        }
        // Broadcast 0x6910 GETREADY to all JP players in slot
        broadcast_room_lbs(cli.room_oid, 0x6910u, {});
        return;
    }
    case 0x6911u: {  // PLAYERCOUNT
        const GameRoom* rm = world_.find_room_by_oid(cli.room_oid);
        const std::uint8_t pcnt =
            rm ? static_cast<std::uint8_t>(std::max<std::size_t>(1u, rm->members.size())) : std::uint8_t{1};
        const std::uint8_t n[1] = {pcnt};
        send_lbs(cli, 0x02u, 0x6911u, pkt_id, 0x00u, n);
        return;
    }
    case 0x6912u: {  // PLAYERNUMBER (1-based: 1..4 -> client subtracts 1 for mcsls_w.me!)
        std::uint8_t pnum = 1u;
        if (const GameRoom* rm = world_.find_room_by_oid(cli.room_oid)) {
            for (const auto& m : rm->members) {
                if (m.user_id == cli.user_id) {
                    pnum = static_cast<std::uint8_t>(m.slot_index + 1u);
                    break;
                }
            }
        }
        const std::uint8_t out[1] = {pnum};
        send_lbs(cli, 0x02u, 0x6912u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6913u: {  // PLAYERSTAT (MatchOpponentInfo)
        const std::uint8_t idx1 = payload.empty() ? 1u : payload[0];
        const GameRoom* rm = world_.find_room_by_oid(cli.room_oid);
        const RoomMember* target = nullptr;
        if (rm) {
            for (const auto& m : rm->members) {
                if (m.slot_index + 1u == idx1) {
                    target = &m;
                    break;
                }
            }
            if (!target && idx1 >= 1u && idx1 <= rm->members.size()) {
                target = &rm->members[idx1 - 1u];
            }
        }
        std::vector<std::uint8_t> out = {idx1, 1u};
        static constexpr std::array<std::uint8_t, 240> kZero{};
        if (target) {
            const std::string id6 = target->jp_id_6.empty() ? "USPEER" : target->jp_id_6;
            append_user_wire_record(out, id6, target->handle_16, target->profile);
        } else {
            append_user_wire_record(out, cli.handle_id6, cli.nickname, kZero);
        }
        out.insert(out.end(), {0x00u, 0x00u, 0x06u});
        send_lbs(cli, 0x02u, 0x6913u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6917u: {  // PLAYERSCORE (23B)
        const std::uint8_t idx1 = payload.empty() ? 1u : payload[0];
        const GameRoom* rm = world_.find_room_by_oid(cli.room_oid);
        std::vector<std::uint8_t> out = {idx1};
        append_u16_be(out, rm ? rm->scenario_id : 1u);
        out.resize(23u, 0u);
        send_lbs(cli, 0x02u, 0x6917u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6915u: {  // GAMESESSION (19B: [00 0F][15 ASCII digits][00 00])
        char gbuf[16];
        std::snprintf(gbuf, sizeof(gbuf), "%015u", cli.active_gamesess ? cli.active_gamesess : 2u);
        std::vector<std::uint8_t> out;
        append_jp_plain_str(out, std::string_view(gbuf, 15u));
        append_u16_be(out, 0u);
        send_lbs(cli, 0x02u, 0x6915u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6914u: {  // GAMEDIFF (F1 = 18B [00 10 + 16B]; F2 = 34B [00 20 + 32B]!)
        const GameRoom* rm = world_.find_room_by_oid(cli.room_oid);
        const std::size_t rule_len = (title_ == GameTitle::File1) ? 16u : 32u;
        std::vector<std::uint8_t> tail(rule_len, 0u);
        tail[0] = 1u;
        tail[1] = rm ? rm->difficulty : 1u;
        tail[2] = rm ? rm->friendly_fire : 0u;
        if (title_ == GameTitle::File2 && rm) {
            tail[5] = rm->nightmare;
            tail[6] = rm->infinity;
        }
        std::vector<std::uint8_t> out;
        append_jp_plain_bytes(out, tail);
        send_lbs(cli, 0x02u, 0x6914u, pkt_id, 0x00u, out);
        return;
    }
    case 0x6916u: {  // GSINFO (14B: [00 04][ipv4][00 02][port][00 00 1E 00])
        std::vector<std::uint8_t> out;
        append_u16_be(out, 4u);
        append_u32_be(out, public_ip_host_);
        append_u16_be(out, 2u);
        append_u16_be(out, gs_tcp_.port());
        out.insert(out.end(), {0x00u, 0x00u, 0x1Eu, 0x00u});
        send_lbs(cli, 0x02u, 0x6916u, pkt_id, 0x00u, out);
        return;
    }

    default: {
        if (qsw == 0x01u) {
            send_lbs(cli, 0x02u, cmd, pkt_id, 0x00u, {});
        }
        return;
    }
    }
}

// --- GSLOGIN & TCP Game Relay ---

void JpTitleService::send_mcsls_to_relay_conn(std::uint32_t relay_conn_id,
                                              std::span<const std::uint8_t> jp_wire_frame) {
    if (gs_clients_.find(relay_conn_id) == gs_clients_.end()) return;
    gs_tcp_.send(relay_conn_id, jp_wire_frame);
}

void JpTitleService::on_gs_connect(std::uint32_t conn_id, std::uint32_t peer_ip) {
    RelayClient rc;
    rc.conn_id = conn_id;
    rc.peer_ip = peer_ip;
    rc.login_pkt_id = static_cast<std::uint16_t>(1u + (conn_id & 0x7FFFu));
    rc.last_rx_ms = steady_millis();
    auto [it, _] = gs_clients_.emplace(conn_id, std::move(rc));

    // Server speaks first on accept(): 12-byte GSLOGIN (0x1031, who=0x28, qsw=0x01, len=0)
    std::uint8_t hello[12] = {0x28u, 0x01u, 0x10u, 0x31u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0xFFu, 0xFFu, 0xFFu};
    write_u16_be(hello + 6u, it->second.login_pkt_id);
    gs_tcp_.send(conn_id, hello);
}

void JpTitleService::on_gs_disconnect(std::uint32_t conn_id) {
    auto it = gs_clients_.find(conn_id);
    if (it == gs_clients_.end()) return;
    RelayClient& rc = it->second;
    if (rc.room_oid != 0) {
        if (GameRoom* rm = world_.find_room_by_oid(rc.room_oid)) {
            for (auto& m : rm->members) {
                if (m.user_id == rc.user_id && m.relay_conn_id == conn_id) {
                    m.relay_conn_id = 0;
                    m.in_game_connected = false;
                }
            }
            bool any_live = false;
            for (const auto& m : rm->members) {
                if (m.in_game_connected) any_live = true;
            }
            if (!any_live) {
                world_.destroy_room(rc.room_oid);
            }
        }
    }
    gs_clients_.erase(it);
}

void JpTitleService::on_gs_data(std::uint32_t conn_id, std::span<const std::uint8_t> bytes) {
    auto it = gs_clients_.find(conn_id);
    if (it == gs_clients_.end()) return;
    RelayClient& rc = it->second;
    rc.last_rx_ms = steady_millis();
    rc.rx_buf.insert(rc.rx_buf.end(), bytes.begin(), bytes.end());

    // Step 1: Await 22-byte GSLOGIN answer (82 02 10 31 00 0A <pid_hi> <pid_lo> 00 FF FF FF <10_ascii_digits>)
    if (!rc.gs_authenticated) {
        if (rc.rx_buf.size() < 22u) return;
        if (rc.rx_buf[0] != 0x82u || rc.rx_buf[1] != 0x02u || read_u16_be(rc.rx_buf.data() + 2u) != 0x1031u ||
            read_u16_be(rc.rx_buf.data() + 4u) != 10u) {
            gs_tcp_.abort(conn_id);
            gs_clients_.erase(conn_id);
            return;
        }
        const std::uint16_t rx_pid = read_u16_be(rc.rx_buf.data() + 6u);
        const std::string_view enc10(reinterpret_cast<const char*>(rc.rx_buf.data() + 12u), 10u);
        const auto sess8 = mmbbc_decode(enc10, rx_pid);
        rc.rx_buf.erase(rc.rx_buf.begin(), rc.rx_buf.begin() + 22);

        if (!sess8) {
            gs_tcp_.abort(conn_id);
            gs_clients_.erase(conn_id);
            return;
        }
        const WebSessionTicket* ticket = world_.find_jp_web_session(*sess8);
        if (!ticket) {
            gs_tcp_.abort(conn_id);
            gs_clients_.erase(conn_id);
            return;
        }

        rc.user_id = ticket->user_id;
        auto git = user_last_gamesess_.find(rc.user_id);
        rc.gamesess_id = (git != user_last_gamesess_.end()) ? git->second : 0u;
        GameRoom* rm = world_.find_room_by_gamesess(title_, rc.gamesess_id);
        if (!rm) {
            gs_tcp_.abort(conn_id);
            gs_clients_.erase(conn_id);
            return;
        }

        rc.room_oid = rm->room_oid;
        rc.gs_authenticated = true;
        for (auto& m : rm->members) {
            if (m.user_id == rc.user_id) {
                m.relay_conn_id = conn_id;
                m.in_game_connected = true;
            }
        }
        if (log_) {
            log_("[jp-gs:" + std::string(game_module_id(title_)) + "] GSLOGIN OK uid=" + std::to_string(rc.user_id) +
                 " room=" + std::to_string(rc.room_oid) + " gamesess=" + std::to_string(rc.gamesess_id));
        }
        // NO server reply packet on GSLOGIN! Client immediately streams mcsls frames.
    }

    // Step 2: Delimit mcsls TCP outer frames by wire_len = rx_buf[0]
    while (!rc.rx_buf.empty()) {
        const std::uint8_t wire_len = rc.rx_buf[0];
        if (wire_len < 2u || wire_len > 205u) {
            gs_tcp_.abort(conn_id);
            on_gs_disconnect(conn_id);
            return;
        }
        if (rc.rx_buf.size() < wire_len) break;

        std::vector<std::uint8_t> frame(rc.rx_buf.begin(), rc.rx_buf.begin() + wire_len);
        rc.rx_buf.erase(rc.rx_buf.begin(), rc.rx_buf.begin() + wire_len);
        world_.route_from_jp_mcsls(rc.room_oid, rc.user_id, frame);
        if (gs_clients_.find(conn_id) == gs_clients_.end()) return;
    }
}

}  // namespace umbrellanet
