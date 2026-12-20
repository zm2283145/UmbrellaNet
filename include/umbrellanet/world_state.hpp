// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "umbrellanet/types.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace umbrellanet {

struct AccountRecord {
    std::uint32_t user_id = 0;
    std::string username;
    std::string password;
    bool banned = false;
    std::array<std::uint8_t, 240> profile{};  // SNAP 0xF0 profile; first 0xD0 bytes mirror JP NetMiniData

    struct JpCharacterSlot {
        std::string handle_id;  // 6-char [0-9A-Z]{6}
        std::string nickname;   // <= 16 bytes
    };
    std::vector<JpCharacterSlot> jp_slots_f1;
    std::vector<JpCharacterSlot> jp_slots_f2;
};

struct PlazaDefinition {
    std::uint16_t plaza_id = 1;           // 1-based (1..2 in F1, 1..10 in F2)
    std::string category_name;            // F2 app01 (0x65, 0x03) category display name
    std::string category_short_id;        // F2 app01 category short ID
    std::string snap_channel_prefix;      // e.g. "obms", "obmf", "ob2p01".."ob2p10"
    std::string display_name;             // <= 15 chars for SNAP / <= 31 chars for JP
    std::string description;              // <BODY>...<END> lobby markup
    std::array<std::uint8_t, 8> rules{};  // F2 app01 8-byte plaza rules
    std::uint8_t character_mask = 0xFF;   // F2 JP PlazaTable +0x03
    std::uint32_t scenario_mask = 0x7FF;  // F2 JP PlazaTable +0x14 (scenarios 1..11)
    std::uint32_t scenario_mask2 = 0x7FF; // F2 JP PlazaTable +0x18 (forced scenarios)
    std::uint16_t area_count = 10;
    std::uint16_t rooms_per_area = 20;
};

struct AreaChannel {
    std::uint32_t channel_oid = 0;
    GameTitle game = GameTitle::File1;
    std::uint16_t plaza_id = 1;  // 0 for SNAP top mode-gate channel "obmft"
    std::uint16_t area_id = 1;   // 1-based
    std::string snap_name;       // e.g. "obmft", "obms01", "obmf01", "ob2p0101"
    std::string jp_name;         // e.g. "AREA 1"
    std::uint32_t max_users = 100;
};

struct RoomItemSlotState {
    bool known_id = false;
    bool manual_seed = false;
    std::uint16_t item_id = 0;
    std::int16_t count = -1;          // -1 when unknown, >= 0 when known/seeded
    std::int16_t uses_observed = 0;   // Incremented on Channel 5 op 0 (ItemSlot_UseOne)
    std::uint8_t owner_slot = 0xFFu;  // 0..3 when picked up / owned, 0xFF when on floor
};

struct RoomMember {
    std::uint32_t user_id = 0;
    std::uint8_t slot_index = 0;  // 0..3 (mcsls_w.me; 0 = initial room/session master)
    TransportKind transport = TransportKind::SnapUdp;
    ClientRegion region = ClientRegion::NtscU;
    std::string handle_16;        // SNAP handle (stripped of trailing '-') or JP nickname
    std::string jp_id_6;          // 6-char JP ID
    std::array<std::uint8_t, 240> profile{};
    bool ready = false;
    bool in_game_connected = false;
    std::uint32_t transport_conn_id = 0;  // JP cnLBS conn_id or SNAP session_id
    std::uint32_t relay_conn_id = 0;      // JP GSLOGIN TCP conn_id when attached

    // Per-peer JP fragment reassembler when bridging JP TCP -> US/PAL SNAP UDP
    std::vector<std::uint8_t> jp_frag_accum;
    std::uint8_t jp_frag_count = 0;

    // Passively decoded live in-game NETAQ telemetry (zero-mutation observer)
    LivePlayerTelemetry telemetry;
    std::uint64_t last_telemetry_ms = 0;
    bool had_ground_pickup = false;
    std::uint16_t last_combine_pair = 0;
    bool disconnected = false;
    std::uint64_t departed_elapsed_s = 0;
    std::uint64_t died_elapsed_s = 0;
    bool death_latched = false;
};

