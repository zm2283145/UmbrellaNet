// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace umbrellanet {

enum class GameTitle : std::uint8_t {
    File1 = 1,  // Resident Evil Outbreak (SLUS-20765 / SLPM-65428) -> module "reobf1"
    File2 = 2,  // Resident Evil Outbreak File #2 (SLUS-20984 / SLES-53319 / SLPM-65692) -> module "reobf2"
};

enum class ClientRegion : std::uint8_t {
    NtscU = 0,
    Pal = 1,
    NtscJ = 2,
};

enum class TransportKind : std::uint8_t {
    JpTcp = 0,
    SnapUdp = 1,
};

using LogCallback = std::function<void(const std::string& line)>;

struct ServerOptions {
    std::string bind_ip = "0.0.0.0";
    std::string public_ip = "127.0.0.1";

    // Shared HTTP portal (US/PAL regweb + JP KDDI CRS-*.jsp + /api/status)
    std::uint16_t http_port = 8080;

    // US & PAL pre-lobby TCP gate (app01.reo.capcom.sf.yav4.com) & SNAP UDP service (snap01)
    std::uint16_t app01_tcp_port = 10127;
    std::uint16_t snap_udp_port = 9090;
    bool snap_use_challenge = false;  // false = direct Blowfish(password) ticket; true = cmd 0x40/0x41 SNAP-SWAN

    // JP KDDI / Capcom cnLBS TCP lobby & GSLOGIN TCP game relay ports
    std::uint16_t f1_lbs_tcp_port = 8300;
    std::uint16_t f1_gs_tcp_port = 8690;
    std::uint16_t f2_lbs_tcp_port = 8200;
    std::uint16_t f2_gs_tcp_port = 8590;

    // Optional built-in UDP DNS responder (0 = disabled, 53 = standard PS2 DNS)
    std::uint16_t dns_udp_port = 0;
    std::string dnas_ip;  // Optional separate IPv4 for gate1.*.dnas.playstation.org (defaults to public_ip if empty)

    bool enable_reobf1 = true;
    bool enable_reobf2 = true;
    bool auto_register_on_login = true;
    bool verbose_wire_log = false;

    // Optional external account store hook (e.g. OpenMedius PostgreSQL AccountStore).
    // Returns true if registration/authentication is allowed.
    using AccountDbCallback = std::function<bool(std::string_view username, std::string_view password, bool is_register)>;
    AccountDbCallback account_db_callback;

    std::string f1_top_infor =
        "<BODY><LF=1><SIZE=3><COLOR=3><CENTER>UmbrellaNet - Resident Evil Outbreak<BR>"
        "<SIZE=2><COLOR=2>US SNAP & JP Cross-Region Server Online.<END>";
    std::string f2_top_infor =
        "<BODY><LF=1><SIZE=3><COLOR=3><CENTER>UmbrellaNet - Outbreak File #2<BR>"
        "<SIZE=2><COLOR=2>US / PAL SNAP & JP Cross-Region Server Online.<END>";
    std::string f1_database =
        "<HTML><HEAD><TITLE>UmbrellaNet Database</TITLE></HEAD>"
        "<!--<GAME-STYLE>\"BACK=ON:mmbb://BACK_TO_MENU\"</GAME-STYLE>-->"
        "<BODY BGCOLOR=\"#000000\" TEXT=\"#FFFFFF\" LINK=\"#66CCFF\"><CENTER>"
        "<H3>UMBRELLANET SURVIVOR DATABASE</H3>"
        "<P>Resident Evil Outbreak (US SNAP &amp; JP Cross-Region)</P>"
        "<P><A HREF=\"mmbb://BACK_TO_MENU\">Return to Lobby</A></P>"
        "</CENTER></BODY></HTML>";
    std::string f2_database =
        "<HTML><HEAD><TITLE>UmbrellaNet File #2 Database</TITLE></HEAD>"
        "<!--<GAME-STYLE>\"BACK=ON:mmbb://BACK_TO_MENU\"</GAME-STYLE>-->"
        "<BODY BGCOLOR=\"#000000\" TEXT=\"#FFFFFF\" LINK=\"#66CCFF\"><CENTER>"
        "<H3>UMBRELLANET FILE #2 DATABASE</H3>"
        "<P>Resident Evil Outbreak File #2 (US / PAL SNAP &amp; JP Cross-Region)</P>"
        "<P><A HREF=\"mmbb://BACK_TO_MENU\">Return to Lobby</A></P>"
        "</CENTER></BODY></HTML>";
    std::string f1_motd = "<BODY><CENTER>Welcome to UmbrellaNet (Outbreak File 1)<END>";
    std::string f2_motd = "<BODY><CENTER>Welcome to UmbrellaNet (Outbreak File #2)<END>";
};

