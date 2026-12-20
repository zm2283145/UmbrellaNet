// SPDX-License-Identifier: GPL-3.0-or-later
#include "umbrellanet/server.hpp"
#include "umbrellanet/openmedius_adapter.hpp"

#include <sstream>

namespace umbrellanet {

namespace {

std::string json_escape(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
        case '"': out.append("\\\""); break;
        case '\\': out.append("\\\\"); break;
        case '\n': out.append("\\n"); break;
        case '\r': out.append("\\r"); break;
        case '\t': out.append("\\t"); break;
        default:
            if (static_cast<unsigned char>(c) < 0x20u) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(static_cast<unsigned char>(c)));
                out.append(buf);
            } else {
                out.push_back(c);
            }
            break;
        }
    }
    return out;
}

const char* region_label(ClientRegion r) noexcept {
    switch (r) {
    case ClientRegion::NtscU: return "NTSC-U";
    case ClientRegion::Pal: return "PAL";
    case ClientRegion::NtscJ: return "NTSC-J";
    }
    return "NTSC-U";
}

const char* transport_label(TransportKind t) noexcept {
    return t == TransportKind::SnapUdp ? "SNAP-UDP" : "JP-TCP";
}

// Minimal, zero-dependency JSON field extractors for /api/admin/* payloads.
std::optional<std::string> json_extract_string(std::string_view json, std::string_view key) {
    const std::string needle = "\"" + std::string(key) + "\"";
    std::size_t pos = json.find(needle);
    if (pos == std::string_view::npos) return std::nullopt;
    pos = json.find(':', pos + needle.size());
    if (pos == std::string_view::npos) return std::nullopt;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) ++pos;
    if (pos >= json.size() || json[pos] != '"') return std::nullopt;
    ++pos;
    std::string out;
    while (pos < json.size()) {
        const char c = json[pos++];
        if (c == '"') return out;
        if (c == '\\' && pos < json.size()) {
            const char e = json[pos++];
            switch (e) {
            case '"': out.push_back('"'); break;
            case '\\': out.push_back('\\'); break;
            case '/': out.push_back('/'); break;
            case 'n': out.push_back('\n'); break;
            case 'r': out.push_back('\r'); break;
            case 't': out.push_back('\t'); break;
            default: out.push_back(e); break;
            }
        } else {
            out.push_back(c);
        }
    }
    return std::nullopt;
}

std::optional<std::uint32_t> json_extract_u32(std::string_view json, std::string_view key) {
    if (auto sv = json_extract_string(json, key)) {
        char* end = nullptr;
        const unsigned long v = std::strtoul(sv->c_str(), &end, 10);
        if (end && *end == '\0') return static_cast<std::uint32_t>(v);
    }
    const std::string needle = "\"" + std::string(key) + "\"";
    std::size_t pos = json.find(needle);
    if (pos == std::string_view::npos) return std::nullopt;
    pos = json.find(':', pos + needle.size());
    if (pos == std::string_view::npos) return std::nullopt;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) ++pos;
    if (pos >= json.size() || json[pos] < '0' || json[pos] > '9') return std::nullopt;
    std::uint64_t val = 0;
    while (pos < json.size() && json[pos] >= '0' && json[pos] <= '9') {
        val = val * 10u + static_cast<unsigned>(json[pos] - '0');
        if (val > 0xFFFFFFFFull) return std::nullopt;
        ++pos;
    }
    return static_cast<std::uint32_t>(val);
}

void write_slot_array_json(std::ostringstream& oss, const std::vector<InventorySlotTelemetry>& arr) {
    oss << "[";
    for (std::size_t i = 0; i < arr.size(); ++i) {
        if (i > 0) oss << ",";
        const auto& it = arr[i];
        oss << "{"
            << "\"slot_index\":" << static_cast<unsigned>(it.slot_index) << ","
            << "\"item_id\":" << it.item_id << ","
            << "\"item_name\":\"" << json_escape(it.item_name) << "\","
            << "\"item_category\":\"" << json_escape(it.item_category) << "\","
            << "\"count\":" << it.count << ","
            << "\"uses_observed\":" << it.uses_observed << ","
            << "\"equipped\":" << (it.equipped ? "true" : "false") << ","
            << "\"is_pack_slot\":" << (it.is_pack_slot ? "true" : "false")
            << "}";
    }
    oss << "]";
}