struct GameRoom {
    std::uint32_t room_oid = 0;
    GameTitle game = GameTitle::File1;
    std::uint32_t channel_oid = 0;
    std::uint16_t plaza_id = 1;
    std::uint16_t area_id = 1;
    std::uint16_t slot_id = 1;  // 1..30 within Area
    std::string name;
    std::string password;
    std::uint32_t max_players = 4;
    std::uint32_t flags = 1;
    std::uint32_t room_stat = 0;      // SNAP "STAT" bitpack (0x40000000 = in-game)
    std::uint32_t jp_prop = 0x00110001u;
    std::uint16_t scenario_id = 1;
    std::uint8_t difficulty = 1;      // 0=Easy, 1=Normal, 2=Hard, 3=Very Hard
    std::uint8_t friendly_fire = 0;
    std::uint8_t nightmare = 0;
    std::uint8_t infinity = 0;
    std::uint8_t hp_handicap = 0;     // File 2 D_00728450 index (0=1.0x, 1=0.8x, 2=0.5x, 3=0.3x)
    std::uint8_t jp_status = 1;       // 1=free, 2=creating, 3=waiting, 4=in-game
    std::array<std::uint8_t, 6> jp_rules{3, 1, 1, 0, 0, 0};
    std::uint32_t gamesess_id = 0;
    std::uint64_t created_ms = 0;
    std::uint64_t match_started_ms = 0;
    std::uint16_t rng_seed = 0;
    bool online_items_seeded = false;
    std::uint64_t mcsls_packets = 0;
    std::array<RoomItemSlotState, 256> item_slots{};
    std::vector<RoomMember> members;           // Up to 4 active members with distinct slot_index 0..3
    std::vector<RoomMember> departed_members;  // Members who disconnected mid-match while match remains live
};

struct WebSessionTicket {
    std::string sess8;  // Exact 8-digit decimal ID ("10000001".."99999999")
    std::uint32_t user_id = 0;
    std::string username;
    GameTitle game = GameTitle::File1;
    std::uint64_t created_ms = 0;
};

struct PointsRankEntry {
    std::string login_key;
    std::string display_name;
    std::uint64_t total_points = 0;
    std::uint32_t clears = 0;
    std::uint32_t runs = 0;
    std::uint8_t last_character_id = 0;
};

struct ClearTimeRankEntry {
    std::string login_key;
    std::string display_name;
    std::uint8_t scenario_id = 1;
    std::uint8_t mode = 0;
    std::uint8_t character_id = 0;
    std::uint32_t clear_time_frames = 0;  // 30 fps ticks
    std::uint32_t result_points = 0;
    std::array<TeammateClearInfo, 3> teammates{};
};

// Outbound mcsls delivery callbacks registered by SnapService and JpRelayService.
struct McslsSinkCallbacks {
    // Deliver a raw outer JP TCP mcsls frame ([u8 wire_len][u8 tag_slot][...]) to a JP TCP relay connection.
    std::function<void(GameTitle game, std::uint32_t relay_conn_id, std::span<const std::uint8_t> jp_wire_frame)>
        send_jp_tcp;
    // Deliver an inner mcsls payload ([u16_le (slot<<12)|len][AQ...]) to a SNAP UDP session.
    std::function<void(std::uint32_t snap_session_id,
                       std::uint32_t sender_user_id,
                       bool reliable,
                       std::span<const std::uint8_t> inner_mcsls_frame)>
        send_snap_udp;
};

class WorldState {
public:
    WorldState();

    void set_sinks(McslsSinkCallbacks sinks) { sinks_ = std::move(sinks); }

    // Accounts & Web / SNAP credentials
    enum class AuthOutcome { Ok, AutoCreated, WrongPassword, NotFound, Banned };
    struct AuthResult {
        AuthOutcome outcome = AuthOutcome::NotFound;
        AccountRecord* account = nullptr;
    };

    AuthResult authenticate(std::string_view raw_username,
                            std::string_view password,
                            bool allow_auto_create);
    AccountRecord* register_or_update_account(std::string_view username, std::string_view password);
    AccountRecord* find_account_by_id(std::uint32_t user_id);
    const AccountRecord* find_account_by_id(std::uint32_t user_id) const;
    AccountRecord* find_account_by_name(std::string_view username);
    bool set_account_banned(std::uint32_t user_id, bool banned);
    bool delete_account(std::uint32_t user_id);
    const std::map<std::uint32_t, AccountRecord>& accounts() const noexcept { return accounts_; }
    std::size_t account_count() const noexcept { return accounts_.size(); }

