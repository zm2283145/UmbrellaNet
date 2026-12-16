// SPDX-License-Identifier: GPL-3.0-or-later
#include "umbrellanet/world_state.hpp"
#include "umbrellanet/crypto.hpp"
#include "umbrellanet/net_io.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <set>
#include <sstream>

namespace umbrellanet {

namespace {

std::string strip_auth_realm(std::string_view raw) {
    // Strip SNAP realms ("%s@cei-auth" US, "%s@cee-auth" PAL) and trailing '-' padding.
    const std::size_t at = raw.find('@');
    std::string base(at == std::string_view::npos ? raw : raw.substr(0, at));
    while (!base.empty() && (base.back() == '\0' || base.back() == ' ')) base.pop_back();
    return base;
}

std::string format_jp_id6(std::uint32_t n) {
    static constexpr char kChars[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    char buf[7];
    buf[6] = '\0';
    for (int i = 5; i >= 0; --i) {
        buf[i] = kChars[n % 36u];
        n /= 36u;
    }
    return std::string(buf, 6);
}

}  // namespace

WorldState::WorldState() { init_topology(); }

std::string WorldState::normalize_key(std::string_view name) {
    std::string out = strip_auth_realm(name);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

void WorldState::init_topology() {
    // --- File 1 (SLUS-20765 / SLPM-65428): 2 Towns ---
    // Town 1: Scenario Mode (JP "EAST TOWN", US "DOWN TOWN" -> obms01..obms05, JP up to 10 areas)
    // Town 2: Free Mode (JP "WEST TOWN", US "UP TOWN" -> obmf01..obmf20)
    f1_plazas_ = {
        PlazaDefinition{
            1,
            "Scenario Mode",
            "SCEN",
            "obms",
            "EAST TOWN",
            "<BODY><SIZE=3>EAST TOWN / DOWN TOWN<BR><SIZE=2>Scenario Mode Server<END>",
            {0, 0, 0, 0, 0, 0, 0, 0},
            0xFF,
            0x001F,
            0x001F,
            5,
            30,
        },
        PlazaDefinition{
            2,
            "Free Mode",
            "FREE",
            "obmf",
            "WEST TOWN",
            "<BODY><SIZE=3>WEST TOWN / UP TOWN<BR><SIZE=2>Free Mode Server<END>",
            {0, 0, 0, 0, 0, 0, 0, 0},
            0xFF,
            0x001F,
            0x001F,
            20,
            30,
        },
    };

    // US File 1 top mode-gate SNAP channel "obmft"
    {
        AreaChannel gate;
        gate.channel_oid = next_channel_oid_++;
        gate.game = GameTitle::File1;
        gate.plaza_id = 0;
        gate.area_id = 0;
        gate.snap_name = "obmft";
        gate.jp_name = "MODE GATE";
        gate.max_users = 200;
        channels_.emplace(gate.channel_oid, gate);
    }

    for (const auto& plaza : f1_plazas_) {
        for (std::uint16_t a = 1; a <= plaza.area_count; ++a) {
            char snap_buf[16];
            std::snprintf(snap_buf, sizeof(snap_buf), "%s%02u", plaza.snap_channel_prefix.c_str(), a);
            AreaChannel ch;
            ch.channel_oid = next_channel_oid_++;
            ch.game = GameTitle::File1;
            ch.plaza_id = plaza.plaza_id;
            ch.area_id = a;
            ch.snap_name = snap_buf;
            ch.jp_name = "AREA " + std::to_string(a);
            ch.max_users = 100;
            channels_.emplace(ch.channel_oid, ch);
        }
    }

    // --- File 2 (SLUS-20984 / SLES-53319 / SLPM-65692): 10 Plazas ---
    struct F2Seed {
        const char* cat;
        const char* cat_id;
        const char* prefix;
        const char* name;
        const char* desc;
        std::uint32_t scen_mask;
        std::uint32_t scen_force;
    };
    static constexpr F2Seed kF2Seeds[10] = {
        {"Standard Mode", "STD", "ob2p01", "FREE AREA 1", "<BODY>Free Mode Plaza 1 (All Scenarios)<END>", 0x07FFu, 0x001Fu},
        {"Standard Mode", "STD", "ob2p02", "FREE AREA 2", "<BODY>Free Mode Plaza 2 (All Scenarios)<END>", 0x07FFu, 0x001Fu},
        {"Standard Mode", "STD", "ob2p03", "BEGINNER AREA", "<BODY>Easy / Normal Cooperative Plaza<END>", 0x001Fu, 0x001Fu},
        {"Standard Mode", "STD", "ob2p04", "VETERAN AREA", "<BODY>Hard / Very Hard Plaza<END>", 0x07FFu, 0x001Fu},
        {"Challenge Mode", "CHL", "ob2p05", "NIGHTMARE", "<BODY>Nightmare Mode Plaza<END>", 0x001Fu, 0x001Fu},
        {"Challenge Mode", "CHL", "ob2p06", "DESPERATE", "<BODY>Very Hard No-Friendly-Fire Plaza<END>", 0x001Fu, 0x001Fu},
        {"Extra Mode", "EXT", "ob2p07", "ELIMINATION", "<BODY>Elimination 1 - 3 Plaza<END>", 0x00E0u, 0x00E0u},
        {"Extra Mode", "EXT", "ob2p08", "SHOWDOWN", "<BODY>Showdown 1 - 3 Boss Rush Plaza<END>", 0x0700u, 0x0700u},
        {"Extra Mode", "EXT", "ob2p09", "INFINITY", "<BODY>Infinity Ammo Bonus Plaza<END>", 0x07FFu, 0x07FFu},
        {"Cross-Region", "XRG", "ob2p10", "UMBRELLA LAB", "<BODY>Cross-Region JP & US/PAL Plaza<END>", 0x07FFu, 0x07FFu},
    };

    for (std::uint16_t p = 0; p < 10; ++p) {
        const auto& s = kF2Seeds[p];
        PlazaDefinition pd;
        pd.plaza_id = static_cast<std::uint16_t>(p + 1);
        pd.category_name = s.cat;
        pd.category_short_id = s.cat_id;
        pd.snap_channel_prefix = s.prefix;
        pd.display_name = s.name;
        pd.description = s.desc;
        pd.character_mask = 0xFFu;
        pd.scenario_mask = s.scen_mask;
        pd.scenario_mask2 = s.scen_force;
        pd.area_count = 10;
        pd.rooms_per_area = 30;
        f2_plazas_.push_back(pd);

        for (std::uint16_t a = 1; a <= pd.area_count; ++a) {
            char snap_buf[16];
            std::snprintf(snap_buf, sizeof(snap_buf), "%s%02u", pd.snap_channel_prefix.c_str(), a);
            AreaChannel ch;
            ch.channel_oid = next_channel_oid_++;
            ch.game = GameTitle::File2;
            ch.plaza_id = pd.plaza_id;
            ch.area_id = a;
            ch.snap_name = snap_buf;
            ch.jp_name = (a == 1) ? "FREE" : ("R" + std::to_string(a - 1));
            ch.max_users = 100;
            channels_.emplace(ch.channel_oid, ch);
        }
    }
}

WorldState::AuthResult WorldState::authenticate(std::string_view raw_username,
                                                std::string_view password,
                                                bool allow_auto_create) {
    const std::string clean = strip_auth_realm(raw_username);
    const std::string key = normalize_key(clean);
    if (key.empty()) return {AuthOutcome::NotFound, nullptr};

    if (auto it = accounts_by_name_.find(key); it != accounts_by_name_.end()) {
        AccountRecord& acc = accounts_[it->second];
        if (acc.password != password) {
            return {AuthOutcome::WrongPassword, nullptr};
        }
        return {AuthOutcome::Ok, &acc};
    }

    if (!allow_auto_create) {
        return {AuthOutcome::NotFound, nullptr};
    }
    AccountRecord* created = register_or_update_account(clean, password);
    return {AuthOutcome::AutoCreated, created};
}

AccountRecord* WorldState::register_or_update_account(std::string_view username, std::string_view password) {
    const std::string clean = strip_auth_realm(username);
    const std::string key = normalize_key(clean);
    if (key.empty()) return nullptr;

    if (auto it = accounts_by_name_.find(key); it != accounts_by_name_.end()) {
        AccountRecord& acc = accounts_[it->second];
        acc.password = std::string(password);
        return &acc;
    }

    const std::uint32_t uid = next_user_id_++;
    AccountRecord rec;
    rec.user_id = uid;
    rec.username = clean.substr(0, 15);
    rec.password = std::string(password);
    auto [ins, _] = accounts_.emplace(uid, std::move(rec));
    accounts_by_name_[key] = uid;
    return &ins->second;
}

AccountRecord* WorldState::find_account_by_id(std::uint32_t user_id) {
    auto it = accounts_.find(user_id);
    return it == accounts_.end() ? nullptr : &it->second;
}

const AccountRecord* WorldState::find_account_by_id(std::uint32_t user_id) const {
    auto it = accounts_.find(user_id);
    return it == accounts_.end() ? nullptr : &it->second;
}

AccountRecord* WorldState::find_account_by_name(std::string_view username) {
    const std::string key = normalize_key(username);
    auto it = accounts_by_name_.find(key);
    return it == accounts_by_name_.end() ? nullptr : find_account_by_id(it->second);
}

std::string WorldState::issue_jp_web_session(std::uint32_t user_id, GameTitle game) {
    const AccountRecord* acc = find_account_by_id(user_id);
    if (!acc) return {};
    if (next_web_seq_ > 99999990u) next_web_seq_ = 10000001u;
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%08u", next_web_seq_++);
    WebSessionTicket t;
    t.sess8 = buf;
    t.user_id = user_id;
    t.username = acc->username;
    t.game = game;
    t.created_ms = steady_millis();
    web_tickets_[t.sess8] = t;
    return t.sess8;
}

const WebSessionTicket* WorldState::find_jp_web_session(std::string_view sess8) const {
    auto it = web_tickets_.find(std::string(sess8));
    return it == web_tickets_.end() ? nullptr : &it->second;
}

std::string WorldState::allocate_or_select_jp_handle(std::uint32_t user_id,
                                                     GameTitle game,
                                                     std::string_view requested_id6,
                                                     std::string_view nickname) {
    AccountRecord* acc = find_account_by_id(user_id);
    if (!acc) return "000001";
    auto& slots = (game == GameTitle::File1) ? acc->jp_slots_f1 : acc->jp_slots_f2;
    const std::string nick = nickname.empty() ? acc->username : std::string(nickname.substr(0, 16));

    if (requested_id6.size() == 6 && requested_id6 != "******") {
        for (auto& s : slots) {
            if (s.handle_id == requested_id6) {
                if (!nick.empty()) s.nickname = nick;
                return s.handle_id;
            }
        }
    }
    if (slots.size() >= 3) {
        slots.back().nickname = nick;
        return slots.back().handle_id;
    }
    const std::uint32_t seed = user_id * 4u + static_cast<std::uint32_t>(slots.size() + 1u) +
                               (game == GameTitle::File2 ? 100000u : 0u);
    const std::string id6 = format_jp_id6(seed);
    slots.push_back({id6, nick});
    return id6;
}

const std::vector<PlazaDefinition>& WorldState::plazas(GameTitle game) const noexcept {
    return game == GameTitle::File1 ? f1_plazas_ : f2_plazas_;
}

const AreaChannel* WorldState::find_channel_by_oid(std::uint32_t channel_oid) const {
    auto it = channels_.find(channel_oid);
    return it == channels_.end() ? nullptr : &it->second;
}

const AreaChannel* WorldState::find_channel_by_plaza_area(GameTitle game,
                                                          std::uint16_t plaza_id,
                                                          std::uint16_t area_id) const {
    for (const auto& [oid, ch] : channels_) {
        if (ch.game == game && ch.plaza_id == plaza_id && ch.area_id == area_id) return &ch;
    }
    return nullptr;
}

std::vector<const AreaChannel*> WorldState::search_snap_channels(GameTitle game,
                                                                 std::optional<std::uint32_t> target_oid,
                                                                 std::string_view exact_name,
                                                                 std::string_view min_name,
                                                                 std::string_view max_name) const {
    std::vector<const AreaChannel*> out;
    for (const auto& [oid, ch] : channels_) {
        if (ch.game != game) continue;
        if (target_oid && ch.channel_oid != *target_oid) continue;
        if (!exact_name.empty() && ch.snap_name != exact_name) continue;
        if (!min_name.empty() && ch.snap_name < min_name) continue;
        if (!max_name.empty() && ch.snap_name > max_name) continue;
        out.push_back(&ch);
    }
    return out;
}

std::vector<std::uint8_t> WorldState::build_jp_f2_plaza_table_bytes() const {
    // 10 entries * 0x3C (60) bytes + 5-byte trailer = 605 (0x025D) bytes (plaza_table_f2.c).
    std::vector<std::uint8_t> buf(605u, 0u);
    for (std::size_t i = 0; i < 10 && i < f2_plazas_.size(); ++i) {
        const auto& p = f2_plazas_[i];
        std::uint8_t* entry = buf.data() + i * 0x3Cu;
        entry[0x00] = 0u;                 // kind
        entry[0x01] = 0u;                 // entryBar
        entry[0x02] = 0u;                 // byte2
        entry[0x03] = p.character_mask;   // characterMask (0xFF = all 8 main chars)
        std::memset(entry + 0x04, 0xFF, 16u);  // npcMask (all 128 NPC bits enabled)
        // Little-endian s32 scenarioMask & scenarioMask2 at +0x14 and +0x18:
        const std::uint32_t m1 = p.scenario_mask;
        const std::uint32_t m2 = p.scenario_mask2;
        entry[0x14] = static_cast<std::uint8_t>(m1 & 0xFFu);
        entry[0x15] = static_cast<std::uint8_t>((m1 >> 8) & 0xFFu);
        entry[0x16] = static_cast<std::uint8_t>((m1 >> 16) & 0xFFu);
        entry[0x17] = static_cast<std::uint8_t>((m1 >> 24) & 0xFFu);
        entry[0x18] = static_cast<std::uint8_t>(m2 & 0xFFu);
        entry[0x19] = static_cast<std::uint8_t>((m2 >> 8) & 0xFFu);
        entry[0x1A] = static_cast<std::uint8_t>((m2 >> 16) & 0xFFu);
        entry[0x1B] = static_cast<std::uint8_t>((m2 >> 24) & 0xFFu);
        const std::size_t nlen = std::min<std::size_t>(p.display_name.size(), 31u);
        std::memcpy(entry + 0x1C, p.display_name.data(), nlen);
    }
    // 5-byte trailer at 0x258..0x25C
    buf[0x258] = 0x00u;
    buf[0x259] = 0x06u;
    buf[0x25A] = 0x1Fu;
    buf[0x25B] = 0x01u;
    buf[0x25C] = 0x00u;
    return buf;
}

GameRoom* WorldState::create_room(GameTitle game,
                                  std::uint32_t channel_oid,
                                  std::uint16_t preferred_slot_id,
                                  std::string_view name,
                                  std::string_view password,
                                  std::uint32_t max_players,
                                  std::uint32_t flags,
                                  std::uint32_t stat_init,
                                  const RoomMember& host_member) {
    const AreaChannel* ch = find_channel_by_oid(channel_oid);
    if (!ch || ch->plaza_id == 0) return nullptr;

    // Pick first free slot_id (1..30) in this Area if preferred_slot_id is 0 or occupied.
    std::uint16_t chosen_slot = 0;
    if (preferred_slot_id >= 1 && preferred_slot_id <= 30 &&
        find_room_by_slot(game, ch->plaza_id, ch->area_id, preferred_slot_id) == nullptr) {
        chosen_slot = preferred_slot_id;
    } else {
        for (std::uint16_t s = 1; s <= 30; ++s) {
            if (find_room_by_slot(game, ch->plaza_id, ch->area_id, s) == nullptr) {
                chosen_slot = s;
                break;
            }
        }
    }
    if (chosen_slot == 0) return nullptr;

    GameRoom room;
    room.room_oid = next_room_oid_++;
    room.game = game;
    room.channel_oid = channel_oid;
    room.plaza_id = ch->plaza_id;
    room.area_id = ch->area_id;
    room.slot_id = chosen_slot;
    room.name = name.empty() ? ("ROOM " + std::to_string(chosen_slot)) : std::string(name.substr(0, 35));
    room.password = std::string(password.substr(0, 16));
    room.max_players = std::clamp<std::uint32_t>(max_players, 1u, 4u);
    room.flags = flags;
    room.room_stat = stat_init;
    room.jp_status = (host_member.transport == TransportKind::JpTcp) ? 2u : 3u;
    room.created_ms = steady_millis();
    // Default Scenario Mode (Town 1, obms01..obms05) scenario_id to ch->area_id (1..5) if stat_init omits it.
    if (game == GameTitle::File1 && ch->plaza_id == 1u && ch->area_id >= 1u && ch->area_id <= 5u) {
        room.scenario_id = ch->area_id;
        room.jp_prop = (0x0011u << 16) | room.scenario_id;
    }
    if (stat_init != 0) {
        apply_snap_stat_to_room(room, stat_init);
    }

    RoomMember host = host_member;
    host.slot_index = 0;
    room.members.push_back(std::move(host));

    auto [it, _] = rooms_.emplace(room.room_oid, std::move(room));
    return &it->second;
}

GameRoom* WorldState::find_room_by_oid(std::uint32_t room_oid) {
    auto it = rooms_.find(room_oid);
    return it == rooms_.end() ? nullptr : &it->second;
}

const GameRoom* WorldState::find_room_by_oid(std::uint32_t room_oid) const {
    auto it = rooms_.find(room_oid);
    return it == rooms_.end() ? nullptr : &it->second;
}

GameRoom* WorldState::find_room_by_slot(GameTitle game,
                                        std::uint16_t plaza_id,
                                        std::uint16_t area_id,
                                        std::uint16_t slot_id) {
    for (auto& [oid, r] : rooms_) {
        if (r.game == game && r.plaza_id == plaza_id && r.area_id == area_id && r.slot_id == slot_id) {
            return &r;
        }
    }
    return nullptr;
}

GameRoom* WorldState::find_room_by_gamesess(GameTitle game, std::uint32_t gamesess_id) {
    if (gamesess_id == 0) return nullptr;
    for (auto& [oid, r] : rooms_) {
        if (r.game == game && r.gamesess_id == gamesess_id) return &r;
    }
    return nullptr;
}

std::vector<const GameRoom*> WorldState::list_rooms_in_channel(std::uint32_t channel_oid,
                                                               bool /*include_empty_jp_slots*/) const {
    std::vector<const GameRoom*> out;
    for (const auto& [oid, r] : rooms_) {
        if (r.channel_oid == channel_oid) out.push_back(&r);
    }
    return out;
}

WorldState::JoinRoomStatus WorldState::join_room(std::uint32_t room_oid,
                                                 std::string_view password,
                                                 const RoomMember& joiner,
                                                 std::uint8_t* out_assigned_slot) {
    GameRoom* room = find_room_by_oid(room_oid);
    if (!room) return JoinRoomStatus::NotFound;
    if ((room->room_stat & 0x40000000u) != 0 || room->jp_status == 4u) return JoinRoomStatus::AlreadyInGame;
    if (!room->password.empty() && room->password != password) return JoinRoomStatus::WrongPassword;

    for (auto& existing : room->members) {
        if (existing.user_id == joiner.user_id) {
            if (out_assigned_slot) *out_assigned_slot = existing.slot_index;
            return JoinRoomStatus::Ok;
        }
    }
    if (room->members.size() >= room->max_players || room->members.size() >= 4) return JoinRoomStatus::Full;

    bool used[4] = {false, false, false, false};
    for (const auto& m : room->members) {
        if (m.slot_index < 4) used[m.slot_index] = true;
    }
    std::uint8_t slot = 0;
    while (slot < 4 && used[slot]) ++slot;
    if (slot >= 4) return JoinRoomStatus::Full;

    RoomMember m = joiner;
    m.slot_index = slot;
    room->members.push_back(std::move(m));
    if (room->members.size() >= room->max_players) {
        // Keep waiting status until start_match
    }
    if (out_assigned_slot) *out_assigned_slot = slot;
    return JoinRoomStatus::Ok;
}

bool WorldState::leave_room(std::uint32_t room_oid, std::uint32_t user_id, bool* out_was_host) {
    auto it = rooms_.find(room_oid);
    if (it == rooms_.end()) return false;
    GameRoom& room = it->second;

    bool was_host = false;
    for (auto mit = room.members.begin(); mit != room.members.end(); ++mit) {
        if (mit->user_id == user_id) {
            was_host = (mit->slot_index == 0);
            room.members.erase(mit);
            break;
        }
    }
    if (out_was_host) *out_was_host = was_host;

    // Pre-game host departure on JP cancels the slot; if room is now empty, remove it.
    if (room.members.empty() || (was_host && (room.room_stat & 0x40000000u) == 0 && room.jp_status != 4u &&
                                 !room.members.empty() && room.members.front().transport == TransportKind::JpTcp)) {
        rooms_.erase(it);
        return true;
    }
    return false;
}

bool WorldState::destroy_room(std::uint32_t room_oid) { return rooms_.erase(room_oid) > 0; }

std::uint32_t WorldState::start_match(std::uint32_t room_oid) {
    GameRoom* room = find_room_by_oid(room_oid);
    if (!room) return 0;
    if (room->gamesess_id == 0) {
        room->gamesess_id = next_gamesess_id_++;
    }
    room->room_stat |= 0x40000000u;
    room->jp_status = 4u;
    return room->gamesess_id;
}

void WorldState::apply_snap_stat_to_room(GameRoom& room, std::uint32_t stat_val) {
    room.room_stat = stat_val;
    if ((stat_val & 0x40000000u) != 0u) {
        room.jp_status = 4u;
    }
    const std::uint32_t packed = (stat_val & ~0x40000000u) >> 1;
    if (packed != 0u) {
        const std::uint16_t scen = static_cast<std::uint16_t>(packed & 0xFFu);
        if (scen != 0u) room.scenario_id = scen;
        room.difficulty = static_cast<std::uint8_t>((packed >> 10) & 0x3u);
        room.friendly_fire = static_cast<std::uint8_t>((packed >> 12) & 0x3u);
        room.jp_prop = (0x0011u << 16) | room.scenario_id;
    }
}

std::uint32_t WorldState::count_players_in_plaza(GameTitle game, std::uint16_t plaza_id) const {
    std::set<std::uint32_t> uids;
    for (const auto& [oid, rm] : rooms_) {
        if (rm.game == game && (plaza_id == 0u || rm.plaza_id == plaza_id)) {
            for (const auto& m : rm.members) uids.insert(m.user_id);
        }
    }
    return static_cast<std::uint32_t>(uids.size());
}

void WorldState::record_match_result(MatchClearRecord rec) {
    rec.recorded_ms = steady_millis();
    auto& vec = (rec.game == GameTitle::File1) ? f1_results_ : f2_results_;
    vec.push_back(std::move(rec));
    if (vec.size() > 50u) {
        vec.erase(vec.begin());
    }
}

const std::vector<MatchClearRecord>& WorldState::recent_results(GameTitle game) const noexcept {
    return game == GameTitle::File1 ? f1_results_ : f2_results_;
}

std::string WorldState::render_database_html(GameTitle game, std::string_view fallback_html) const {
    // If caller supplied custom non-HTML tag markup or explicit custom HTML without our default marker, preserve it
    // unless it contains our default header or is empty.
    if (!fallback_html.empty() && fallback_html.find("UMBRELLANET") == std::string_view::npos) {
        return std::string(fallback_html);
    }

    std::size_t open_rooms = 0;
    std::size_t active_matches = 0;
    std::size_t room_players = 0;
    for (const auto& [oid, rm] : rooms_) {
        if (rm.game != game) continue;
        room_players += rm.members.size();
        if (rm.jp_status == 4u || (rm.room_stat & 0x40000000u) != 0u) ++active_matches;
        else ++open_rooms;
    }

    std::ostringstream oss;
    oss << "<HTML><HEAD><TITLE>UmbrellaNet Database</TITLE></HEAD>"
        << "<!--<GAME-STYLE>\"BACK=ON:mmbb://BACK_TO_MENU\"</GAME-STYLE>-->"
        << "<BODY BGCOLOR=\"#000000\" TEXT=\"#FFFFFF\" LINK=\"#66CCFF\"><CENTER>"
        << "<H3>" << (game == GameTitle::File1 ? "OUTBREAK SURVIVOR DATABASE" : "OUTBREAK FILE #2 DATABASE") << "</H3>"
        << "<TABLE BORDER=\"1\" CELLPADDING=\"4\">"
        << "<TR><TD>Registered Accounts</TD><TD>" << accounts_.size() << "</TD></TR>"
        << "<TR><TD>Waiting Rooms</TD><TD>" << open_rooms << "</TD></TR>"
        << "<TR><TD>Active Matches</TD><TD>" << active_matches << "</TD></TR>"
        << "<TR><TD>Players in Rooms</TD><TD>" << room_players << "</TD></TR>"
        << "</TABLE>";

    const auto& results = recent_results(game);
    if (!results.empty()) {
        oss << "<H4>RECENT SCENARIO CLEARS &amp; RANKING</H4>"
            << "<TABLE BORDER=\"1\" CELLPADDING=\"3\">"
            << "<TR><TD>Scenario</TD><TD>Clear Time</TD><TD>Points</TD></TR>";
        const std::size_t count = std::min<std::size_t>(results.size(), 8u);
        for (std::size_t i = 0; i < count; ++i) {
            const auto& r = results[results.size() - 1u - i];
            const std::uint32_t total_sec = r.clear_time_frames / 60u;
            oss << "<TR><TD>#" << static_cast<unsigned>(r.scenario_id) << "</TD><TD>"
                << (total_sec / 60u) << "m " << (total_sec % 60u) << "s</TD><TD>"
                << r.result_points << " P</TD></TR>";
        }
        oss << "</TABLE>";
    }
    oss << "<P><A HREF=\"mmbb://BACK_TO_MENU\">Return to Lobby</A></P>"
        << "</CENTER></BODY></HTML>";
    return oss.str();
}

std::vector<std::vector<std::uint8_t>> WorldState::encode_inner_to_jp_frames(
    std::uint8_t fallback_slot,
    std::span<const std::uint8_t> inner_mcsls_frame) {
    std::vector<std::vector<std::uint8_t>> frames;
    if (inner_mcsls_frame.size() < 2) return frames;

    const std::uint16_t hdr_le = read_u16_le(inner_mcsls_frame.data());
    const std::uint8_t raw_slot = static_cast<std::uint8_t>((hdr_le >> 12) & 0x0Fu);
    const std::uint8_t sender_slot = (raw_slot < 4u) ? raw_slot : (fallback_slot & 0x0Fu);
    const std::size_t app_len = hdr_le & 0x0FFFu;

    // 2-byte idle keepalive (app_len == 0) -> JP [0x02, 0xF0 | slot]
    if (app_len == 0 && inner_mcsls_frame.size() == 2) {
        frames.push_back({0x02u, static_cast<std::uint8_t>(0xF0u | sender_slot)});
        return frames;
    }

    auto make_jp_app_frame = [&](std::uint8_t base_tag, std::span<const std::uint8_t> body) {
        std::uint8_t tag = base_tag;
        std::size_t wire_len = 2u + body.size();
        bool pad_byte = false;
        // 0x28 (40-byte) GAMESERVER header collision rule from mcsls_send_command_app_data:
        if (wire_len == 0x28u) {
            wire_len = 0x29u;
            tag = static_cast<std::uint8_t>(tag + 0x30u);  // 0x40->0x70, 0x50->0x80
            pad_byte = true;
        }
        std::vector<std::uint8_t> f;
        f.reserve(wire_len);
        f.push_back(static_cast<std::uint8_t>(wire_len));
        f.push_back(static_cast<std::uint8_t>(tag | (sender_slot & 0x0Fu)));
        f.insert(f.end(), body.begin(), body.end());
        if (pad_byte) f.push_back(0x00u);
        return f;
    };

    // Single unfragmented frame if total inner record <= 198 bytes (2 + app_len <= 198 -> app_len <= 196)
    if (inner_mcsls_frame.size() <= 198u) {
        frames.push_back(make_jp_app_frame(0x40u, inner_mcsls_frame));
        return frames;
    }

    // Fragmented record matching mcsls_app_que_send / mcsls_app_que_recv_rot:
    // Fragment 0: 0x50 | slot, 198 bytes = original [u16_le head] + first 196 app bytes
    frames.push_back(make_jp_app_frame(0x50u, inner_mcsls_frame.subspan(0, 198u)));
    std::size_t pos = 198u;
    while (pos < inner_mcsls_frame.size()) {
        const std::size_t rem = inner_mcsls_frame.size() - pos;
        const std::uint16_t cont_head = static_cast<std::uint16_t>(0xF000u | (rem & 0x0FFFu));
        if (rem <= 196u) {
            std::vector<std::uint8_t> tail(2u + rem);
            write_u16_le(tail.data(), cont_head);
            std::memcpy(tail.data() + 2, inner_mcsls_frame.data() + pos, rem);
            frames.push_back(make_jp_app_frame(0x40u, tail));
            break;
        } else {
            std::vector<std::uint8_t> mid(198u);
            write_u16_le(mid.data(), cont_head);
            std::memcpy(mid.data() + 2, inner_mcsls_frame.data() + pos, 196u);
            frames.push_back(make_jp_app_frame(0x50u, mid));
            pos += 196u;
        }
    }
    return frames;
}

void WorldState::route_from_snap_mcsls(std::uint32_t room_oid,
                                       std::uint32_t sender_user_id,
                                       bool reliable,
                                       std::span<const std::uint8_t> inner_mcsls_frame) {
    GameRoom* room = find_room_by_oid(room_oid);
    if (!room || inner_mcsls_frame.size() < 2) return;

    std::uint8_t sender_slot = 0;
    for (const auto& m : room->members) {
        if (m.user_id == sender_user_id) {
            sender_slot = m.slot_index;
            break;
        }
    }

    std::vector<std::vector<std::uint8_t>> jp_frames;
    bool built_jp = false;

    for (const auto& peer : room->members) {
        if (peer.user_id == sender_user_id) continue;  // NEVER echo back to sender!
        if (peer.transport == TransportKind::SnapUdp && sinks_.send_snap_udp && peer.transport_conn_id != 0) {
            sinks_.send_snap_udp(peer.transport_conn_id, sender_user_id, reliable, inner_mcsls_frame);
        } else if (peer.transport == TransportKind::JpTcp && sinks_.send_jp_tcp && peer.relay_conn_id != 0) {
            if (!built_jp) {
                jp_frames = encode_inner_to_jp_frames(sender_slot, inner_mcsls_frame);
                built_jp = true;
            }
            for (const auto& jf : jp_frames) {
                sinks_.send_jp_tcp(room->game, peer.relay_conn_id, jf);
            }
        }
    }
}

void WorldState::route_from_jp_mcsls(std::uint32_t room_oid,
                                     std::uint32_t sender_user_id,
                                     std::span<const std::uint8_t> jp_outer_frame) {
    GameRoom* room = find_room_by_oid(room_oid);
    if (!room || jp_outer_frame.size() < 2) return;

    RoomMember* sender_member = nullptr;
    for (auto& m : room->members) {
        if (m.user_id == sender_user_id) {
            sender_member = &m;
            break;
        }
    }
    if (!sender_member) return;

    const std::uint8_t wire_len = jp_outer_frame[0];
    const std::uint8_t tag_slot = jp_outer_frame[1];
    const std::uint8_t tag = static_cast<std::uint8_t>(tag_slot & 0xF0u);
    const std::uint8_t sender_slot = static_cast<std::uint8_t>(tag_slot & 0x0Fu);

    // 1. Forward byte-for-byte unchanged to all other JP TCP peers in the room (strict non-echo!).
    for (const auto& peer : room->members) {
        if (peer.user_id == sender_user_id) continue;
        if (peer.transport == TransportKind::JpTcp && sinks_.send_jp_tcp && peer.relay_conn_id != 0) {
            sinks_.send_jp_tcp(room->game, peer.relay_conn_id, jp_outer_frame);
        }
    }

    // Check whether any SNAP UDP peers exist in this room; if none, zero translation overhead!
    bool any_snap = false;
    for (const auto& peer : room->members) {
        if (peer.user_id != sender_user_id && peer.transport == TransportKind::SnapUdp) {
            any_snap = true;
            break;
        }
    }
    if (!any_snap) return;

    // 2. Synthesize JP session barrier / ping replies on behalf of SNAP peers so JP mcsls enters MCSLS_ST_GAME cleanly.
    if (tag == 0x90u && jp_outer_frame.size() >= 3 && sinks_.send_jp_tcp && sender_member->relay_conn_id != 0) {
        const std::uint8_t flag = jp_outer_frame[2];
        const std::uint8_t reply_flag = (flag == 0u) ? 1u : flag;
        for (const auto& peer : room->members) {
            if (peer.user_id != sender_user_id && peer.transport == TransportKind::SnapUdp) {
                const std::uint8_t syn[3] = {0x03u, static_cast<std::uint8_t>(0x90u | (peer.slot_index & 0x0Fu)), reply_flag};
                sinks_.send_jp_tcp(room->game, sender_member->relay_conn_id, syn);
            }
        }
        return;
    }
    if (tag == 0x20u && jp_outer_frame.size() >= 7 && sinks_.send_jp_tcp && sender_member->relay_conn_id != 0) {
        for (const auto& peer : room->members) {
            if (peer.user_id != sender_user_id && peer.transport == TransportKind::SnapUdp) {
                const std::uint8_t pong[8] = {
                    0x08u,
                    static_cast<std::uint8_t>(0x30u | (peer.slot_index & 0x0Fu)),
                    sender_slot,
                    jp_outer_frame[2],
                    jp_outer_frame[3],
                    jp_outer_frame[4],
                    jp_outer_frame[5],
                    jp_outer_frame[6],
                };
                sinks_.send_jp_tcp(room->game, sender_member->relay_conn_id, pong);
            }
        }
        return;
    }

    // 3. Bridge JP keepalive (0xF0) & app-data (0x40/0x50/0x70/0x80) to SNAP UDP peers.
    if (tag == 0xF0u && sinks_.send_snap_udp) {
        std::uint8_t ka[2];
        write_u16_le(ka, static_cast<std::uint16_t>((sender_slot & 0x0Fu) << 12));
        for (const auto& peer : room->members) {
            if (peer.user_id != sender_user_id && peer.transport == TransportKind::SnapUdp && peer.transport_conn_id != 0) {
                sinks_.send_snap_udp(peer.transport_conn_id, sender_user_id, false, ka);
            }
        }
        return;
    }

    if (tag == 0x40u || tag == 0x50u || tag == 0x70u || tag == 0x80u) {
        const bool is_padded = (tag == 0x70u || tag == 0x80u) && wire_len == 0x29u;
        const bool is_frag = (tag == 0x50u || tag == 0x80u);
        std::size_t body_len = jp_outer_frame.size() - 2u;
        if (is_padded && body_len > 0) --body_len;
        const auto body = jp_outer_frame.subspan(2, body_len);

        if (is_frag) {
            if (sender_member->jp_frag_count == 0) {
                sender_member->jp_frag_accum.assign(body.begin(), body.end());
            } else if (body.size() > 2) {
                // Strip 2-byte continuation header (0xF000 | rem) per mcsls_app_que_recv_rot
                sender_member->jp_frag_accum.insert(
                    sender_member->jp_frag_accum.end(), body.begin() + 2, body.end());
            }
            ++sender_member->jp_frag_count;
            return;
        }

        std::vector<std::uint8_t> complete;
        if (sender_member->jp_frag_count > 0) {
            complete = std::move(sender_member->jp_frag_accum);
            if (body.size() > 2) {
                complete.insert(complete.end(), body.begin() + 2, body.end());
            }
            sender_member->jp_frag_accum.clear();
            sender_member->jp_frag_count = 0;
        } else {
            complete.assign(body.begin(), body.end());
        }

        if (complete.size() >= 2 && sinks_.send_snap_udp) {
            for (const auto& peer : room->members) {
                if (peer.user_id != sender_user_id && peer.transport == TransportKind::SnapUdp &&
                    peer.transport_conn_id != 0) {
                    sinks_.send_snap_udp(peer.transport_conn_id, sender_user_id, true, complete);
                }
            }
        }
    }
}

}  // namespace umbrellanet