void write_telemetry_json(std::ostringstream& oss, const LivePlayerTelemetry& t) {
    oss << "{"
        << "\"active\":" << (t.active ? "true" : "false") << ","
        << "\"slot_index\":" << static_cast<unsigned>(t.slot_index) << ","
        << "\"character_id\":" << t.character_id << ","
        << "\"costume\":" << static_cast<unsigned>(t.costume) << ","
        << "\"npc_model\":" << static_cast<unsigned>(t.npc_model) << ","
        << "\"character_name\":\"" << json_escape(t.character_name) << "\","
        << "\"room_id\":" << t.room_id << ","
        << "\"room_name\":\"" << json_escape(t.room_name) << "\","
        << "\"pos_x\":" << t.pos_x << ","
        << "\"pos_y\":" << t.pos_y << ","
        << "\"pos_z\":" << t.pos_z << ","
        << "\"yaw\":" << t.yaw << ","
        << "\"hp\":" << t.hp << ","
        << "\"max_hp\":" << t.max_hp << ","
        << "\"status_flags\":" << t.status_flags << ","
        << "\"condition\":\"" << json_escape(t.condition) << "\","
        << "\"bleeding\":" << (t.bleeding ? "true" : "false") << ","
        << "\"poisoned\":" << (t.poisoned ? "true" : "false") << ","
        << "\"dying\":" << (t.dying ? "true" : "false") << ","
        << "\"down\":" << (t.down ? "true" : "false") << ","
        << "\"dead\":" << (t.dead ? "true" : "false") << ","
        << "\"zombified\":" << (t.zombified ? "true" : "false") << ","
        << "\"virus_stage\":" << static_cast<unsigned>(t.virus_stage) << ","
        << "\"virus_min_pct\":" << static_cast<unsigned>(t.virus_min_pct) << ","
        << "\"virus_max_pct\":" << static_cast<unsigned>(t.virus_max_pct) << ","
        << "\"action\":" << static_cast<unsigned>(t.action) << ","
        << "\"hand_slot\":" << static_cast<unsigned>(t.hand_slot) << ","
        << "\"equipped_item_id\":" << t.equipped_item_id << ","
        << "\"equipped_weapon\":\"" << json_escape(t.equipped_weapon) << "\","
        << "\"equipped_category\":\"" << json_escape(t.equipped_category) << "\","
        << "\"equipped_ammo\":" << t.equipped_ammo << ","
        << "\"personal_item_id\":" << t.personal_item_id << ","
        << "\"personal_item_name\":\"" << json_escape(t.personal_item_name) << "\","
        << "\"personal_item_icon\":\"" << json_escape(t.personal_item_icon) << "\","
        << "\"personal_item_note\":\"" << json_escape(t.personal_item_note) << "\","
        << "\"has_backpack\":" << (t.has_backpack ? "true" : "false") << ","
        << "\"packets_decoded\":" << t.packets_decoded << ","
        << "\"last_update_s\":" << t.last_update_s << ","
        << "\"items\":";
    write_slot_array_json(oss, t.items);
    oss << ",\"pack_items\":";
    write_slot_array_json(oss, t.pack_items);
    oss << "}";
}

}  // namespace

UmbrellaNetServer::UmbrellaNetServer(ServerOptions opts, LogCallback log)
    : opts_(std::move(opts)), log_(std::move(log)) {}

UmbrellaNetServer::~UmbrellaNetServer() { stop(); }