    std::string issue_jp_web_session(std::uint32_t user_id, GameTitle game);
    const WebSessionTicket* find_jp_web_session(std::string_view sess8) const;

    std::string allocate_or_select_jp_handle(std::uint32_t user_id,
                                             GameTitle game,
                                             std::string_view requested_id6,
                                             std::string_view nickname);

    // Hierarchy queries (Plazas, SNAP Channels, JP Areas)
    const std::vector<PlazaDefinition>& plazas(GameTitle game) const noexcept;
    const AreaChannel* find_channel_by_oid(std::uint32_t channel_oid) const;
    const AreaChannel* find_channel_by_plaza_area(GameTitle game,
                                                  std::uint16_t plaza_id,
                                                  std::uint16_t area_id) const;
    std::vector<const AreaChannel*> search_snap_channels(GameTitle game,
                                                         std::optional<std::uint32_t> target_oid,
                                                         std::string_view exact_name,
                                                         std::string_view min_name,
                                                         std::string_view max_name) const;

    // 605-byte (0x25D) JP File 2 PlazaTable binary generator matching plaza_table_f2.c.
    std::vector<std::uint8_t> build_jp_f2_plaza_table_bytes() const;

    // Clean-room US/PAL app01 NETBIO binary configuration generators:
    //  - File 1 (0x6201/0x6202): File 0 (48-slot scenario table + 5 US scenarios & descriptions) & File 1 (room rules)
    //  - File 2 (0x6203/0x6204): 6,012-byte Area + titled/quick-start room-rule configuration blob
    static std::vector<std::uint8_t> build_f1_netbio_file0();
    static std::vector<std::uint8_t> build_f1_netbio_file1();
    std::vector<std::uint8_t> build_f2_netbio_blob() const;

    // Rooms & Match lifecycle
    GameRoom* create_room(GameTitle game,
                          std::uint32_t channel_oid,
                          std::uint16_t preferred_slot_id,
                          std::string_view name,
                          std::string_view password,
                          std::uint32_t max_players,
                          std::uint32_t flags,
                          std::uint32_t stat_init,
                          const RoomMember& host_member);
    GameRoom* find_room_by_oid(std::uint32_t room_oid);
    const GameRoom* find_room_by_oid(std::uint32_t room_oid) const;
    GameRoom* find_room_by_slot(GameTitle game,
                                std::uint16_t plaza_id,
                                std::uint16_t area_id,
                                std::uint16_t slot_id);
    GameRoom* find_room_by_gamesess(GameTitle game, std::uint32_t gamesess_id);
    std::vector<const GameRoom*> list_rooms_in_channel(std::uint32_t channel_oid, bool include_empty_jp_slots) const;

    enum class JoinRoomStatus { Ok, NotFound, Full, WrongPassword, AlreadyInGame };
    JoinRoomStatus join_room(std::uint32_t room_oid,
                             std::string_view password,
                             const RoomMember& joiner,
                             std::uint8_t* out_assigned_slot = nullptr);

    // Removes a player from a room; returns true if the entire room was destroyed/reset.
    bool leave_room(std::uint32_t room_oid, std::uint32_t user_id, bool* out_was_host = nullptr);
    bool destroy_room(std::uint32_t room_oid);

    std::uint32_t start_match(std::uint32_t room_oid);
    static void apply_snap_stat_to_room(GameRoom& room, std::uint32_t stat_val);

    std::uint32_t count_players_in_plaza(GameTitle game, std::uint16_t plaza_id) const;
    void set_rankings_persistence(std::string json_path, ServerOptions::MatchResultCallback cb = {});
    bool load_rankings_json(std::string_view path);
    bool save_rankings_json(std::string_view path) const;
    void record_match_result(MatchClearRecord rec);
    void clear_match_results(std::optional<GameTitle> game = std::nullopt);
    const std::vector<MatchClearRecord>& recent_results(GameTitle game) const noexcept;
    std::vector<PointsRankEntry> points_leaderboard(GameTitle game, std::size_t max_rows = 50) const;
    std::vector<ClearTimeRankEntry> clear_time_leaderboard(
        GameTitle game,
        std::uint8_t scenario_id,
        std::optional<std::uint8_t> mode = std::nullopt,
        std::size_t max_rows = 50) const;
    std::string render_database_page(GameTitle game,
                                     std::string_view sub_page,
                                     std::string_view link_prefix,
                                     std::string_view back_href,
                                     std::string_view fallback_html = {}) const;
    std::string render_database_html(GameTitle game, std::string_view fallback_html) const;

