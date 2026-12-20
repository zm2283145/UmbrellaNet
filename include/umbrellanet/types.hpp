// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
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

struct TeammateClearInfo {
    std::string name;
    std::uint8_t alive_status = 0;  // 0 = dead / absent, >0 = survived
    std::uint8_t character_id = 0;  // 0..7 = Kevin..Cindy
};

struct MatchClearRecord {
    GameTitle game = GameTitle::File1;
    bool cleared = true;                  // body[0] != 0 on retail app01 (0x63, 0x01)
    std::uint8_t mode = 0;                // F1: 0=Scenario Mode, 1=Free Mode; F2: rank_kind
    std::uint8_t scenario_id = 0;         // body[2]
    std::uint8_t difficulty = 0;          // Preserved alias / JP difficulty
    std::string login;                    // Submitter SNAP login / handle
    std::string gamesess;                 // JP session ID or login alias
    std::uint8_t alive_status = 1;        // Player alive/clear status byte
    std::uint8_t character_id = 0;        // 0..7 = Kevin..Cindy
    std::uint32_t clear_time_frames = 0;  // 30 fps ticks
    std::uint32_t result_points = 0;
    std::array<TeammateClearInfo, 3> teammates{};
    std::array<std::uint32_t, 8> net_diagnostics{};
    std::vector<std::string> players;
    std::uint64_t recorded_ms = 0;
};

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

    // Optional Bearer / query token protecting /api/admin/* and /admin actions (empty = open on local/LAN).
    std::string admin_token;

    // Optional external account store hook (e.g. OpenMedius PostgreSQL AccountStore).
    // Returns true if registration/authentication is allowed.
    using AccountDbCallback = std::function<bool(std::string_view username, std::string_view password, bool is_register)>;
    AccountDbCallback account_db_callback;

    // Optional JSON file persistence path & external DB hook for 0x6301 / JP match rankings.
    std::string rankings_json_path;
    using MatchResultCallback = std::function<void(const MatchClearRecord& record)>;
    MatchResultCallback match_result_callback;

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

struct InventorySlotTelemetry {
    std::uint8_t slot_index = 0;     // 1..255 in D_003967D0 (0 = empty)
    std::int32_t item_id = -1;       // ItemId (0x00..0x1C8+) when known, -1 if unseeded
    std::string item_name;           // e.g. "Kevin's .45 Auto", "Handgun", "First Aid Spray", or "Unknown Item"
    std::string item_category = "empty";  // Vector icon category key ("handgun", "shotgun", "herb_green", etc.)
    std::int16_t count = -1;         // Remaining ammo / stack count when known (-1 if unknown)
    std::int16_t uses_observed = 0;  // Shots / uses observed over Channel 5 op 0
    bool equipped = false;
    bool is_pack_slot = false;       // true = Yoko knapsack / special slot
};

struct LivePlayerTelemetry {
    bool active = false;             // True once in-game NETAQ packets have been decoded for this member
    std::uint8_t slot_index = 0;     // 0..3 (mcsls_w.me)
    std::int16_t character_id = -1;  // 0=Kevin..7=Cindy
    std::uint8_t costume = 0;
    std::uint8_t npc_model = 0;      // 0 = main character, >0 = NPC skin (model + 1)
    std::string character_name;      // e.g. "Kevin Ryman", "Yoko Suzuki", "NPC #12"
    std::uint16_t room_id = 0;       // Current scenario room ID (unk1E2)
    std::string room_name = "Waiting Room";  // e.g. "J's BAR", "Rooftop", "Main Hall"
    float pos_x = 0.0f;
    float pos_y = 0.0f;
    float pos_z = 0.0f;
    std::int16_t yaw = 0;
    std::int16_t hp = 0;
    std::int16_t max_hp = 0;
    std::uint32_t status_flags = 0;  // 0x1 bleed, 0x2 poison, 0x8|0x10 dying, 0x20 dead, 0x120 down
    std::string condition = "Unknown";
    bool bleeding = false;
    bool poisoned = false;
    bool dying = false;
    bool down = false;
    bool dead = false;
    bool zombified = false;
    std::uint8_t virus_stage = 0;    // 0 (<50%), 1 (50-79%), 2 (80-89%), 3 (>=90%)
    std::uint8_t virus_min_pct = 0;
    std::uint8_t virus_max_pct = 49;
    std::uint8_t action = 0;         // act[0] (2 = aiming/firing)
    std::uint8_t hand_slot = 0;      // ItemSlot index in hand (0 or 0xFF = unarmed)
    std::int32_t equipped_item_id = -1;
    std::string equipped_weapon = "Unarmed";
    std::string equipped_category = "unarmed";
    std::int16_t equipped_ammo = -1;
    std::int32_t personal_item_id = -1;
    std::string personal_item_name;
    std::string personal_item_icon = "personal_none";
    std::string personal_item_note;
    bool has_backpack = false;
    std::vector<std::uint8_t> inventory_slots;       // 4 main slot indices (0 = empty)
    std::vector<std::uint8_t> pack_slots;            // 4 knapsack / special slot indices (0 = empty)
    std::vector<InventorySlotTelemetry> items;       // Materialized main inventory slots (4 fixed slots incl. empty or populated)
    std::vector<InventorySlotTelemetry> pack_items;  // Materialized 4-slot backpack items when has_backpack
    std::uint64_t packets_decoded = 0;
    std::uint64_t last_update_s = 0;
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
    LivePlayerTelemetry telemetry;
};

struct RoomMemberSummary {
    std::uint32_t user_id = 0;
    std::uint8_t slot_index = 0;
    std::string username;
    std::string nickname;
    ClientRegion region = ClientRegion::NtscU;
    TransportKind transport = TransportKind::SnapUdp;
    std::int16_t character_id = -1;
    std::int16_t character_kind = 0;
    bool is_host = false;
    bool in_game_connected = false;
    bool disconnected = false;
    std::string depart_reason;  // "", "disconnected", "quit_downed", or "died"
    std::uint64_t departed_elapsed_s = 0;
    std::uint64_t died_elapsed_s = 0;
    LivePlayerTelemetry telemetry;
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
    std::uint32_t launched_players = 0;
    std::uint32_t max_players = 4;
    std::uint16_t scenario_id = 0;
    std::uint8_t difficulty = 0;
    bool has_password = false;
    bool friendly_fire = false;
    bool nightmare = false;
    bool infinity = false;
    bool in_game = false;
    std::uint64_t age_s = 0;
    std::uint64_t wait_limit_s = 1800;
    std::uint64_t match_elapsed_s = 0;
    std::uint16_t rng_seed = 0;
    std::uint64_t mcsls_packets = 0;
    std::vector<RoomMemberSummary> members;
    std::vector<RoomMemberSummary> departed_members;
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