bool UmbrellaNetServer::start(std::string* error) {
    std::lock_guard<std::mutex> lk(mu_);
    if (running_.load()) return true;

    const auto bind_ip = parse_ipv4(opts_.bind_ip);
    const auto pub_ip = parse_ipv4(opts_.public_ip);
    if (!bind_ip) {
        if (error) *error = "Invalid bind_ip: " + opts_.bind_ip;
        return false;
    }
    if (!pub_ip) {
        if (error) *error = "Invalid public_ip: " + opts_.public_ip;
        return false;
    }

    // Wire cross-region mcsls sinks between WorldState, SnapService, and JpTitleServices
    McslsSinkCallbacks sinks;
    sinks.send_snap_udp = [this](std::uint32_t snap_sid,
                                 std::uint32_t sender_uid,
                                 bool reliable,
                                 std::span<const std::uint8_t> inner) {
        if (snap_) snap_->send_mcsls_to_session(snap_sid, sender_uid, reliable, inner);
    };
    sinks.send_jp_tcp = [this](GameTitle game,
                               std::uint32_t relay_cid,
                               std::span<const std::uint8_t> jp_frame) {
        if (game == GameTitle::File1 && jp_f1_) jp_f1_->send_mcsls_to_relay_conn(relay_cid, jp_frame);
        if (game == GameTitle::File2 && jp_f2_) jp_f2_->send_mcsls_to_relay_conn(relay_cid, jp_frame);
    };
    world_.set_sinks(std::move(sinks));
    world_.set_rankings_persistence(opts_.rankings_json_path, opts_.match_result_callback);

    ports_ = BoundPorts{};

    // 1. US/PAL SNAP UDP (:9090) & app01 TCP (:10127)
    if (opts_.enable_reobf1 || opts_.enable_reobf2) {
        snap_ = std::make_unique<SnapService>(opts_, world_, log_);
        if (!snap_->start(*bind_ip, *pub_ip, opts_.snap_udp_port, error)) {
            snap_.reset();
            return false;
        }
        ports_.snap_udp_port = snap_->port();
        opts_.snap_udp_port = ports_.snap_udp_port;

        app01_ = std::make_unique<App01Gate>(opts_, world_, log_);
        if (!app01_->start(*bind_ip, opts_.app01_tcp_port, error)) {
            app01_.reset();
            snap_.reset();
            return false;
        }
        ports_.app01_tcp_port = app01_->port();
    }

    // 2. JP File 1 (cnLBS :8300 + GSLOGIN :8690)
    if (opts_.enable_reobf1) {
        jp_f1_ = std::make_unique<JpTitleService>(GameTitle::File1, opts_, world_, log_);
        if (!jp_f1_->start(*bind_ip, *pub_ip, opts_.f1_lbs_tcp_port, opts_.f1_gs_tcp_port, error)) {
            jp_f1_.reset();
            if (app01_) app01_->stop();
            if (snap_) snap_->stop();
            return false;
        }
        ports_.f1_lbs_tcp_port = jp_f1_->lbs_port();
        ports_.f1_gs_tcp_port = jp_f1_->gs_port();
    }

    // 3. JP File 2 (cnLBS :8200 + GSLOGIN :8590)
    if (opts_.enable_reobf2) {
        jp_f2_ = std::make_unique<JpTitleService>(GameTitle::File2, opts_, world_, log_);
        if (!jp_f2_->start(*bind_ip, *pub_ip, opts_.f2_lbs_tcp_port, opts_.f2_gs_tcp_port, error)) {
            jp_f2_.reset();
            if (jp_f1_) jp_f1_->stop();
            if (app01_) app01_->stop();
            if (snap_) snap_->stop();
            return false;
        }
        ports_.f2_lbs_tcp_port = jp_f2_->lbs_port();
        ports_.f2_gs_tcp_port = jp_f2_->gs_port();
    }

    // 4. Unified HTTP Portal (regweb + JP CRS-*.jsp + /admin + /api/admin/* + /api/status)
    http_ = std::make_unique<HttpPortal>(
        opts_,
        world_,
        [this]() { return status_json_locked(); },
        log_,
        [this](std::string_view method, std::string_view path, std::string_view query, std::string_view body) {
            return handle_admin_api_locked(method, path, query, body);
        });
    http_->set_lbs_ports(ports_.f1_lbs_tcp_port, ports_.f2_lbs_tcp_port);
    if (!http_->start(*bind_ip, opts_.http_port, error)) {
        http_.reset();
        if (jp_f2_) jp_f2_->stop();
        if (jp_f1_) jp_f1_->stop();
        if (app01_) app01_->stop();
        if (snap_) snap_->stop();
        return false;
    }
    ports_.http_port = http_->port();

    // 5. Optional Built-in UDP DNS Responder
    if (opts_.dns_udp_port != 0) {
        dns_ = std::make_unique<DnsServer>();
        for (const char* host : openmedius::kRequiredDnsHostnames) {
            dns_->add_host(host, *pub_ip);
        }
        const std::uint32_t dnas_v4 =
            opts_.dnas_ip.empty() ? *pub_ip : parse_ipv4(opts_.dnas_ip).value_or(*pub_ip);
        dns_->add_host("gate1.us.dnas.playstation.org", dnas_v4);
        dns_->add_host("gate1.eu.dnas.playstation.org", dnas_v4);
        dns_->add_host("gate1.jp.dnas.playstation.org", dnas_v4);
        dns_->add_host("gate1.us.dnas.playstaion.org", dnas_v4);
        dns_->add_host("gate1.eu.dnas.playstaion.org", dnas_v4);
        dns_->add_host("gate1.jp.dnas.playstaion.org", dnas_v4);

        if (!dns_->start(*bind_ip, opts_.dns_udp_port, error)) {
            dns_.reset();
            http_->stop();
            if (jp_f2_) jp_f2_->stop();
            if (jp_f1_) jp_f1_->stop();
            if (app01_) app01_->stop();
            if (snap_) snap_->stop();
            return false;
        }
        ports_.dns_udp_port = dns_->port();
    }

    running_.store(true);
    if (log_) {
        log_("[umbrellanet] listening public_ip=" + opts_.public_ip +
             " http=:" + std::to_string(ports_.http_port) +
             " admin=http://" + opts_.public_ip + ":" + std::to_string(ports_.http_port) + "/admin" +
             " app01=:" + std::to_string(ports_.app01_tcp_port) +
             " snap-udp=:" + std::to_string(ports_.snap_udp_port) +
             " f1(lbs=:" + std::to_string(ports_.f1_lbs_tcp_port) + ",gs=:" + std::to_string(ports_.f1_gs_tcp_port) + ")" +
             " f2(lbs=:" + std::to_string(ports_.f2_lbs_tcp_port) + ",gs=:" + std::to_string(ports_.f2_gs_tcp_port) + ")");
    }
    return true;
}

bool UmbrellaNetServer::start_background(std::string* error) {
    if (!start(error)) return false;
    stop_bg_.store(false);
    bg_thread_ = std::thread([this]() {
        while (!stop_bg_.load()) {
            poll(5);
        }
    });
    return true;
}

void UmbrellaNetServer::stop() {
    stop_bg_.store(true);
    if (bg_thread_.joinable()) {
        bg_thread_.join();
    }

    std::lock_guard<std::mutex> lk(mu_);
    running_.store(false);
    if (dns_) {
        dns_->stop();
        dns_.reset();
    }
    if (http_) {
        http_->stop();
        http_.reset();
    }
    if (jp_f2_) {
        jp_f2_->stop();
        jp_f2_.reset();
    }
    if (jp_f1_) {
        jp_f1_->stop();
        jp_f1_.reset();
    }
    if (app01_) {
        app01_->stop();
        app01_.reset();
    }
    if (snap_) {
        snap_->stop();
        snap_.reset();
    }
    ports_ = BoundPorts{};
}

void UmbrellaNetServer::poll(int timeout_ms) {
    std::lock_guard<std::mutex> lk(mu_);
    if (!running_.load()) return;

    if (dns_) dns_->poll();
    if (snap_) snap_->poll();
    if (app01_) app01_->poll(0);
    if (jp_f1_) jp_f1_->poll(0);
    if (jp_f2_) jp_f2_->poll(0);
    if (http_) http_->poll(timeout_ms);
}

