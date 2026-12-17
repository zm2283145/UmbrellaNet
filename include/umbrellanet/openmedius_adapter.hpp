// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "umbrellanet/server.hpp"
#include "umbrellanet/types.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace umbrellanet::openmedius {

// SNAP SKU IDs & KDDI Title IDs used as OpenMedius GameModuleConfig::app_ids.
inline constexpr std::int32_t kReobf1UsSnapSkuId = 51936;  // 0xCAE0 (SLUS-20765 v1.01 & v2.00)
inline constexpr std::int32_t kReobf1JpKddiAppId = 2;      // /00000002/ (SLPM-65428)

inline constexpr std::int32_t kReobf2UsSnapSkuId = 51737;   // 0xCA19 (SLUS-20984)
inline constexpr std::int32_t kReobf2PalSnapSkuId = 51955;  // 0xCAF3 (SLES-53319)
inline constexpr std::int32_t kReobf2JpKddiAppId = 10;      // /00000010/ (SLPM-65692)

// All PS2 hostnames resolved by Outbreak File 1 & File 2 across NTSC-U/C, PAL, and NTSC-J.
inline constexpr std::array<const char*, 6> kRequiredDnsHostnames = {
    "app01.reo.capcom.sf.yav4.com",
    "snap01.reo.capcom.sf.yav4.com",
    "snap01.capcom.client.sf.yav4.com",
    "regweb.reo.capcom.sf.yav4.com",
    "www01.kddi-mmbb.jp",
    "kddi-mmbb.jp",
};

inline constexpr const char* kSupportedDiscordFields =
    "status,server_region,town,area,room_name,scenario,difficulty,friendly_fire,"
    "nightmare,infinity,max_agents,agents_count,host,players_only,roster,game_region,password,runtime,end_reason";

// Standalone mirror of omega::online::ServerConfig::GameModuleConfig so UmbrellaNet builds cleanly
// both standalone and when included inside OpenMedius.
struct ModuleConfigMirror {
    std::string id;
    std::string name;
    std::string platform_family = "PS2";
    std::string status = "online";
    std::string pool_mode = "local";
    std::string pool_endpoint;
    bool separate_users = true;
    std::vector<std::int32_t> app_ids;
    std::string regions_label;
    std::string cover_url;
    std::string discord_webhook_url;
    std::string supported_fields;
    bool operator==(const ModuleConfigMirror&) const = default;
};

// Populates any omega::online::ServerConfig::GameModuleConfig-compatible struct for Outbreak File 1 ("reobf1").
template <typename GameModuleConfigT = ModuleConfigMirror>
inline GameModuleConfigT make_reobf1_module() {
    GameModuleConfigT m;
    m.id = "reobf1";
    m.name = "Resident Evil Outbreak";
    m.platform_family = "PS2 / Cross-Play";
    m.status = "online";
    m.pool_mode = "local";
    m.separate_users = true;
    m.app_ids = {kReobf1UsSnapSkuId, kReobf1JpKddiAppId};
    m.regions_label = "NTSC-U/C (SLUS-20765 · 51936) · NTSC-J (SLPM-65428 · 00000002)";
    m.cover_url = "";
    m.supported_fields = kSupportedDiscordFields;
    return m;
}

// Populates any omega::online::ServerConfig::GameModuleConfig-compatible struct for Outbreak File #2 ("reobf2").
template <typename GameModuleConfigT = ModuleConfigMirror>
inline GameModuleConfigT make_reobf2_module() {
    GameModuleConfigT m;
    m.id = "reobf2";
    m.name = "Resident Evil Outbreak File #2";
    m.platform_family = "PS2 / Cross-Play";
    m.status = "online";
    m.pool_mode = "local";
    m.separate_users = true;
    m.app_ids = {kReobf2UsSnapSkuId, kReobf2PalSnapSkuId, kReobf2JpKddiAppId};
    m.regions_label = "NTSC-U/C (SLUS-20984 · 51737) · PAL (SLES-53319 · 51955) · NTSC-J (SLPM-65692 · 00000010)";
    m.cover_url = "";
    m.supported_fields = kSupportedDiscordFields;
    return m;
}