    // Optional item-slot table seeding & Outbreak 1/2 item/character/room metadata helpers.
    bool seed_room_item_slot(std::uint32_t room_oid,
                             std::uint8_t slot_index,
                             std::uint16_t item_id,
                             std::int16_t count);
    std::size_t seed_scenario_online_items(std::uint32_t room_oid, std::uint16_t rng_seed);
    static std::string item_name(std::int32_t item_id);
    static std::string item_category(std::int32_t item_id);
    static std::string room_name(GameTitle game, std::uint16_t lobby_scenario_id, std::uint16_t room_id);
    static std::string character_name(std::int16_t character_id, std::uint8_t npc_model = 0);
    static std::int16_t character_default_max_hp(std::int16_t character_id,
                                                 GameTitle game = GameTitle::File1,
                                                 std::uint8_t f2_handicap = 0) noexcept;

    // Cross-region mcsls frame routing & JP<->SNAP header translation.
    void route_from_snap_mcsls(std::uint32_t room_oid,
                               std::uint32_t sender_user_id,
                               bool reliable,
                               std::span<const std::uint8_t> inner_mcsls_frame);
    void route_from_jp_mcsls(std::uint32_t room_oid,
                             std::uint32_t sender_user_id,
                             std::span<const std::uint8_t> jp_outer_frame);

    // Passive zero-mutation inspector for normalized inner mcsls frames ([u16_le (slot<<12)|len][AQPKTs...]).
    void inspect_mcsls_inner_frame(GameRoom& room,
                                   std::uint8_t fallback_slot,
                                   std::span<const std::uint8_t> inner_mcsls_frame);

    // Encodes an inner [u16_le (slot<<12)|len][AQ] record into 1+ JP TCP outer frames (handling >196B split & 0x28 pad).
    static std::vector<std::vector<std::uint8_t>> encode_inner_to_jp_frames(
        std::uint8_t fallback_slot,
        std::span<const std::uint8_t> inner_mcsls_frame);

private:
    void init_topology();
    static void decode_char_msg(GameRoom& room, std::uint8_t player_slot, std::span<const std::uint8_t> msg);
    static void refresh_member_derived_telemetry(GameRoom& room, RoomMember& member);
    static std::string normalize_key(std::string_view name);

    std::uint32_t next_user_id_ = 0x10001u;
    std::uint32_t next_channel_oid_ = 100u;
    std::uint32_t next_room_oid_ = 5000u;
    std::uint32_t next_gamesess_id_ = 2u;
    std::uint32_t next_web_seq_ = 10000001u;

    std::map<std::uint32_t, AccountRecord> accounts_;
    std::map<std::string, std::uint32_t> accounts_by_name_;
    std::map<std::string, WebSessionTicket> web_tickets_;

    std::vector<PlazaDefinition> f1_plazas_;
    std::vector<PlazaDefinition> f2_plazas_;
    std::map<std::uint32_t, AreaChannel> channels_;
    std::map<std::uint32_t, GameRoom> rooms_;
    std::vector<MatchClearRecord> f1_results_;
    std::vector<MatchClearRecord> f2_results_;
    std::map<std::string, PointsRankEntry> f1_points_board_;
    std::map<std::string, PointsRankEntry> f2_points_board_;
    // Keyed by (scenario_id << 8) | mode -> map<login_key, ClearTimeRankEntry>
    std::map<std::uint16_t, std::map<std::string, ClearTimeRankEntry>> f1_clear_boards_;
    std::map<std::uint16_t, std::map<std::string, ClearTimeRankEntry>> f2_clear_boards_;
    std::string rankings_json_path_;
    ServerOptions::MatchResultCallback match_result_cb_;

    McslsSinkCallbacks sinks_;
};

}  // namespace umbrellanet
