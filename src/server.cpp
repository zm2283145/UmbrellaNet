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
        default: out.push_back(c); break;
        }
    }
    return out;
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

    // 4. Unified HTTP Portal (regweb + JP CRS-*.jsp + /api/status)
    http_ = std::make_unique<HttpPortal>(opts_, world_, [this]() { return status_json_locked(); }, log_);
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
                    rv.cur_players = static_cast<std::uint32_t>(rm->members.size());
                    rv.max_players = rm->max_players;
                    rv.scenario_id = rm->scenario_id;
                    rv.difficulty = rm->difficulty;
                    rv.has_password = !rm->password.empty();
                    rv.in_game = (rm->jp_status == 4u) || ((rm->room_stat & 0x40000000u) != 0u);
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
        << "\"modules\":{"
        << "\"reobf1\":{\"enabled\":" << (s.reobf1.enabled ? "true" : "false")
        << ",\"online_players\":" << s.reobf1.online_players
        << ",\"open_rooms\":" << s.reobf1.open_rooms
        << ",\"active_matches\":" << s.reobf1.active_matches << "},"
        << "\"reobf2\":{\"enabled\":" << (s.reobf2.enabled ? "true" : "false")
        << ",\"online_players\":" << s.reobf2.online_players
        << ",\"open_rooms\":" << s.reobf2.open_rooms
        << ",\"active_matches\":" << s.reobf2.active_matches << "}"
        << "}}\n";
    return oss.str();
}

}  // namespace umbrellanet