// Populates any omega::online::ServerConfig::DiscordCardConfig-compatible struct for "reobf1" or "reobf2".
template <typename DiscordCardConfigT>
inline DiscordCardConfigT make_discord_card(std::string_view game_id) {
    DiscordCardConfigT card{};
    const bool is_f2 = (game_id == "reobf2");
    card.bot_username = "UmbrellaNet";
    card.title_us = is_f2 ? "Resident Evil Outbreak File #2 (NTSC-U/C)" : "Resident Evil Outbreak (NTSC-U/C)";
    card.title_pal = is_f2 ? "Resident Evil Outbreak File #2 (PAL)" : "Resident Evil Outbreak (PAL)";
    card.title_jp = is_f2 ? "Biohazard Outbreak File 2 (NTSC-J)" : "Biohazard Outbreak (NTSC-J)";
    card.mission_subtitle_prefix = "Scenario: ";
    card.host_prefix = "Host: ";
    card.player_show_codename = false;
    card.fields = {
        {"status", "Status", true, true},
        {"town", "Town / Plaza", true, true},
        {"area", "Area", true, true},
        {"room_name", "Room", true, true},
        {"scenario", "Scenario", true, true},
        {"difficulty", "Difficulty", true, true},
        {"friendly_fire", "Friendly Fire", false, true},
        {"nightmare", "Nightmare", false, true},
        {"infinity", "Infinity", false, true},
        {"server_region", "Server Region", false, true},
        {"game_region", "Game Region", false, true},
        {"max_agents", "Max Survivors", false, true},
        {"agents_count", "Survivors", true, true},
        {"host", "Host", false, false},
        {"players_only", "Survivors List", false, false},
        {"roster", "Roster", true, false},
        {"password", "Password", false, true},
        {"runtime", "Session Time", true, true},
        {"end_reason", "Match Result", false, true},
    };
    return card;
}

// Registers all SNAP & KDDI hostnames on an omega::online::DnsResponder-compatible instance.
template <typename DnsResponderT>
inline void register_dns_hosts(DnsResponderT& responder, std::uint32_t public_ipv4_host_order) {
    for (const char* host : kRequiredDnsHostnames) {
        responder.add(std::string(host), public_ipv4_host_order);
    }
}

// Comma-separated dns_names= helper for omega_server config files.
inline std::string format_dns_names_config_value() {
    std::string out;
    for (std::size_t i = 0; i < kRequiredDnsHostnames.size(); ++i) {
        if (i > 0) out.push_back(',');
        out.append(kRequiredDnsHostnames[i]);
    }
    return out;
}

// Embedded runtime controller matching OpenMedius's UyaDmeServer start/poll/stop lifecycle.
class EmbeddedHost {
public:
    explicit EmbeddedHost(ServerOptions opts = {}, LogCallback log = {})
        : opts_(std::move(opts)), log_(std::move(log)) {}

    // Synchronizes reobf1 / reobf2 enabled flags from OpenMedius's ServerConfig::game_modules vector.
    ~EmbeddedHost() { stop(); }

    EmbeddedHost(const EmbeddedHost&) = delete;
    EmbeddedHost& operator=(const EmbeddedHost&) = delete;
    EmbeddedHost(EmbeddedHost&&) noexcept = default;
    EmbeddedHost& operator=(EmbeddedHost&&) noexcept = default;

    template <typename GameModuleConfigRange>
    void sync_from_modules(const GameModuleConfigRange& modules) {
        for (const auto& mod : modules) {
            const bool active = (mod.status == "online" && mod.pool_mode == "local");
            if (mod.id == "reobf1") {
                opts_.enable_reobf1 = active;
            } else if (mod.id == "reobf2") {
                opts_.enable_reobf2 = active;
            }
        }
    }

    bool start(std::string* error = nullptr) {
        if (!opts_.enable_reobf1 && !opts_.enable_reobf2) return true;
        server_ = std::make_unique<UmbrellaNetServer>(opts_, log_);
        return server_->start(error);
    }

    bool start_background(std::string* error = nullptr) {
        if (!opts_.enable_reobf1 && !opts_.enable_reobf2) return true;
        server_ = std::make_unique<UmbrellaNetServer>(opts_, log_);
        return server_->start_background(error);
    }

    void poll(int timeout_ms = 0) {
        if (server_) server_->poll(timeout_ms);
    }

    void stop() {
        if (server_) {
            server_->stop();
            server_.reset();
        }
    }

    bool is_running() const noexcept { return server_ && server_->is_running(); }

    ServerSnapshot snapshot() const {
        if (!server_) {
            ServerSnapshot s;
            s.public_ip = opts_.public_ip;
            s.reobf1.enabled = opts_.enable_reobf1;
            s.reobf2.enabled = opts_.enable_reobf2;
            return s;
        }
        return server_->snapshot();
    }

    BoundPorts bound_ports() const { return server_ ? server_->bound_ports() : BoundPorts{}; }
    UmbrellaNetServer* raw_server() noexcept { return server_.get(); }

private:
    ServerOptions opts_;
    LogCallback log_;
    std::unique_ptr<UmbrellaNetServer> server_;
};

}  // namespace umbrellanet::openmedius