BoundPorts UmbrellaNetServer::bound_ports() const {
    std::lock_guard<std::mutex> lk(mu_);
    return ports_;
}

AccountRecord* UmbrellaNetServer::create_or_update_account(std::string_view username, std::string_view password) {
    std::lock_guard<std::mutex> lk(mu_);
    return world_.register_or_update_account(username, password);
}

void UmbrellaNetServer::set_top_infor(std::string f1, std::string f2) {
    std::lock_guard<std::mutex> lk(mu_);
    if (!f1.empty()) opts_.f1_top_infor = std::move(f1);
    if (!f2.empty()) opts_.f2_top_infor = std::move(f2);
}

bool UmbrellaNetServer::kick_player(std::uint32_t user_id) {
    std::lock_guard<std::mutex> lk(mu_);
    return kick_player_locked(user_id);
}

bool UmbrellaNetServer::kick_player_locked(std::uint32_t user_id) {
    bool any = false;
    if (snap_ && snap_->kick_user(user_id)) any = true;
    if (jp_f1_ && jp_f1_->kick_user(user_id)) any = true;
    if (jp_f2_ && jp_f2_->kick_user(user_id)) any = true;
    return any;
}

bool UmbrellaNetServer::close_room(std::uint32_t room_oid) {
    std::lock_guard<std::mutex> lk(mu_);
    return close_room_locked(room_oid);
}

bool UmbrellaNetServer::close_room_locked(std::uint32_t room_oid) {
    if (!world_.find_room_by_oid(room_oid)) return false;
    if (snap_) snap_->on_room_force_closed(room_oid);
    if (jp_f1_) jp_f1_->on_room_force_closed(room_oid);
    if (jp_f2_) jp_f2_->on_room_force_closed(room_oid);
    return world_.destroy_room(room_oid);
}

bool UmbrellaNetServer::set_account_banned(std::uint32_t user_id, bool banned) {
    std::lock_guard<std::mutex> lk(mu_);
    if (!world_.set_account_banned(user_id, banned)) return false;
    if (banned) (void)kick_player_locked(user_id);
    return true;
}

bool UmbrellaNetServer::delete_account(std::uint32_t user_id) {
    std::lock_guard<std::mutex> lk(mu_);
    (void)kick_player_locked(user_id);
    return world_.delete_account(user_id);
}

void UmbrellaNetServer::clear_rankings(std::optional<GameTitle> game) {
    std::lock_guard<std::mutex> lk(mu_);
    world_.clear_match_results(game);
}

bool UmbrellaNetServer::seed_room_item_slot(std::uint32_t room_oid,
                                            std::uint8_t slot_index,
                                            std::uint16_t item_id,
                                            std::int16_t count) {
    std::lock_guard<std::mutex> lk(mu_);
    return world_.seed_room_item_slot(room_oid, slot_index, item_id, count);
}

ServerSnapshot UmbrellaNetServer::snapshot() const {
    std::lock_guard<std::mutex> lk(mu_);
    return snapshot_locked();
}