struct BoundPorts {
    std::uint16_t http_port = 0;
    std::uint16_t app01_tcp_port = 0;
    std::uint16_t snap_udp_port = 0;
    std::uint16_t f1_lbs_tcp_port = 0;
    std::uint16_t f1_gs_tcp_port = 0;
    std::uint16_t f2_lbs_tcp_port = 0;
    std::uint16_t f2_gs_tcp_port = 0;
    std::uint16_t dns_udp_port = 0;
};

struct PlayerSessionView {
    std::uint32_t user_id = 0;
    std::string username;
    std::string nickname;
    std::string jp_handle_id;
    GameTitle game = GameTitle::File1;
    ClientRegion region = ClientRegion::NtscU;
    TransportKind transport = TransportKind::SnapUdp;
    std::uint32_t channel_oid = 0;
    std::uint32_t room_oid = 0;
    std::string channel_name;
    std::string room_name;
    std::string scenario_name;
    std::uint32_t peer_ip = 0;
    std::uint64_t connected_s = 0;
    bool in_game = false;
};

struct RoomMemberSummary {
    std::uint32_t user_id = 0;
    std::string username;
    std::string nickname;
    ClientRegion region = ClientRegion::NtscU;
    TransportKind transport = TransportKind::SnapUdp;
    std::int16_t character_id = -1;
    std::int16_t character_kind = 0;
    bool is_host = false;
    bool in_game_connected = false;
};

struct RoomSummaryView {
    std::uint32_t room_oid = 0;
    GameTitle game = GameTitle::File1;
    std::uint16_t plaza_id = 0;
    std::uint16_t area_id = 0;
    std::uint16_t slot_id = 0;
    std::string name;
    std::string town_name;
    std::string area_name;
    std::string scenario_name;
    ClientRegion host_region = ClientRegion::NtscU;
    std::string host_name;
    std::uint32_t cur_players = 0;
    std::uint32_t max_players = 4;
    std::uint16_t scenario_id = 0;
    std::uint8_t difficulty = 0;
    bool has_password = false;
    bool friendly_fire = false;
    bool nightmare = false;
    bool infinity = false;
    bool in_game = false;
    std::uint64_t age_s = 0;
    std::vector<RoomMemberSummary> members;
};

struct GameModuleSnapshot {
    std::string module_id;  // "reobf1" or "reobf2"
    bool enabled = true;
    std::size_t online_players = 0;
    std::size_t open_rooms = 0;
    std::size_t active_matches = 0;
    std::vector<PlayerSessionView> players;
    std::vector<RoomSummaryView> rooms;
};

struct ServerSnapshot {
    bool running = false;
    std::string public_ip;
    BoundPorts ports;
    std::size_t registered_accounts = 0;
    GameModuleSnapshot reobf1{"reobf1", true, 0, 0, 0, {}, {}};
    GameModuleSnapshot reobf2{"reobf2", true, 0, 0, 0, {}, {}};
};

constexpr const char* game_module_id(GameTitle title) noexcept {
    return title == GameTitle::File1 ? "reobf1" : "reobf2";
}

}  // namespace umbrellanet