ServerSnapshot UmbrellaNetServer::snapshot_locked() const {
    ServerSnapshot s;
    s.running = running_.load();
    s.public_ip = opts_.public_ip;
    s.ports = ports_;
    s.registered_accounts = world_.account_count();

    auto scenario_name_for = [](GameTitle title, std::uint16_t sid) -> std::string {
        if (title == GameTitle::File1) {
            switch (sid) {
            case 1: return "Outbreak";
            case 2: return "Below Freezing Point";
            case 3: return "The Hive";
            case 4: return "Hellfire";
            case 5: return "Decisions, Decisions";
            default: return {};
            }
        }
        switch (sid) {
        case 1: return "Wild Things";
        case 2: return "Underbelly";
        case 3: return "Flashback";
        case 4: return "Desperate Times";
        case 5: return "End of the Road";
        case 6: return "Elimination 1";
        case 7: return "Elimination 2";
        case 8: return "Elimination 3";
        case 9: return "Showdown 1";
        case 10: return "Showdown 2";
        case 11: return "Showdown 3";
        default: return {};
        }
    };

    auto fill_mod = [&](GameTitle title, GameModuleSnapshot& out, bool enabled, const JpTitleService* jp) {
        out.module_id = game_module_id(title);
        out.enabled = enabled;
        if (snap_) {
            auto sp = snap_->active_players(title);
            out.players.insert(out.players.end(), sp.begin(), sp.end());
        }
        if (jp) {
            auto jp_pl = jp->active_players();
            out.players.insert(out.players.end(), jp_pl.begin(), jp_pl.end());
        }
        const std::uint64_t now_ms = steady_millis();
        for (auto& pv : out.players) {
            const GameRoom* rm = pv.room_oid ? world_.find_room_by_oid(pv.room_oid) : nullptr;
            const AreaChannel* ch = pv.channel_oid ? world_.find_channel_by_oid(pv.channel_oid) : nullptr;
            if (!ch && rm) {
                ch = world_.find_channel_by_plaza_area(title, rm->plaza_id, rm->area_id);
                if (ch) pv.channel_oid = ch->channel_oid;
            }
            if (ch) {
                if (ch->plaza_id == 0) {
                    pv.channel_name = "Mode Gate";
                } else if (title == GameTitle::File1) {
                    const char* town = (ch->plaza_id == 1) ? "Down Town" : "Up Town";
                    pv.channel_name = std::string(town) + " / Area " + std::to_string(ch->area_id);
                } else {
                    std::string plaza_name = "Plaza " + std::to_string(ch->plaza_id);
                    for (const auto& pd : world_.plazas(title)) {
                        if (pd.plaza_id == ch->plaza_id && !pd.display_name.empty()) {
                            plaza_name = pd.display_name;
                            break;
                        }
                    }
                    pv.channel_name = plaza_name + " / Area " + std::to_string(ch->area_id);
                }
            } else {
                pv.channel_name = (title == GameTitle::File2) ? "Outbreak File #2 Lobby" : "Outbreak Lobby";
            }
            if (rm) {
                pv.room_name = rm->name;
                pv.scenario_name = scenario_name_for(title, rm->scenario_id);
                pv.in_game = pv.in_game || (rm->jp_status == 4u) || ((rm->room_stat & 0x40000000u) != 0u);
                for (const auto& m : rm->members) {
                    if (m.user_id == pv.user_id) {
                        pv.telemetry = m.telemetry;
                        if (pv.telemetry.character_name.empty()) {
                            pv.telemetry.character_name =
                                WorldState::character_name(pv.telemetry.character_id, pv.telemetry.npc_model);
                        }
                        pv.telemetry.last_update_s =
                            (m.last_telemetry_ms > 0 && now_ms > m.last_telemetry_ms)
                                ? ((now_ms - m.last_telemetry_ms) / 1000u)
                                : 0u;
                        break;
                    }
                }
            }
        }
        out.online_players = out.players.size();

        for (const auto& p : world_.plazas(title)) {
            for (std::uint16_t a = 1; a <= p.area_count; ++a) {
                const AreaChannel* ch = world_.find_channel_by_plaza_area(title, p.plaza_id, a);
                if (!ch) continue;
                for (const GameRoom* rm : world_.list_rooms_in_channel(ch->channel_oid, false)) {
                    RoomSummaryView rv;
                    rv.room_oid = rm->room_oid;
                    rv.game = title;
                    rv.plaza_id = rm->plaza_id;
                    rv.area_id = rm->area_id;
                    rv.slot_id = rm->slot_id;
                    rv.name = rm->name;
                    if (title == GameTitle::File1) {
                        rv.town_name = (rm->plaza_id == 1) ? "Down Town" : "Up Town";
                    } else {
                        rv.town_name = !p.display_name.empty() ? p.display_name : ("Plaza " + std::to_string(rm->plaza_id));
                    }
                    rv.area_name = "Area " + std::to_string(rm->area_id);
                    rv.scenario_name = scenario_name_for(title, rm->scenario_id);
                    rv.cur_players = static_cast<std::uint32_t>(rm->members.size());
                    rv.max_players = rm->max_players;
                    rv.launched_players = std::min<std::uint32_t>(
                        rv.max_players,
                        static_cast<std::uint32_t>(rm->members.size() + rm->departed_members.size()));
                    rv.scenario_id = rm->scenario_id;
                    rv.difficulty = rm->difficulty;
                    rv.has_password = !rm->password.empty();
                    rv.friendly_fire = (rm->friendly_fire != 0);
                    rv.nightmare = (rm->nightmare != 0);
                    rv.infinity = (rm->infinity != 0);
                    rv.in_game = (rm->jp_status == 4u) || ((rm->room_stat & 0x40000000u) != 0u);
                    rv.age_s = (now_ms > rm->created_ms && rm->created_ms > 0) ? ((now_ms - rm->created_ms) / 1000u) : 0u;
                    // JP rule[1]: 0=5m (300s), 1=15m (900s), 2=30m (1800s); SNAP default = 30m (1800s)
                    const bool jp_host = !rm->members.empty() && rm->members.front().transport == TransportKind::JpTcp;
                    rv.wait_limit_s = !jp_host                  ? 1800u
                                      : (rm->jp_rules[1] == 0u) ? 300u
                                      : (rm->jp_rules[1] == 1u) ? 900u
                                                                : 1800u;
                    const std::uint64_t mstart = (rm->match_started_ms > 0) ? rm->match_started_ms : rm->created_ms;
                    rv.match_elapsed_s = rv.in_game && mstart > 0 && now_ms > mstart ? ((now_ms - mstart) / 1000u) : rv.age_s;
                    rv.rng_seed = rm->rng_seed;
                    rv.mcsls_packets = rm->mcsls_packets;

                    auto build_member_summary = [&](const RoomMember& m, bool is_host_slot) {
                        const AccountRecord* acc = world_.find_account_by_id(m.user_id);
                        RoomMemberSummary ms;
                        ms.user_id = m.user_id;
                        ms.slot_index = m.slot_index;
                        ms.username = acc ? acc->username : m.handle_16;
                        ms.nickname = !m.handle_16.empty() ? m.handle_16 : ms.username;
                        ms.region = m.region;
                        ms.transport = m.transport;
                        ms.is_host = is_host_slot;
                        ms.in_game_connected = m.in_game_connected;
                        ms.disconnected = m.disconnected;
                        ms.departed_elapsed_s = m.departed_elapsed_s;
                        ms.died_elapsed_s = m.died_elapsed_s;
                        bool has_mini = false;
                        for (std::size_t k = 0xC8u; k <= 0xCFu; ++k) {
                            if (m.profile[k] != 0u) {
                                has_mini = true;
                                break;
                            }
                        }
                        if (has_mini) {
                            ms.character_id = static_cast<std::int16_t>(
                                static_cast<std::uint16_t>(m.profile[0xC8]) |
                                (static_cast<std::uint16_t>(m.profile[0xC9]) << 8));
                            ms.character_kind = static_cast<std::int16_t>(
                                static_cast<std::uint16_t>(m.profile[0xCA]) |
                                (static_cast<std::uint16_t>(m.profile[0xCB]) << 8));
                        }
                        ms.telemetry = m.telemetry;
                        if (ms.telemetry.character_id < 0 && ms.character_kind == 0 && ms.character_id >= 0) {
                            ms.telemetry.character_id = ms.character_id;
                        }
                        if (ms.telemetry.character_name.empty()) {
                            ms.telemetry.character_name =
                                WorldState::character_name(ms.telemetry.character_id, ms.telemetry.npc_model);
                        }
                        if (ms.telemetry.max_hp <= 0) {
                            ms.telemetry.max_hp =
                                WorldState::character_default_max_hp(ms.telemetry.character_id, title, rm->hp_handicap);
                        }
                        ms.telemetry.last_update_s =
                            (m.last_telemetry_ms > 0 && now_ms > m.last_telemetry_ms)
                                ? ((now_ms - m.last_telemetry_ms) / 1000u)
                                : 0u;
                        if (ms.telemetry.character_id >= 0 && ms.character_id < 0) {
                            ms.character_id = ms.telemetry.character_id;
                        }
                        if (ms.telemetry.dead || ms.telemetry.zombified) {
                            ms.depart_reason = "died";
                        } else if (ms.disconnected && (ms.telemetry.down || ms.telemetry.dying)) {
                            ms.depart_reason = "quit_downed";
                        } else if (ms.disconnected) {
                            ms.depart_reason = "disconnected";
                        }
                        return ms;
                    };

                    for (std::size_t mi = 0; mi < rm->members.size(); ++mi) {
                        const bool is_host_member = (rm->members[mi].slot_index == 0u) || (mi == 0u && rm->departed_members.empty());
                        RoomMemberSummary ms = build_member_summary(rm->members[mi], is_host_member);
                        if (ms.is_host) {
                            rv.host_region = rm->members[mi].region;
                            rv.host_name = !ms.nickname.empty() ? ms.nickname : ms.username;
                        }
                        rv.members.push_back(std::move(ms));
                    }
                    for (const auto& dm : rm->departed_members) {
                        rv.departed_members.push_back(build_member_summary(dm, false));
                    }
                    if (rv.in_game) ++out.active_matches;
                    else ++out.open_rooms;
                    out.rooms.push_back(std::move(rv));
                }
            }
        }
    };

    fill_mod(GameTitle::File1, s.reobf1, opts_.enable_reobf1, jp_f1_.get());
    fill_mod(GameTitle::File2, s.reobf2, opts_.enable_reobf2, jp_f2_.get());
    return s;
}

std::string UmbrellaNetServer::status_json() const {
    std::lock_guard<std::mutex> lk(mu_);
    return status_json_locked();
}

std::string UmbrellaNetServer::status_json_locked() const {
    const ServerSnapshot s = snapshot_locked();
    auto write_mod = [](std::ostringstream& oss, const GameModuleSnapshot& mod) {
        oss << "{"
            << "\"enabled\":" << (mod.enabled ? "true" : "false") << ","
            << "\"online_players\":" << mod.online_players << ","
            << "\"open_rooms\":" << mod.open_rooms << ","
            << "\"active_matches\":" << mod.active_matches << ","
            << "\"players\":[";
        for (std::size_t i = 0; i < mod.players.size(); ++i) {
            if (i > 0) oss << ",";
            const auto& p = mod.players[i];
            oss << "{"
                << "\"user_id\":" << p.user_id << ","
                << "\"username\":\"" << json_escape(p.username) << "\","
                << "\"nickname\":\"" << json_escape(p.nickname) << "\","
                << "\"jp_handle_id\":\"" << json_escape(p.jp_handle_id) << "\","
                << "\"region\":\"" << region_label(p.region) << "\","
                << "\"transport\":\"" << transport_label(p.transport) << "\","
                << "\"channel_oid\":" << p.channel_oid << ","
                << "\"room_oid\":" << p.room_oid << ","
                << "\"channel_name\":\"" << json_escape(p.channel_name) << "\","
                << "\"room_name\":\"" << json_escape(p.room_name) << "\","
                << "\"scenario_name\":\"" << json_escape(p.scenario_name) << "\","
                << "\"peer_ip\":\"" << (p.peer_ip ? format_ipv4(p.peer_ip) : "") << "\","
                << "\"connected_s\":" << p.connected_s << ","
                << "\"in_game\":" << (p.in_game ? "true" : "false") << ","
                << "\"telemetry\":";
            write_telemetry_json(oss, p.telemetry);
            oss << "}";
        }
        oss << "],\"rooms\":[";
        for (std::size_t i = 0; i < mod.rooms.size(); ++i) {
            if (i > 0) oss << ",";
            const auto& r = mod.rooms[i];
            auto write_member_list = [](std::ostringstream& s_out, const std::vector<RoomMemberSummary>& vec) {
                s_out << "[";
                for (std::size_t j = 0; j < vec.size(); ++j) {
                    if (j > 0) s_out << ",";
                    const auto& m = vec[j];
                    s_out << "{"
                          << "\"user_id\":" << m.user_id << ","
                          << "\"slot_index\":" << static_cast<unsigned>(m.slot_index) << ","
                          << "\"username\":\"" << json_escape(m.username) << "\","
                          << "\"nickname\":\"" << json_escape(m.nickname) << "\","
                          << "\"region\":\"" << region_label(m.region) << "\","
                          << "\"transport\":\"" << transport_label(m.transport) << "\","
                          << "\"character_id\":" << m.character_id << ","
                          << "\"character_kind\":" << m.character_kind << ","
                          << "\"is_host\":" << (m.is_host ? "true" : "false") << ","
                          << "\"in_game_connected\":" << (m.in_game_connected ? "true" : "false") << ","
                          << "\"disconnected\":" << (m.disconnected ? "true" : "false") << ","
                          << "\"depart_reason\":\"" << json_escape(m.depart_reason) << "\","
                          << "\"departed_elapsed_s\":" << m.departed_elapsed_s << ","
                          << "\"died_elapsed_s\":" << m.died_elapsed_s << ","
                          << "\"telemetry\":";
                    write_telemetry_json(s_out, m.telemetry);
                    s_out << "}";
                }
                s_out << "]";
            };

            oss << "{"
                << "\"room_oid\":" << r.room_oid << ","
                << "\"plaza_id\":" << r.plaza_id << ","
                << "\"area_id\":" << r.area_id << ","
                << "\"slot_id\":" << r.slot_id << ","
                << "\"name\":\"" << json_escape(r.name) << "\","
                << "\"town_name\":\"" << json_escape(r.town_name) << "\","
                << "\"area_name\":\"" << json_escape(r.area_name) << "\","
                << "\"scenario_name\":\"" << json_escape(r.scenario_name) << "\","
                << "\"host_region\":\"" << region_label(r.host_region) << "\","
                << "\"host_name\":\"" << json_escape(r.host_name) << "\","
                << "\"cur_players\":" << r.cur_players << ","
                << "\"launched_players\":" << r.launched_players << ","
                << "\"max_players\":" << r.max_players << ","
                << "\"scenario_id\":" << r.scenario_id << ","
                << "\"difficulty\":" << static_cast<unsigned>(r.difficulty) << ","
                << "\"has_password\":" << (r.has_password ? "true" : "false") << ","
                << "\"friendly_fire\":" << (r.friendly_fire ? "true" : "false") << ","
                << "\"nightmare\":" << (r.nightmare ? "true" : "false") << ","
                << "\"infinity\":" << (r.infinity ? "true" : "false") << ","
                << "\"in_game\":" << (r.in_game ? "true" : "false") << ","
                << "\"age_s\":" << r.age_s << ","
                << "\"wait_limit_s\":" << r.wait_limit_s << ","
                << "\"match_elapsed_s\":" << r.match_elapsed_s << ","
                << "\"rng_seed\":" << r.rng_seed << ","
                << "\"mcsls_packets\":" << r.mcsls_packets << ","
                << "\"members\":";
            write_member_list(oss, r.members);
            oss << ",\"departed_members\":";
            write_member_list(oss, r.departed_members);
            oss << "}";
        }
        oss << "]}";
    };

    std::ostringstream oss;
    oss << "{"
        << "\"server\":\"UmbrellaNet\","
        << "\"running\":" << (s.running ? "true" : "false") << ","
        << "\"public_ip\":\"" << json_escape(s.public_ip) << "\","
        << "\"registered_accounts\":" << s.registered_accounts << ","
        << "\"ports\":{"
        << "\"http\":" << s.ports.http_port << ","
        << "\"app01_tcp\":" << s.ports.app01_tcp_port << ","
        << "\"snap_udp\":" << s.ports.snap_udp_port << ","
        << "\"f1_lbs_tcp\":" << s.ports.f1_lbs_tcp_port << ","
        << "\"f1_gs_tcp\":" << s.ports.f1_gs_tcp_port << ","
        << "\"f2_lbs_tcp\":" << s.ports.f2_lbs_tcp_port << ","
        << "\"f2_gs_tcp\":" << s.ports.f2_gs_tcp_port << ","
        << "\"dns_udp\":" << s.ports.dns_udp_port
        << "},"
        << "\"modules\":{\"reobf1\":";
    write_mod(oss, s.reobf1);
    oss << ",\"reobf2\":";
    write_mod(oss, s.reobf2);
    oss << "}}\n";
    return oss.str();
}

HttpPortal::AdminApiResponse UmbrellaNetServer::handle_admin_api_locked(std::string_view method,
                                                                        std::string_view path,
                                                                        std::string_view /*query*/,
                                                                        std::string_view body) {
    auto write_accounts = [&](std::ostringstream& oss) {
        oss << "[";
        bool first = true;
        for (const auto& [uid, acc] : world_.accounts()) {
            if (!first) oss << ",";
            first = false;
            oss << "{"
                << "\"user_id\":" << uid << ","
                << "\"username\":\"" << json_escape(acc.username) << "\","
                << "\"banned\":" << (acc.banned ? "true" : "false") << ","
                << "\"jp_f1_slots\":" << acc.jp_slots_f1.size() << ","
                << "\"jp_f2_slots\":" << acc.jp_slots_f2.size()
                << "}";
        }
        oss << "]";
    };

    auto write_rankings = [&](std::ostringstream& oss, GameTitle g) {
        const auto& recs = world_.recent_results(g);
        oss << "[";
        for (std::size_t i = 0; i < recs.size(); ++i) {
            if (i > 0) oss << ",";
            const auto& r = recs[recs.size() - 1u - i];
            oss << "{"
                << "\"login\":\"" << json_escape(!r.login.empty() ? r.login : r.gamesess) << "\","
                << "\"gamesess\":\"" << json_escape(r.gamesess) << "\","
                << "\"cleared\":" << (r.cleared ? "true" : "false") << ","
                << "\"mode\":" << static_cast<unsigned>(r.mode) << ","
                << "\"scenario_id\":" << static_cast<unsigned>(r.scenario_id) << ","
                << "\"difficulty\":" << static_cast<unsigned>(r.difficulty) << ","
                << "\"character_id\":" << static_cast<unsigned>(r.character_id) << ","
                << "\"clear_time_frames\":" << r.clear_time_frames << ","
                << "\"result_points\":" << r.result_points
                << "}";
        }
        oss << "]";
    };

    if (path == "/api/admin/overview" && method == "GET") {
        std::string st = status_json_locked();
        if (!st.empty() && st.back() == '\n') st.pop_back();
        std::ostringstream oss;
        oss << "{\"ok\":true,\"status\":" << st
            << ",\"motd\":{\"f1_top_infor\":\"" << json_escape(opts_.f1_top_infor)
            << "\",\"f2_top_infor\":\"" << json_escape(opts_.f2_top_infor) << "\"}"
            << ",\"accounts\":";
        write_accounts(oss);
        oss << ",\"rankings\":{\"reobf1\":";
        write_rankings(oss, GameTitle::File1);
        oss << ",\"reobf2\":";
        write_rankings(oss, GameTitle::File2);
        oss << "}}\n";
        return {200, oss.str()};
    }

    if (path == "/api/admin/kick" && method == "POST") {
        const auto uid = json_extract_u32(body, "user_id");
        if (!uid) return {400, "{\"ok\":false,\"error\":\"missing_user_id\"}\n"};
        const bool kicked = kick_player_locked(*uid);
        return {200, std::string("{\"ok\":true,\"kicked\":") + (kicked ? "true" : "false") + "}\n"};
    }

    if (path == "/api/admin/rooms/close" && method == "POST") {
        const auto roid = json_extract_u32(body, "room_oid");
        if (!roid) return {400, "{\"ok\":false,\"error\":\"missing_room_oid\"}\n"};
        const bool closed = close_room_locked(*roid);
        return {200, std::string("{\"ok\":true,\"closed\":") + (closed ? "true" : "false") + "}\n"};
    }

    if (path == "/api/admin/accounts") {
        if (method == "GET") {
            std::ostringstream oss;
            oss << "{\"ok\":true,\"accounts\":";
            write_accounts(oss);
            oss << "}\n";
            return {200, oss.str()};
        }
        if (method == "POST") {
            const std::string action = json_extract_string(body, "action").value_or("create");
            if (action == "create" || action == "reset_password") {
                const std::string u = json_extract_string(body, "username").value_or("");
                const std::string p = json_extract_string(body, "password").value_or("");
                if (u.empty() || u.size() > 14u || p.empty() || p.size() > 14u) {
                    return {400, "{\"ok\":false,\"error\":\"invalid_username_or_password\"}\n"};
                }
                AccountRecord* acc = world_.register_or_update_account(u, p);
                if (!acc) return {400, "{\"ok\":false,\"error\":\"create_failed\"}\n"};
                return {200, "{\"ok\":true,\"user_id\":" + std::to_string(acc->user_id) + "}\n"};
            }
            const auto uid = json_extract_u32(body, "user_id");
            if (!uid) return {400, "{\"ok\":false,\"error\":\"missing_user_id\"}\n"};
            if (action == "ban" || action == "unban") {
                const bool ban = (action == "ban");
                if (!world_.set_account_banned(*uid, ban)) return {404, "{\"ok\":false,\"error\":\"not_found\"}\n"};
                if (ban) (void)kick_player_locked(*uid);
                return {200, "{\"ok\":true}\n"};
            }
            if (action == "delete") {
                (void)kick_player_locked(*uid);
                if (!world_.delete_account(*uid)) return {404, "{\"ok\":false,\"error\":\"not_found\"}\n"};
                return {200, "{\"ok\":true}\n"};
            }
            return {400, "{\"ok\":false,\"error\":\"unknown_action\"}\n"};
        }
    }

    if (path == "/api/admin/motd" && method == "POST") {
        if (auto f1 = json_extract_string(body, "f1_top_infor")) opts_.f1_top_infor = std::move(*f1);
        if (auto f2 = json_extract_string(body, "f2_top_infor")) opts_.f2_top_infor = std::move(*f2);
        return {200, "{\"ok\":true}\n"};
    }

    if (path == "/api/admin/rankings/clear" && method == "POST") {
        const std::string g = json_extract_string(body, "game").value_or("all");
        if (g == "reobf1") world_.clear_match_results(GameTitle::File1);
        else if (g == "reobf2") world_.clear_match_results(GameTitle::File2);
        else world_.clear_match_results(std::nullopt);
        return {200, "{\"ok\":true}\n"};
    }

    return {404, "{\"ok\":false,\"error\":\"not_found\"}\n"};
}

}  // namespace umbrellanet
