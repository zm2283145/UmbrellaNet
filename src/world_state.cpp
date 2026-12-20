// SPDX-License-Identifier: GPL-3.0-or-later
#include "umbrellanet/world_state.hpp"
#include "umbrellanet/crypto.hpp"
#include "umbrellanet/net_io.hpp"
#include "umbrellanet/scenario_data.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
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

std::int16_t read_i16_le(const std::uint8_t* p) noexcept {
    return static_cast<std::int16_t>(read_u16_le(p));
}

std::uint32_t read_u32_le(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

float read_f32_le(const std::uint8_t* p) noexcept {
    const std::uint32_t bits = read_u32_le(p);
    float out = 0.0f;
    std::memcpy(&out, &bits, sizeof(out));
    return out;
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
        if (acc.banned) {
            return {AuthOutcome::Banned, nullptr};
        }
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

bool WorldState::set_account_banned(std::uint32_t user_id, bool banned) {
    AccountRecord* acc = find_account_by_id(user_id);
    if (!acc) return false;
    acc->banned = banned;
    return true;
}

bool WorldState::delete_account(std::uint32_t user_id) {
    auto it = accounts_.find(user_id);
    if (it == accounts_.end()) return false;
    accounts_by_name_.erase(normalize_key(it->second.username));
    accounts_.erase(it);
    return true;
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

std::vector<std::uint8_t> WorldState::build_f1_netbio_file0() {
    // Verified against SLUS_207.65 netwk 0x0057FB10..0x0057FD0C & 0x00578B84..0x00578BC8:
    //   +0x0000..+0x0D7F: 48 scenario records * 72 (0x48) bytes = 3,456 bytes
    //     +0x00: u8 enabled (1)
    //     +0x01: u8 sprite_idx (0..4 -> 95 + sprite_idx at 0x005D05E8)
    //     +0x02: u8 stage_id (1..5 -> scenario ID)
    //     +0x03..+0x43: char title[65]
    //     +0x44..+0x47: int32_le desc_offset (< 0 disables slot; >= 0 offset into +0x0E08 pool)
    //   +0x0D83: u8 mode_flag (1)
    //   +0x0DA8..+0x0E07: 3 * 32-byte area prefix labels ("AREA")
    //   +0x0E08..: NUL-terminated <BODY>...<END> scenario descriptions
    struct F1ScenDef {
        std::uint8_t slot;
        std::uint8_t sprite;
        std::uint8_t stage;
        const char* title;
        const char* desc;
    };
    static constexpr F1ScenDef kScens[5] = {
        {1u, 0u, 1u, "Outbreak", "<BODY>Escape from J's Bar through the zombie-overrun streets of Raccoon City.<END>"},
        {2u, 1u, 2u, "Below Freezing Point", "<BODY>Navigate the frozen underground Umbrella laboratory and restore power.<END>"},
        {3u, 2u, 3u, "The Hive", "<BODY>Survive the leech-infested Raccoon General Hospital and find a way out.<END>"},
        {4u, 3u, 4u, "Hellfire", "<BODY>Escape the burning Apple Inn before the entire building collapses.<END>"},
        {5u, 4u, 5u, "Decisions, Decisions", "<BODY>Infiltrate Raccoon University to synthesize Daylight before dawn.<END>"},
    };

    std::vector<std::uint8_t> buf(0x0E08u, 0u);
    for (std::size_t s = 0; s < 48u; ++s) {
        std::uint8_t* rec = buf.data() + s * 72u;
        // Mark all 48 slots disabled (-1) by default
        rec[0x44] = 0xFFu;
        rec[0x45] = 0xFFu;
        rec[0x46] = 0xFFu;
        rec[0x47] = 0xFFu;
    }

    for (const auto& sc : kScens) {
        std::uint8_t* rec = buf.data() + static_cast<std::size_t>(sc.slot) * 72u;
        rec[0x00] = 1u;
        rec[0x01] = sc.sprite;
        rec[0x02] = sc.stage;
        const std::size_t tlen = std::min<std::size_t>(std::strlen(sc.title), 64u);
        std::memcpy(rec + 0x03u, sc.title, tlen);

        const std::uint32_t doff = static_cast<std::uint32_t>(buf.size() - 0x0E08u);
        rec[0x44] = static_cast<std::uint8_t>(doff & 0xFFu);
        rec[0x45] = static_cast<std::uint8_t>((doff >> 8) & 0xFFu);
        rec[0x46] = static_cast<std::uint8_t>((doff >> 16) & 0xFFu);
        rec[0x47] = static_cast<std::uint8_t>((doff >> 24) & 0xFFu);

        const std::size_t dlen = std::strlen(sc.desc);
        buf.insert(buf.end(), reinterpret_cast<const std::uint8_t*>(sc.desc),
                   reinterpret_cast<const std::uint8_t*>(sc.desc) + dlen + 1u);
    }

    buf[0x0D83u] = 1u;
    for (std::size_t k = 0; k < 3u; ++k) {
        std::memcpy(buf.data() + 0x0DA8u + k * 32u, "AREA", 4u);
    }
    return buf;
}

std::vector<std::uint8_t> WorldState::build_f1_netbio_file1() {
    // Verified against SLUS_207.65 netwk 0x0058A630..0x0058A880:
    //   +0x00..+0x03: u8 editable[4] -> No. of Players (2/3/4), Waiting Time (5/10/15/30m), Difficulty (E/N/H/VH), Friendly Fire (Off/On)
    //   +0x07:        u8 show_friendly_fire (non-zero -> 4 rules, 0 -> 3 rules)
    //   +0x08..+0x0B: u8 default_opt[4] -> {2='4 players', 3='30 min', 1='NORMAL', 0='Off'}
    //   +0x12..+0x13: int16_le (0)
    //   +0x14:        u8 editable_room_name (1)
    //   +0x15:        u8 editable_password (1)
    //   +0x16..+0x24: char default_room_name[15]
    //   +0x25..+0x3F: char default_password[27]
    std::vector<std::uint8_t> buf(64u, 0u);
    buf[0x00] = 1u;
    buf[0x01] = 1u;
    buf[0x02] = 1u;
    buf[0x03] = 1u;
    buf[0x07] = 1u;
    buf[0x08] = 2u;  // '4' players
    buf[0x09] = 3u;  // '30 min'
    buf[0x0A] = 1u;  // 'NORMAL'
    buf[0x0B] = 0u;  // Friendly Fire 'Off'
    buf[0x14] = 1u;  // Editable room name
    buf[0x15] = 1u;  // Editable password
    std::memcpy(buf.data() + 0x16u, "OUTBREAK ROOM", 13u);
    return buf;
}

std::vector<std::uint8_t> WorldState::build_f2_netbio_blob() const {
    // Verified against SLUS_209.84 netwk 0x005F48D8 & 0x005A2800..0x005A34A0:
    // Exact 6,012-byte (0x177C) Area + Titled/Quick-Start Room-Rule Configuration Blob:
    //   +0x0000..+0x12E7: 10 Area records * 484 (0x1E4) bytes = 4,840 bytes
    //   +0x12E8..+0x12FB: 20 reserved header/separator bytes = 4,860 (0x12FC)
    //   +0x12FC..+0x177B: 4 custom rule definitions * 288 (0x120) bytes = 1,152 bytes -> total 6,012 bytes!
    std::vector<std::uint8_t> buf(6012u, 0u);

    auto write_custom_rule = [&](std::size_t idx, const char* label, const char* opt0, const char* opt1) {
        std::uint8_t* dst = buf.data() + 0x12FCu + idx * 288u;
        std::memcpy(dst, label, std::min<std::size_t>(std::strlen(label), 30u));
        dst[31] = 2u;
        std::memcpy(dst + 32u, opt0, std::min<std::size_t>(std::strlen(opt0), 31u));
        std::memcpy(dst + 64u, opt1, std::min<std::size_t>(std::strlen(opt1), 31u));
    };
    write_custom_rule(0u, "Nightmare", "Off", "On");
    write_custom_rule(1u, "Infinity", "Off", "On");
    write_custom_rule(2u, "Friendly Fire+", "Normal", "Strict");
    write_custom_rule(3u, "Cross-Region", "Enabled", "SNAP Only");

    for (std::size_t i = 0; i < 10u; ++i) {
        std::uint8_t* rec = buf.data() + i * 484u;
        const std::string title = (i < f2_plazas_.size()) ? f2_plazas_[i].display_name : ("AREA " + std::to_string(i + 1u));
        const std::string desc = (i < f2_plazas_.size()) ? f2_plazas_[i].description : "<BODY>Outbreak File #2 Area<END>";

        std::memcpy(rec + 0x01Cu, title.data(), std::min<std::size_t>(title.size(), 23u));
        std::memcpy(rec + 0x04Cu, desc.data(), std::min<std::size_t>(desc.size(), 255u));
        rec[0x14Cu] = 0u;
        std::memcpy(rec + 0x14Du, "OUTBREAK F2", 11u);
        rec[0x16Bu] = 0x03u;  // Bit 0: editable room title, Bit 1: editable password

        std::uint8_t def_diff = 1u;       // NORMAL
        std::uint8_t def_ff = 0u;         // Off
        std::uint8_t def_nightmare = 0u;  // Off
        std::uint8_t def_infinity = 0u;   // Off
        if (i == 2u) def_diff = 0u;       // BEGINNER -> EASY
        else if (i == 3u) def_diff = 2u;  // VETERAN -> HARD
        else if (i == 4u) { def_diff = 2u; def_nightmare = 1u; }  // NIGHTMARE
        else if (i == 5u) { def_diff = 3u; def_ff = 0u; }         // DESPERATE -> VERY HARD
        else if (i == 8u) { def_infinity = 1u; }                  // INFINITY

        // Mode 0 (+0x16C, 60B): Titled Room creation (adjustable rules)
        std::uint8_t* m0 = rec + 0x16Cu;
        m0[0] = 0xFBu;  // visible=1, editable=1, max_idx=3 ('4'), min_idx=0 ('1'), default=3 ('4')
        m0[1] = 0xE4u;  // visible=1, editable=1, count-1=4 (3/5/10/15/30m), default=4 ('30 min')
        m0[2] = 4u;     // 4 built-in rules from 0x00625BD0 (Difficulty, Friendly Fire, Movie Skippable, Virus Level)
        const std::uint8_t r_builtin[4][4] = {
            {1u, def_diff, 1u, 1u},
            {2u, def_ff, 1u, 1u},
            {3u, 1u, 1u, 1u},
            {4u, 0u, 1u, 1u},
        };
        std::memcpy(m0 + 3u, r_builtin, sizeof(r_builtin));
        m0[43] = 2u;  // 2 server custom rules from +0x12FC (Nightmare, Infinity)
        const std::uint8_t r_custom[2][4] = {
            {0u, def_nightmare, 1u, 1u},
            {1u, def_infinity, 1u, 1u},
        };
        std::memcpy(m0 + 44u, r_custom, sizeof(r_custom));

        // Mode 1 (+0x1A8, 60B): Quick-Start Room creation (fixed defaults, 15 min wait)
        std::uint8_t* m1 = rec + 0x1A8u;
        m1[0] = 0xB3u;  // visible=1, editable=0, max_idx=3 ('4'), min_idx=0 ('1'), default=3 ('4')
        m1[1] = 15u;    // Quick-start wait minutes (15m)
        m1[2] = 4u;
        const std::uint8_t q_builtin[4][4] = {
            {1u, def_diff, 1u, 0u},
            {2u, def_ff, 1u, 0u},
            {3u, 1u, 1u, 0u},
            {4u, 0u, 1u, 0u},
        };
        std::memcpy(m1 + 3u, q_builtin, sizeof(q_builtin));
        m1[43] = 2u;
        const std::uint8_t q_custom[2][4] = {
            {0u, def_nightmare, 1u, 0u},
            {1u, def_infinity, 1u, 0u},
        };
        std::memcpy(m1 + 44u, q_custom, sizeof(q_custom));
    }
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
    for (auto& m : it->second.members) {
        refresh_member_derived_telemetry(it->second, m);
    }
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
    refresh_member_derived_telemetry(*room, room->members.back());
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

    const bool in_match = ((room.room_stat & 0x40000000u) != 0u) || (room.jp_status == 4u);
    const std::uint64_t now_ms = steady_millis();
    bool was_host = false;
    for (auto mit = room.members.begin(); mit != room.members.end(); ++mit) {
        if (mit->user_id == user_id) {
            was_host = (mit->slot_index == 0);
            if (in_match && room.members.size() > 1u) {
                RoomMember dep = *mit;
                dep.disconnected = true;
                dep.in_game_connected = false;
                const std::uint64_t base_ms = (room.match_started_ms > 0) ? room.match_started_ms : room.created_ms;
                dep.departed_elapsed_s = (base_ms > 0 && now_ms > base_ms) ? ((now_ms - base_ms) / 1000u) : 0u;
                std::erase_if(room.departed_members, [&](const RoomMember& x) {
                    return x.user_id == dep.user_id || x.slot_index == dep.slot_index;
                });
                room.departed_members.push_back(std::move(dep));
            }
            room.members.erase(mit);
            break;
        }
    }
    if (out_was_host) *out_was_host = was_host;

    // Pre-game host departure on JP cancels the slot; if room is now empty, remove it.
    if (room.members.empty() || (was_host && !in_match && !room.members.empty() &&
                                 room.members.front().transport == TransportKind::JpTcp)) {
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
    if (room->match_started_ms == 0) {
        room->match_started_ms = steady_millis();
        room->departed_members.clear();
    }
    room->room_stat |= 0x40000000u;
    room->jp_status = 4u;
    if (!room->online_items_seeded) {
        (void)populate_unambiguous_difficulty_items(room->game, room->scenario_id, room->difficulty, room->item_slots);
    }
    return room->gamesess_id;
}

void WorldState::apply_snap_stat_to_room(GameRoom& room, std::uint32_t stat_val) {
    room.room_stat = stat_val;
    const std::uint32_t packed = (stat_val & ~0x40000000u) >> 1;
    if (packed != 0u) {
        const std::uint16_t scen = static_cast<std::uint16_t>(packed & 0xFFu);
        if (scen != 0u) room.scenario_id = scen;
        room.difficulty = static_cast<std::uint8_t>((packed >> 10) & 0x3u);
        room.friendly_fire = static_cast<std::uint8_t>((packed >> 12) & 0x3u);
        room.jp_prop = (0x0011u << 16) | room.scenario_id;
    }
    if ((stat_val & 0x40000000u) != 0u) {
        if (room.match_started_ms == 0) {
            room.match_started_ms = steady_millis();
            room.departed_members.clear();
        }
        room.jp_status = 4u;
        if (!room.online_items_seeded) {
            (void)populate_unambiguous_difficulty_items(room.game, room.scenario_id, room.difficulty, room.item_slots);
        }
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

namespace {

std::string html_esc_db(std::string_view s) {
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

std::string json_esc_db(std::string_view s) {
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

const char* short_char_label(std::uint8_t cid) noexcept {
    switch (cid) {
    case 0: return "Kevin";
    case 1: return "Mark";
    case 2: return "Jim";
    case 3: return "George";
    case 4: return "David";
    case 5: return "Alyssa";
    case 6: return "Yoko";
    case 7: return "Cindy";
    default: return "NPC";
    }
}

const char* db_scenario_title(GameTitle game, std::uint8_t scen_id) noexcept {
    if (game == GameTitle::File1) {
        switch (scen_id) {
        case 1: return "Outbreak";
        case 2: return "Below Freezing Point";
        case 3: return "The Hive";
        case 4: return "Hellfire";
        case 5: return "Decisions, Decisions";
        default: return "Scenario";
        }
    }
    switch (scen_id) {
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
    default: return "Scenario";
    }
}

std::string format_clear_ticks_30fps(std::uint32_t ticks) {
    const std::uint32_t total_sec = ticks / 30u;
    const std::uint32_t hrs = total_sec / 3600u;
    const std::uint32_t mins = (total_sec % 3600u) / 60u;
    const std::uint32_t secs = total_sec % 60u;
    char buf[32];
    if (hrs > 0u) {
        std::snprintf(buf, sizeof(buf), "%u:%02u:%02u", hrs, mins, secs);
    } else {
        std::snprintf(buf, sizeof(buf), "%um %02us", mins, secs);
    }
    return std::string(buf);
}

std::optional<std::string> db_json_str(std::string_view obj, std::string_view key) {
    const std::string needle = "\"" + std::string(key) + "\":\"";
    std::size_t p = obj.find(needle);
    if (p == std::string_view::npos) return std::nullopt;
    p += needle.size();
    std::string out;
    while (p < obj.size()) {
        const char c = obj[p++];
        if (c == '"') return out;
        if (c == '\\' && p < obj.size()) out.push_back(obj[p++]);
        else out.push_back(c);
    }
    return std::nullopt;
}

std::uint32_t db_json_u32(std::string_view obj, std::string_view key, std::uint32_t def = 0u) {
    const std::string needle = "\"" + std::string(key) + "\":";
    std::size_t p = obj.find(needle);
    if (p == std::string_view::npos) return def;
    p += needle.size();
    while (p < obj.size() && obj[p] == ' ') ++p;
    if (p < obj.size() && obj.substr(p, 4) == "true") return 1u;
    if (p < obj.size() && obj.substr(p, 5) == "false") return 0u;
    std::uint32_t v = 0;
    bool any = false;
    while (p < obj.size() && obj[p] >= '0' && obj[p] <= '9') {
        v = v * 10u + static_cast<std::uint32_t>(obj[p++] - '0');
        any = true;
    }
    return any ? v : def;
}

}  // namespace

void WorldState::set_rankings_persistence(std::string json_path, ServerOptions::MatchResultCallback cb) {
    rankings_json_path_ = std::move(json_path);
    match_result_cb_ = std::move(cb);
    if (!rankings_json_path_.empty()) {
        (void)load_rankings_json(rankings_json_path_);
    }
}

void WorldState::record_match_result(MatchClearRecord rec) {
    if (rec.recorded_ms == 0u) rec.recorded_ms = steady_millis();
    if (rec.login.empty() && !rec.gamesess.empty()) {
        rec.login = strip_auth_realm(rec.gamesess);
    } else if (!rec.login.empty()) {
        rec.login = strip_auth_realm(rec.login);
        if (rec.gamesess.empty()) rec.gamesess = rec.login;
    }
    if (rec.players.empty()) {
        if (!rec.login.empty()) rec.players.push_back(rec.login);
        for (const auto& tm : rec.teammates) {
            if (!tm.name.empty()) rec.players.push_back(strip_auth_realm(tm.name));
        }
    }

    const std::string player_disp = !rec.login.empty() ? rec.login : "Survivor";
    const std::string lkey = normalize_key(player_disp);
    if (!lkey.empty()) {
        auto& pmap = (rec.game == GameTitle::File1) ? f1_points_board_ : f2_points_board_;
        PointsRankEntry& pe = pmap[lkey];
        pe.login_key = lkey;
        pe.display_name = player_disp;
        pe.total_points += rec.result_points;
        ++pe.runs;
        if (rec.cleared) ++pe.clears;
        pe.last_character_id = rec.character_id;

        if (rec.cleared && rec.clear_time_frames > 0u && rec.scenario_id > 0u) {
            auto& cmap = (rec.game == GameTitle::File1) ? f1_clear_boards_ : f2_clear_boards_;
            const std::uint16_t bkey =
                static_cast<std::uint16_t>((static_cast<std::uint16_t>(rec.scenario_id) << 8) | rec.mode);
            auto& board = cmap[bkey];
            auto it = board.find(lkey);
            if (it == board.end() || rec.clear_time_frames < it->second.clear_time_frames ||
                (rec.clear_time_frames == it->second.clear_time_frames &&
                 rec.result_points > it->second.result_points)) {
                ClearTimeRankEntry ce;
                ce.login_key = lkey;
                ce.display_name = player_disp;
                ce.scenario_id = rec.scenario_id;
                ce.mode = rec.mode;
                ce.character_id = rec.character_id;
                ce.clear_time_frames = rec.clear_time_frames;
                ce.result_points = rec.result_points;
                ce.teammates = rec.teammates;
                for (auto& tm : ce.teammates) tm.name = strip_auth_realm(tm.name);
                board[lkey] = std::move(ce);
            }
        }
    }

    if (match_result_cb_) {
        match_result_cb_(rec);
    }

    auto& vec = (rec.game == GameTitle::File1) ? f1_results_ : f2_results_;
    vec.push_back(std::move(rec));
    if (vec.size() > 200u) {
        vec.erase(vec.begin());
    }
    if (!rankings_json_path_.empty()) {
        (void)save_rankings_json(rankings_json_path_);
    }
}

void WorldState::clear_match_results(std::optional<GameTitle> game) {
    if (!game || *game == GameTitle::File1) {
        f1_results_.clear();
        f1_points_board_.clear();
        f1_clear_boards_.clear();
    }
    if (!game || *game == GameTitle::File2) {
        f2_results_.clear();
        f2_points_board_.clear();
        f2_clear_boards_.clear();
    }
    if (!rankings_json_path_.empty()) {
        (void)save_rankings_json(rankings_json_path_);
    }
}

bool WorldState::save_rankings_json(std::string_view path) const {
    if (path.empty()) return false;
    std::ofstream ofs{std::string(path), std::ios::binary | std::ios::trunc};
    if (!ofs) return false;
    ofs << "{\"records\":[";
    bool first = true;
    auto emit = [&](const std::vector<MatchClearRecord>& vec) {
        for (const auto& r : vec) {
            if (!first) ofs << ",";
            first = false;
            ofs << "{"
                << "\"game\":" << static_cast<unsigned>(r.game == GameTitle::File2 ? 2u : 1u) << ","
                << "\"cleared\":" << (r.cleared ? 1u : 0u) << ","
                << "\"mode\":" << static_cast<unsigned>(r.mode) << ","
                << "\"scenario_id\":" << static_cast<unsigned>(r.scenario_id) << ","
                << "\"login\":\"" << json_esc_db(r.login) << "\","
                << "\"gamesess\":\"" << json_esc_db(r.gamesess) << "\","
                << "\"alive_status\":" << static_cast<unsigned>(r.alive_status) << ","
                << "\"character_id\":" << static_cast<unsigned>(r.character_id) << ","
                << "\"clear_time_frames\":" << r.clear_time_frames << ","
                << "\"result_points\":" << r.result_points << ","
                << "\"m0\":\"" << json_esc_db(r.teammates[0].name) << "\","
                << "\"m0a\":" << static_cast<unsigned>(r.teammates[0].alive_status) << ","
                << "\"m0c\":" << static_cast<unsigned>(r.teammates[0].character_id) << ","
                << "\"m1\":\"" << json_esc_db(r.teammates[1].name) << "\","
                << "\"m1a\":" << static_cast<unsigned>(r.teammates[1].alive_status) << ","
                << "\"m1c\":" << static_cast<unsigned>(r.teammates[1].character_id) << ","
                << "\"m2\":\"" << json_esc_db(r.teammates[2].name) << "\","
                << "\"m2a\":" << static_cast<unsigned>(r.teammates[2].alive_status) << ","
                << "\"m2c\":" << static_cast<unsigned>(r.teammates[2].character_id)
                << "}";
        }
    };
    emit(f1_results_);
    emit(f2_results_);
    ofs << "]}\n";
    return ofs.good();
}

bool WorldState::load_rankings_json(std::string_view path) {
    if (path.empty()) return false;
    std::ifstream ifs{std::string(path), std::ios::binary};
    if (!ifs) return false;
    std::ostringstream ss;
    ss << ifs.rdbuf();
    const std::string data = ss.str();

    const std::string saved_path = rankings_json_path_;
    const auto saved_cb = match_result_cb_;
    rankings_json_path_.clear();
    match_result_cb_ = {};

    f1_results_.clear();
    f2_results_.clear();
    f1_points_board_.clear();
    f2_points_board_.clear();
    f1_clear_boards_.clear();
    f2_clear_boards_.clear();

    std::size_t pos = data.find("\"records\"");
    if (pos != std::string::npos) {
        pos = data.find('[', pos);
        while (pos != std::string::npos) {
            const std::size_t ob = data.find('{', pos);
            if (ob == std::string::npos) break;
            const std::size_t cb_pos = data.find('}', ob);
            if (cb_pos == std::string::npos) break;
            const std::string_view obj(data.data() + ob, cb_pos - ob + 1u);
            MatchClearRecord r;
            r.game = (db_json_u32(obj, "game", 1u) == 2u) ? GameTitle::File2 : GameTitle::File1;
            r.cleared = (db_json_u32(obj, "cleared", 1u) != 0u);
            r.mode = static_cast<std::uint8_t>(db_json_u32(obj, "mode", 0u));
            r.difficulty = r.mode;
            r.scenario_id = static_cast<std::uint8_t>(db_json_u32(obj, "scenario_id", 1u));
            r.login = db_json_str(obj, "login").value_or("");
            r.gamesess = db_json_str(obj, "gamesess").value_or(r.login);
            r.alive_status = static_cast<std::uint8_t>(db_json_u32(obj, "alive_status", 1u));
            r.character_id = static_cast<std::uint8_t>(db_json_u32(obj, "character_id", 0u));
            r.clear_time_frames = db_json_u32(obj, "clear_time_frames", 0u);
            r.result_points = db_json_u32(obj, "result_points", 0u);
            r.teammates[0] = {db_json_str(obj, "m0").value_or(""),
                              static_cast<std::uint8_t>(db_json_u32(obj, "m0a", 0u)),
                              static_cast<std::uint8_t>(db_json_u32(obj, "m0c", 0u))};
            r.teammates[1] = {db_json_str(obj, "m1").value_or(""),
                              static_cast<std::uint8_t>(db_json_u32(obj, "m1a", 0u)),
                              static_cast<std::uint8_t>(db_json_u32(obj, "m1c", 0u))};
            r.teammates[2] = {db_json_str(obj, "m2").value_or(""),
                              static_cast<std::uint8_t>(db_json_u32(obj, "m2a", 0u)),
                              static_cast<std::uint8_t>(db_json_u32(obj, "m2c", 0u))};
            record_match_result(std::move(r));
            pos = cb_pos + 1u;
        }
    }

    rankings_json_path_ = saved_path;
    match_result_cb_ = saved_cb;
    return true;
}

const std::vector<MatchClearRecord>& WorldState::recent_results(GameTitle game) const noexcept {
    return game == GameTitle::File1 ? f1_results_ : f2_results_;
}

std::vector<PointsRankEntry> WorldState::points_leaderboard(GameTitle game, std::size_t max_rows) const {
    const auto& pmap = (game == GameTitle::File1) ? f1_points_board_ : f2_points_board_;
    std::vector<PointsRankEntry> out;
    out.reserve(pmap.size());
    for (const auto& [_, e] : pmap) out.push_back(e);
    std::sort(out.begin(), out.end(), [](const PointsRankEntry& a, const PointsRankEntry& b) {
        if (a.total_points != b.total_points) return a.total_points > b.total_points;
        if (a.clears != b.clears) return a.clears > b.clears;
        return a.login_key < b.login_key;
    });
    if (out.size() > max_rows) out.resize(max_rows);
    return out;
}

std::vector<ClearTimeRankEntry> WorldState::clear_time_leaderboard(
    GameTitle game,
    std::uint8_t scenario_id,
    std::optional<std::uint8_t> mode,
    std::size_t max_rows) const {
    const auto& cmap = (game == GameTitle::File1) ? f1_clear_boards_ : f2_clear_boards_;
    std::map<std::string, ClearTimeRankEntry> merged;
    for (const auto& [bkey, board] : cmap) {
        const auto sc = static_cast<std::uint8_t>(bkey >> 8);
        const auto md = static_cast<std::uint8_t>(bkey & 0xFFu);
        if (sc != scenario_id) continue;
        if (mode && md != *mode) continue;
        for (const auto& [lkey, ce] : board) {
            auto it = merged.find(lkey);
            if (it == merged.end() || ce.clear_time_frames < it->second.clear_time_frames ||
                (ce.clear_time_frames == it->second.clear_time_frames && ce.result_points > it->second.result_points)) {
                merged[lkey] = ce;
            }
        }
    }
    std::vector<ClearTimeRankEntry> out;
    out.reserve(merged.size());
    for (auto& [_, e] : merged) out.push_back(std::move(e));
    std::sort(out.begin(), out.end(), [](const ClearTimeRankEntry& a, const ClearTimeRankEntry& b) {
        if (a.clear_time_frames != b.clear_time_frames) return a.clear_time_frames < b.clear_time_frames;
        if (a.result_points != b.result_points) return a.result_points > b.result_points;
        return a.login_key < b.login_key;
    });
    if (out.size() > max_rows) out.resize(max_rows);
    return out;
}

std::string WorldState::render_database_page(GameTitle game,
                                             std::string_view sub_page,
                                             std::string_view link_prefix,
                                             std::string_view back_href,
                                             std::string_view fallback_html) const {
    std::string page_upper(sub_page);
    for (char& c : page_upper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));

    if ((page_upper.empty() || page_upper == "DATABASE.HTM") &&
        !fallback_html.empty() && fallback_html.find("UMBRELLANET") == std::string_view::npos) {
        return std::string(fallback_html);
    }

    const bool is_lbs = back_href.starts_with("mmbb://");
    const std::string index_href = std::string(link_prefix) + "DATABASE.HTM";
    const std::uint8_t max_scen = (game == GameTitle::File1) ? 5u : 11u;

    std::ostringstream oss;
    oss << "<HTML><HEAD><TITLE>UmbrellaNet Database</TITLE></HEAD>"
        << "<!--<GAME-STYLE>\"BACK=ON:" << back_href << "\"</GAME-STYLE>-->"
        << "<BODY BGCOLOR=\"#000000\" TEXT=\"#FFFFFF\" LINK=\"#66CCFF\" VLINK=\"#66CCFF\"><CENTER>";

    // Sub-page 1: Total Result Points Leaderboard (RANK_PTS.HTM)
    if (page_upper == "RANK_PTS.HTM" || page_upper == "PTS") {
        oss << "<H3>" << (game == GameTitle::File1 ? "OUTBREAK TOTAL POINTS RANKING" : "FILE #2 TOTAL POINTS RANKING")
            << "</H3>";
        const auto pts = points_leaderboard(game, 25u);
        if (pts.empty()) {
            oss << "<P>No survivor result points recorded yet.</P>";
        } else {
            oss << "<TABLE BORDER=\"1\" CELLPADDING=\"3\">"
                << "<TR><TD>#</TD><TD>Survivor</TD><TD>Char</TD><TD>Clears</TD><TD>Total Points</TD></TR>";
            for (std::size_t i = 0; i < pts.size(); ++i) {
                const auto& e = pts[i];
                oss << "<TR><TD>" << (i + 1u) << "</TD><TD>" << html_esc_db(e.display_name) << "</TD><TD>"
                    << short_char_label(e.last_character_id) << "</TD><TD>" << e.clears << "/" << e.runs
                    << "</TD><TD>" << e.total_points << " P</TD></TR>";
            }
            oss << "</TABLE>";
        }
        oss << "<P><A HREF=\"" << index_href << "\">Back to Database Index</A> | "
            << "<A HREF=\"" << back_href << "\">" << (is_lbs ? "Return to Lobby" : "Return to Portal") << "</A></P>";
        if (!is_lbs) oss << "<P><A HREF=\"AMUSA_MENU_BACK\">Return to Game Menu</A></P>";
        oss << "</CENTER></BODY></HTML>";
        return oss.str();
    }

    // Sub-page 2: Per-Scenario Fastest Clear Time Board (RANK_CLR_<n>.HTM)
    if (page_upper.starts_with("RANK_CLR_")) {
        std::string num_s(page_upper.substr(9u));
        const std::size_t dot = num_s.find('.');
        if (dot != std::string::npos) num_s.resize(dot);
        std::optional<std::uint8_t> mode_filter;
        const std::size_t us = num_s.find('_');
        if (us != std::string::npos) {
            mode_filter = static_cast<std::uint8_t>(std::strtoul(num_s.c_str() + us + 1u, nullptr, 10));
            num_s.resize(us);
        }
        const auto scen_id = static_cast<std::uint8_t>(
            std::clamp<unsigned long>(std::strtoul(num_s.c_str(), nullptr, 10), 1ul, max_scen));

        oss << "<H3>" << db_scenario_title(game, scen_id) << " - FASTEST CLEARS</H3>";
        if (game == GameTitle::File1) {
            oss << "<P><A HREF=\"" << link_prefix << "RANK_CLR_" << static_cast<unsigned>(scen_id)
                << ".HTM\">All Modes</A> | "
                << "<A HREF=\"" << link_prefix << "RANK_CLR_" << static_cast<unsigned>(scen_id)
                << "_0.HTM\">Scenario Mode</A> | "
                << "<A HREF=\"" << link_prefix << "RANK_CLR_" << static_cast<unsigned>(scen_id)
                << "_1.HTM\">Free Mode</A></P>";
        }
        const auto rows = clear_time_leaderboard(game, scen_id, mode_filter, 20u);
        if (rows.empty()) {
            oss << "<P>No clears recorded for this scenario yet.</P>";
        } else {
            oss << "<TABLE BORDER=\"1\" CELLPADDING=\"3\">"
                << "<TR><TD>#</TD><TD>Player</TD><TD>Char</TD><TD>Clear Time</TD><TD>Points</TD><TD>Teammates</TD></TR>";
            for (std::size_t i = 0; i < rows.size(); ++i) {
                const auto& e = rows[i];
                std::string mates;
                for (const auto& tm : e.teammates) {
                    if (tm.name.empty()) continue;
                    if (!mates.empty()) mates.append(", ");
                    mates.append(html_esc_db(tm.name));
                    mates.push_back('(');
                    mates.append(short_char_label(tm.character_id));
                    if (tm.alive_status == 0u) mates.append("/RIP");
                    mates.push_back(')');
                }
                if (mates.empty()) mates = "Solo";
                oss << "<TR><TD>" << (i + 1u) << "</TD><TD>" << html_esc_db(e.display_name) << "</TD><TD>"
                    << short_char_label(e.character_id) << "</TD><TD>"
                    << format_clear_ticks_30fps(e.clear_time_frames) << "</TD><TD>"
                    << e.result_points << " P</TD><TD>" << mates << "</TD></TR>";
            }
            oss << "</TABLE>";
        }
        oss << "<P><A HREF=\"" << index_href << "\">Back to Database Index</A> | "
            << "<A HREF=\"" << back_href << "\">" << (is_lbs ? "Return to Lobby" : "Return to Portal") << "</A></P>";
        if (!is_lbs) oss << "<P><A HREF=\"AMUSA_MENU_BACK\">Return to Game Menu</A></P>";
        oss << "</CENTER></BODY></HTML>";
        return oss.str();
    }

    // Main DATABASE.HTM Index Page
    std::size_t open_rooms = 0;
    std::size_t active_matches = 0;
    std::size_t room_players = 0;
    for (const auto& [oid, rm] : rooms_) {
        if (rm.game != game) continue;
        room_players += rm.members.size();
        if (rm.jp_status == 4u || (rm.room_stat & 0x40000000u) != 0u) ++active_matches;
        else ++open_rooms;
    }

    oss << "<H3>" << (game == GameTitle::File1 ? "OUTBREAK SURVIVOR DATABASE" : "OUTBREAK FILE #2 DATABASE") << "</H3>"
        << "<TABLE BORDER=\"1\" CELLPADDING=\"3\">"
        << "<TR><TD>Accounts</TD><TD>" << accounts_.size() << "</TD>"
        << "<TD>Rooms</TD><TD>" << open_rooms << "</TD>"
        << "<TD>In-Game</TD><TD>" << active_matches << " (" << room_players << "P)</TD></TR>"
        << "</TABLE>"
        << "<P><B><A HREF=\"" << link_prefix << "RANK_PTS.HTM\">[ Total Result Points Leaderboard ]</A></B></P>"
        << "<H4>SCENARIO CLEAR TIME RANKINGS</H4><P>";
    for (std::uint8_t s = 1u; s <= max_scen; ++s) {
        if (s > 1u) oss << " | ";
        oss << "<A HREF=\"" << link_prefix << "RANK_CLR_" << static_cast<unsigned>(s) << ".HTM\">"
            << db_scenario_title(game, s) << "</A>";
    }
    oss << "</P>";

    const auto& results = recent_results(game);
    if (!results.empty()) {
        oss << "<H4>RECENT SCENARIO CLEARS &amp; RANKING</H4>"
            << "<TABLE BORDER=\"1\" CELLPADDING=\"3\">"
            << "<TR><TD>Player</TD><TD>Scenario</TD><TD>Clear Time</TD><TD>Points</TD></TR>";
        const std::size_t count = std::min<std::size_t>(results.size(), 6u);
        for (std::size_t i = 0; i < count; ++i) {
            const auto& r = results[results.size() - 1u - i];
            oss << "<TR><TD>" << html_esc_db(!r.login.empty() ? r.login : r.gamesess) << "</TD><TD>"
                << db_scenario_title(game, r.scenario_id) << "</TD><TD>"
                << format_clear_ticks_30fps(r.clear_time_frames) << "</TD><TD>"
                << r.result_points << " P</TD></TR>";
        }
        oss << "</TABLE>";
    }
    oss << "<P><A HREF=\"" << back_href << "\">" << (is_lbs ? "Return to Lobby" : "Return to Portal") << "</A></P>";
    if (!is_lbs) oss << "<P><A HREF=\"AMUSA_MENU_BACK\">Return to Game Menu</A></P>";
    oss << "</CENTER></BODY></HTML>";
    return oss.str();
}

std::string WorldState::render_database_html(GameTitle game, std::string_view fallback_html) const {
    return render_database_page(game,
                                "DATABASE.HTM",
                                game == GameTitle::File1 ? "lbs://lbs/01/" : "lbs://lbs/04/",
                                "mmbb://BACK_TO_MENU",
                                fallback_html);
}

bool WorldState::seed_room_item_slot(std::uint32_t room_oid,
                                     std::uint8_t slot_index,
                                     std::uint16_t item_id,
                                     std::int16_t count) {
    if (slot_index == 0) return false;
    GameRoom* room = find_room_by_oid(room_oid);
    if (!room) return false;
    RoomItemSlotState& st = room->item_slots[slot_index];
    st.known_id = true;
    st.manual_seed = true;
    st.item_id = item_id;
    st.count = count;
    for (auto& m : room->members) {
        refresh_member_derived_telemetry(*room, m);
    }
    return true;
}

std::size_t WorldState::seed_scenario_online_items(std::uint32_t room_oid, std::uint16_t rng_seed) {
    GameRoom* room = find_room_by_oid(room_oid);
    if (!room) return 0u;
    room->rng_seed = rng_seed;
    const std::size_t n =
        populate_online_scenario_items(room->game, room->scenario_id, room->difficulty, rng_seed, room->item_slots);
    if (n > 0u) room->online_items_seeded = true;
    for (auto& m : room->members) {
        refresh_member_derived_telemetry(*room, m);
    }
    return n;
}

std::string WorldState::room_name(GameTitle game, std::uint16_t lobby_scenario_id, std::uint16_t room_id) {
    return lookup_scenario_room_name(game, lobby_scenario_id, room_id);
}

std::string WorldState::character_name(std::int16_t character_id, std::uint8_t npc_model) {
    if (npc_model > 0) {
        return "NPC #" + std::to_string(static_cast<unsigned>(npc_model - 1u));
    }
    switch (character_id) {
    case 0: return "Kevin Ryman";
    case 1: return "Mark Wilkins";
    case 2: return "Jim Chapman";
    case 3: return "George Hamilton";
    case 4: return "David King";
    case 5: return "Alyssa Ashcroft";
    case 6: return "Yoko Suzuki";
    case 7: return "Cindy Lennox";
    default: return character_id >= 0 ? ("Survivor #" + std::to_string(character_id)) : "Unassigned";
    }
}

std::int16_t WorldState::character_default_max_hp(std::int16_t character_id,
                                                  GameTitle game,
                                                  std::uint8_t f2_handicap) noexcept {
    // Retail D_006E6ED0[0..7] (player_16.c, verified in both SLPM_654.28 & SLPM_656.92):
    std::int32_t base = 2000;
    switch (character_id) {
    case 0: base = 2300; break;  // Kevin
    case 1: base = 3000; break;  // Mark
    case 2: base = 1800; break;  // Jim
    case 3: base = 2100; break;  // George
    case 4: base = 2200; break;  // David
    case 5: base = 2000; break;  // Alyssa
    case 6: base = 1300; break;  // Yoko
    case 7: base = 1500; break;  // Cindy
    default: base = 2000; break;
    }
    if (game == GameTitle::File2) {
        // Retail File 2 D_00728450[0..3] = {1.0f, 0.8f, 0.5f, 0.3f} (player_16.c:125)
        static constexpr float kF2Scales[4] = {1.0f, 0.8f, 0.5f, 0.3f};
        base = static_cast<std::int32_t>(static_cast<float>(base) * kF2Scales[f2_handicap & 3u]);
    }
    return static_cast<std::int16_t>(base);
}

std::string WorldState::item_category(std::int32_t item_id) {
    if (item_id < 0) return "unknown";
    switch (item_id) {
    case 0x190: return "kevin45";
    case 0x00:
    case 0x01:
    case 0x02:
    case 0x05:
    case 0x08:
    case 0x191:
    case 0x1C5:
    case 0x1C8:
        return "handgun";
    case 0x03:
    case 0x04:
    case 0x06:
    case 0x07:
        return "magnum";
    case 0x0A:
        return "smg";
    case 0x0B:
    case 0x0C:
    case 0x1C6:
        return "shotgun";
    case 0x0D:
    case 0x0E:
        return "rifle";
    case 0x0F:
    case 0x10:
    case 0x11:
    case 0x12:
    case 0x14:
    case 0x17:
    case 0x18:
    case 0x19:
    case 0x1A:
    case 0x1B:
    case 0x20:
        return "launcher";
    case 0x13:
    case 0x1C:
    case 0x1D:
    case 0x1E:
    case 0x1F:
        return "spray_weapon";
    case 0x64:
    case 0x65:
    case 0x66:
    case 0x6D:
    case 0x71:
    case 0x197:
        return "melee_blade";
    case 0x67:
    case 0x68:
    case 0x69:
    case 0x6A:
    case 0x6B:
    case 0x6E:
    case 0x6F:
    case 0x70:
    case 0x73:
    case 0x74:
    case 0x75:
    case 0x77:
    case 0x198:
        return "melee_blunt";
    case 0x6C:
    case 0x72:
    case 0x76:
    case 0xA0:
        return "thrown";
    case 0xC8:
    case 0xC9:
    case 0xCA:
    case 0xCB:
    case 0xCC:
    case 0xCD:
    case 0xCE:
    case 0xCF:
    case 0xD0:
    case 0xD1:
    case 0xD2:
    case 0xD3:
        return "magazine";
    case 0xFA:
    case 0xFB:
    case 0xFC:
    case 0xFD:
    case 0xFE:
    case 0xFF:
    case 0x100:
    case 0x101:
    case 0x102:
    case 0x103:
    case 0x104:
    case 0x105:
    case 0x106:
    case 0x107:
        return "ammo";
    case 0x12C:
        return "herb_green";
    case 0x12D:
        return "herb_blue";
    case 0x12E:
        return "herb_red";
    case 0x12F:
    case 0x130:
    case 0x131:
    case 0x132:
    case 0x133:
    case 0x134:
    case 0x139:
        return "herb_mixed";
    case 0x135:
        return "aid_spray";
    case 0x136:
    case 0x137:
    case 0x13B:
    case 0x13E:
        return "medicine";
    case 0x138:
    case 0x13A:
    case 0x13C:
    case 0x13D:
        return "antivirus";
    case 0x9B:
    case 0x9C:
    case 0x9D:
    case 0x9E:
    case 0x9F:
    case 0x1C3:
    case 0x1C4:
        return "bottle";
    case 0x192:
    case 0x193:
    case 0x194:
    case 0x195:
    case 0x196:
    case 0x199:
    case 0x19A:
    case 0x19B:
    case 0x19C:
    case 0x19D:
    case 0x19E:
    case 0x19F:
    case 0x1A0:
    case 0x1A1:
    case 0x1A2:
    case 0x1A3:
    case 0x1A4:
    case 0x1C2:
    case 0x1C7:
        return "tool";
    default:
        return item_id >= 10000 ? "key" : "tool";
    }
}

std::string WorldState::item_name(std::int32_t item_id) {
    if (item_id < 0) return "Unknown";
    switch (item_id) {
    // Firearms & Launchers
    case 0x00: return "Handgun";
    case 0x01: return "Handgun SG";
    case 0x02: return "Handgun GL";
    case 0x03: return "Magnum Handgun";
    case 0x04: return "Magnum Revolver";
    case 0x05: return "Handgun HP";
    case 0x06: return "High Power Revolver";
    case 0x07: return "Revolver";
    case 0x08: return "Burst Handgun";
    case 0x0A: return "Submachine Gun";
    case 0x0B: return "Shotgun";
    case 0x0C: return "Shotgun E";
    case 0x0D: return "Hunting Rifle";
    case 0x0E: return "Assault Rifle";
    case 0x0F: return "Capsule Shooter (B)";
    case 0x10: return "Capsule Shooter (R)";
    case 0x11: return "Capsule Shooter (G)";
    case 0x12: return "Capsule Shooter (W)";
    case 0x13: return "Mine Detector";
    case 0x14: return "Rocket Launcher";
    case 0x17: return "Grenade Launcher (Burst)";
    case 0x18: return "Grenade Launcher (Flame)";
    case 0x19: return "Grenade Launcher (Acid)";
    case 0x1A: return "Grenade Launcher (Ext)";
    case 0x1B: return "Grenade Launcher (Gas)";
    case 0x1C: return "Pesticide Spray";
    case 0x1D: return "Flame Spray";
    case 0x1E: return "Stun Gun";
    case 0x1F: return "Nail Gun";
    case 0x20: return "Ampoule Shooter";

    // Melee & Thrown Weapons
    case 0x64: return "Survival Knife";
    case 0x65: return "Folding Knife";
    case 0x66: return "Kitchen Knife";
    case 0x67: return "Iron Pipe";
    case 0x68: return "Bent Iron Pipe";
    case 0x69: return "Broken Iron Pipe";
    case 0x6A: return "Long Pole";
    case 0x6B: return "Square Timber";
    case 0x6C: return "Detonator Switch";
    case 0x6D: return "Axe";
    case 0x6E: return "Deck Brush";
    case 0x6F: return "Wooden Stick";
    case 0x70: return "Stick Stub";
    case 0x71: return "Spear";
    case 0x72: return "Molotov Cocktail";
    case 0x73: return "Hammer";
    case 0x74: return "Crutch";
    case 0x75: return "Stun Rod";
    case 0x76: return "Concrete Piece";
    case 0x77: return "Broken Crutch";

    // Chemical Bottles & Explosives
    case 0x9B: return "Empty Bottle";
    case 0x9C: return "Red Chemical";
    case 0x9D: return "Solvent Bottle";
    case 0x9E: return "Yellow Chemical";
    case 0x9F: return "Grey Chemical";
    case 0xA0: return "Time Bomb";

    // Magazines & Loaders
    case 0xC8: return "Handgun Magazine";
    case 0xC9: return "Handgun SG Magazine";
    case 0xCA: return "Handgun GL Magazine";
    case 0xCB: return "Magnum Handgun Mag";
    case 0xCC: return "Magnum Speed Loader";
    case 0xCD: return "Revolver Speed Loader";
    case 0xCE: return "SMG Magazine";
    case 0xCF: return "Assault Rifle Magazine";
    case 0xD1: return "Burst Handgun Magazine";
    case 0xD2: return ".45 Auto Magazine";
    case 0xD3: return "Handgun HP Magazine";

    // Ammunition
    case 0xFA: return "Handgun Rounds";
    case 0xFB: return "Magnum Handgun Rounds";
    case 0xFC: return "Magnum Revolver Rounds";
    case 0xFD: return "Revolver Rounds";
    case 0xFE: return "Shotgun Shells";
    case 0xFF: return "Rifle Rounds";
    case 0x100: return "Rocket Rounds";
    case 0x101: return "Burst Grenade Rounds";
    case 0x102: return "Flame Grenade Rounds";
    case 0x103: return "Acid Grenade Rounds";
    case 0x105: return "Gas Grenade Rounds";
    case 0x106: return ".45 Auto Rounds";

    // Herbs & Medicine
    case 0x12C: return "Green Herb";
    case 0x12D: return "Blue Herb";
    case 0x12E: return "Red Herb";
    case 0x12F: return "Mixed Herb (G+G)";
    case 0x130: return "Mixed Herb (G+G+G)";
    case 0x131: return "Mixed Herb (G+R)";
    case 0x132: return "Mixed Herb (G+B)";
    case 0x133: return "Mixed Herb (G+G+B)";
    case 0x134: return "Mixed Herb (G+R+B)";
    case 0x135: return "First Aid Spray";
    case 0x136: return "Recovery Medicine";
    case 0x137: return "Hemostat";
    case 0x138: return "Daylight";
    case 0x139: return "Mixed Herb (B+R)";
    case 0x13A: return "Antidote";
    case 0x13B: return "Recovery Medicine (L)";
    case 0x13C: return "Antivirus";
    case 0x13D: return "Antivirus (L)";
    case 0x13E: return "Recovery Base";

    // Personal & Special Items
    case 0x190: return "Kevin's .45 Auto";
    case 0x191: return "Mark's Handgun";
    case 0x192: return "Wallet";
    case 0x193: return "Coin";
    case 0x194: return "Key Pick";
    case 0x195: return "Medical Set";
    case 0x196: return "Tool Pouch";
    case 0x197: return "David's Folding Knife";
    case 0x198: return "Monkey Wrench";
    case 0x199: return "Vinyl Tape";
    case 0x19A: return "Junk Parts";
    case 0x19B: return "Picking Tool";
    case 0x19C: return "Yoko's Knapsack";
    case 0x19D: return "Herb Case";
    case 0x19E: return "Lockpick (I)";
    case 0x19F: return "Lockpick (S)";
    case 0x1A0: return "Lockpick (W)";
    case 0x1A1: return "Lockpick (P)";
    case 0x1A2: return "Tourniquet";
    case 0x1A3: return "Lucky Coin";
    case 0x1A4: return "Charm";

    // Craft / Misc
    case 0x1C2: return "Lighter";
    case 0x1C3: return "Alcohol Bottle";
    case 0x1C4: return "Newspaper Bottle";
    case 0x1C5: return "Broken Handgun";
    case 0x1C6: return "Broken Shotgun";
    case 0x1C7: return "Battery";
    case 0x1C8: return "Broken Handgun SG";
    default:
        if (item_id >= 10000) return "Scenario Key #" + std::to_string(item_id - 10000);
        return "Item 0x" + ([](int v) {
            char b[12];
            std::snprintf(b, sizeof(b), "%X", static_cast<unsigned>(v));
            return std::string(b);
        })(item_id);
    }
}

void WorldState::refresh_member_derived_telemetry(GameRoom& room, RoomMember& member) {
    LivePlayerTelemetry& t = member.telemetry;
    t.slot_index = member.slot_index;

    // Fallback to lobby NetMiniData character choice (+0xC8/+0xCA) until Channel 6 msg 1 arrives.
    if (t.character_id < 0) {
        bool has_mini = false;
        for (std::size_t k = 0xC8u; k <= 0xCFu; ++k) {
            if (member.profile[k] != 0u) {
                has_mini = true;
                break;
            }
        }
        if (has_mini) {
            const auto cid = static_cast<std::int16_t>(
                static_cast<std::uint16_t>(member.profile[0xC8]) |
                (static_cast<std::uint16_t>(member.profile[0xC9]) << 8));
            const auto ckind = static_cast<std::int16_t>(
                static_cast<std::uint16_t>(member.profile[0xCA]) |
                (static_cast<std::uint16_t>(member.profile[0xCB]) << 8));
            if (ckind == 0 && cid >= 0 && cid < 8) {
                t.character_id = cid;
            } else if (ckind != 0 && cid >= 0 && cid < 254) {
                t.npc_model = static_cast<std::uint8_t>(cid + 1);
            }
        }
    }
    t.character_name = character_name(t.character_id, t.npc_model);
    t.room_name = t.active ? room_name(room.game, room.scenario_id, t.room_id) : std::string("Waiting Room");

    const std::int16_t std_max_hp = character_default_max_hp(t.character_id, room.game, room.hp_handicap);
    if (t.max_hp <= 0) {
        t.max_hp = std_max_hp;
    }
    // In File 2, if the very first full-health packet reflects a 0.8x / 0.5x / 0.3x handicap scale, lock max_hp to it.
    if (room.game == GameTitle::File2 && t.packets_decoded <= 2u && t.hp > 0 && (t.status_flags & 0x3Bu) == 0u) {
        for (std::uint8_t hc = 1u; hc <= 3u; ++hc) {
            const std::int16_t scaled = character_default_max_hp(t.character_id, GameTitle::File2, hc);
            if (t.hp == scaled) {
                room.hp_handicap = hc;
                t.max_hp = scaled;
                break;
            }
        }
    }
    if (t.hp > t.max_hp) {
        t.max_hp = t.hp;
    }

    // Status bitmask (person_fields.h: 0x1 bleed, 0x2 poison, 0x8|0x10 dying, 0x20 dead, 0x120 down [0x100|0x20])
    const bool has_down_bit = (t.status_flags & 0x100u) != 0u;
    t.bleeding = (t.status_flags & 0x001u) != 0u;
    t.poisoned = (t.status_flags & 0x002u) != 0u;
    t.dying = (t.status_flags & 0x018u) != 0u || has_down_bit;
    t.dead = (((t.status_flags & 0x020u) != 0u) && !has_down_bit) || (t.active && t.hp <= 0 && t.packets_decoded > 0);
    t.down = !t.dead && (has_down_bit || (t.status_flags & 0x018u) != 0u);
    if ((t.dead || t.zombified) && !member.death_latched) {
        member.death_latched = true;
        const std::uint64_t now_ms = steady_millis();
        const std::uint64_t base_ms = (room.match_started_ms > 0) ? room.match_started_ms : room.created_ms;
        member.died_elapsed_s = (base_ms > 0 && now_ms > base_ms) ? ((now_ms - base_ms) / 1000u) : 0u;
    }

    if (t.zombified) {
        t.condition = "Zombie";
    } else if (t.dead) {
        t.condition = "Dead";
    } else if (t.down) {
        t.condition = "Down";
    } else if (!t.active) {
        t.condition = "Standby";
    } else if (t.hp <= (t.max_hp / 4)) {
        t.condition = "Danger";
    } else if (t.hp <= (t.max_hp * 60) / 100) {
        t.condition = "Caution";
    } else {
        t.condition = "Fine";
    }

    // Virus gauge stage (classify_selected_actor_stat_percent: 0:<50%, 1:50-79%, 2:80-89%, 3:>=90%)
    switch (t.virus_stage) {
    case 0: t.virus_min_pct = 0; t.virus_max_pct = 49; break;
    case 1: t.virus_min_pct = 50; t.virus_max_pct = 79; break;
    case 2: t.virus_min_pct = 80; t.virus_max_pct = 89; break;
    default:
        t.virus_stage = 3;
        t.virus_min_pct = t.zombified ? 100 : 90;
        t.virus_max_pct = 100;
        break;
    }

    if (t.inventory_slots.size() != 4u) t.inventory_slots.assign(4u, 0u);
    if (t.pack_slots.size() != 4u) t.pack_slots.assign(4u, 0u);

    // Infer personal starting weapons when a personal extraItems slot is equipped (not in inventory_slots/pack_slots)
    // or when Mark spawns with his signature Handgun in slot 0 before any ground pickup.
    auto in_bag = [&](std::uint8_t s) {
        for (std::uint8_t v : t.inventory_slots) if (v == s) return true;
        for (std::uint8_t v : t.pack_slots) if (v == s) return true;
        return false;
    };
    if (t.hand_slot != 0u && t.hand_slot != 0xFFu && !room.item_slots[t.hand_slot].known_id && !in_bag(t.hand_slot)) {
        RoomItemSlotState& hs = room.item_slots[t.hand_slot];
        if (t.character_id == 0) {  // Kevin's .45 Auto (personal extraItems[0], 7 rounds)
            hs.known_id = true;
            hs.item_id = 0x190u;
            hs.count = static_cast<std::int16_t>(std::max<int>(0, 7 - hs.uses_observed));
            hs.owner_slot = member.slot_index;
        } else if (t.character_id == 4) {  // David's Folding Knife (personal extraItems)
            hs.known_id = true;
            hs.item_id = 0x197u;
            hs.count = 1;
            hs.owner_slot = member.slot_index;
        }
    }
    if (t.character_id == 1 && !member.had_ground_pickup && t.inventory_slots[0] != 0u &&
        !room.item_slots[t.inventory_slots[0]].known_id) {
        // Mark's Handgun spawns in his main inventory[0] with 15 rounds.
        RoomItemSlotState& ms = room.item_slots[t.inventory_slots[0]];
        ms.known_id = true;
        ms.item_id = 0x191u;
        ms.count = static_cast<std::int16_t>(std::max<int>(0, 15 - ms.uses_observed));
        ms.owner_slot = member.slot_index;
    }

    // Populate character-specific personal equipment metadata
    t.has_backpack = (t.character_id == 6 && t.npc_model == 0);
    for (std::uint8_t ps : t.pack_slots) {
        if (ps != 0u && ps != 0xFFu) t.has_backpack = true;
    }
    if (t.npc_model > 0) {
        t.personal_item_id = -1;
        t.personal_item_name = "NPC Loadout";
        t.personal_item_icon = "personal_npc";
        t.personal_item_note = "Custom Survivor";
    } else {
        switch (t.character_id) {
        case 0: {
            t.personal_item_id = 0x190;
            t.personal_item_name = "Kevin's .45 Auto";
            t.personal_item_icon = "personal_kevin";
            std::int16_t k_ammo = 7;
            for (std::size_t s = 1u; s < 256u; ++s) {
                if (room.item_slots[s].known_id && room.item_slots[s].item_id == 0x190u &&
                    room.item_slots[s].owner_slot == member.slot_index && room.item_slots[s].count >= 0) {
                    k_ammo = room.item_slots[s].count;
                    break;
                }
            }
            t.personal_item_note = std::to_string(k_ammo) + "/7 .45 ACP";
            break;
        }
        case 1:
            t.personal_item_id = 0x191;
            t.personal_item_name = "Mark's Handgun";
            t.personal_item_icon = "personal_mark";
            t.personal_item_note = "9mm Personal Sidearm";
            break;
        case 2:
            t.personal_item_id = 0x193;
            t.personal_item_name = "Jim's Coin";
            t.personal_item_icon = "personal_jim";
            t.personal_item_note = "Coin Toss (+15% Crit)";
            break;
        case 3:
            t.personal_item_id = 0x195;
            t.personal_item_name = "Medical Set";
            t.personal_item_icon = "personal_george";
            t.personal_item_note = "Compounds Herbs -> Pills";
            break;
        case 4:
            t.personal_item_id = 0x196;
            t.personal_item_name = "Tool Pouch";
            t.personal_item_icon = "personal_david";
            t.personal_item_note = "Knife · Wrench · Tape · Parts";
            break;
        case 5:
            t.personal_item_id = 0x19B;
            t.personal_item_name = "Picking Tool";
            t.personal_item_icon = "personal_alyssa";
            t.personal_item_note = "4 Lockpicks (I / S / W / P)";
            break;
        case 6:
            t.personal_item_id = 0x19C;
            t.personal_item_name = "Yoko's Knapsack";
            t.personal_item_icon = "personal_yoko";
            t.personal_item_note = "+4 Extra Backpack Slots";
            break;
        case 7:
            t.personal_item_id = 0x19D;
            t.personal_item_name = "Herb Case";
            t.personal_item_icon = "personal_cindy";
            t.personal_item_note = "Stores G/B/R/Mixed Herbs";
            break;
        default:
            t.personal_item_id = -1;
            t.personal_item_name = "None";
            t.personal_item_icon = "personal_none";
            t.personal_item_note.clear();
            break;
        }
    }

    // Build materialized 4-slot main inventory & 4-slot backpack arrays (no raw "Slot #N" clutter in visible labels!)
    auto make_slot_view = [&](std::uint8_t sidx, bool is_pack) -> InventorySlotTelemetry {
        InventorySlotTelemetry iv;
        iv.is_pack_slot = is_pack;
        if (sidx == 0u || sidx == 0xFFu) {
            iv.slot_index = 0u;
            iv.item_id = -1;
            iv.item_name.clear();
            iv.item_category = "empty";
            iv.count = -1;
            return iv;
        }
        const RoomItemSlotState& st = room.item_slots[sidx];
        iv.slot_index = sidx;
        iv.item_id = st.known_id ? static_cast<std::int32_t>(st.item_id) : -1;
        iv.item_name = st.known_id ? item_name(iv.item_id) : "Unknown Item";
        iv.item_category = st.known_id ? item_category(iv.item_id) : "unknown";
        iv.count = st.count;
        iv.uses_observed = st.uses_observed;
        iv.equipped = (t.hand_slot == sidx);
        return iv;
    };

    t.items.clear();
    t.items.reserve(4u);
    for (std::size_t i = 0; i < 4u; ++i) {
        t.items.push_back(make_slot_view(t.inventory_slots[i], false));
    }

    t.pack_items.clear();
    if (t.has_backpack) {
        t.pack_items.reserve(4u);
        for (std::size_t i = 0; i < 4u; ++i) {
            t.pack_items.push_back(make_slot_view(t.pack_slots[i], true));
        }
    }

    if (t.hand_slot != 0u && t.hand_slot != 0xFFu) {
        const RoomItemSlotState& hs = room.item_slots[t.hand_slot];
        t.equipped_item_id = hs.known_id ? static_cast<std::int32_t>(hs.item_id) : -1;
        t.equipped_weapon = hs.known_id ? item_name(t.equipped_item_id) : "Equipped Item";
        t.equipped_category = hs.known_id ? item_category(t.equipped_item_id) : "unknown";
        t.equipped_ammo = hs.count;
    } else {
        t.equipped_item_id = -1;
        t.equipped_weapon = "Unarmed";
        t.equipped_category = "unarmed";
        t.equipped_ammo = -1;
    }
}

void WorldState::decode_char_msg(GameRoom& room, std::uint8_t player_slot, std::span<const std::uint8_t> msg) {
    if (msg.size() < 4u || player_slot >= 4u) return;
    RoomMember* member = nullptr;
    for (auto& m : room.members) {
        if (m.slot_index == player_slot) {
            member = &m;
            break;
        }
    }
    if (!member) return;

    const std::uint8_t kind = msg[0];
    const std::uint8_t len = msg[1];
    if (len < 4u || msg.size() < len) return;

    LivePlayerTelemetry& t = member->telemetry;
    t.active = true;
    ++t.packets_decoded;
    member->last_telemetry_ms = steady_millis();
    if (t.inventory_slots.size() != 4u) t.inventory_slots.assign(4u, 0u);
    if (t.pack_slots.size() != 4u) t.pack_slots.assign(4u, 0u);

    const bool is_f2 = (room.game == GameTitle::File2);
    switch (kind) {
    case 1u: {
        // Full actor state snapshot:
        // - File 1 (0x0064C620, 0x2CB): f32 xyz (+0x08..+0x13), yaw (+0x14), hp (+0x16), status (+0x18),
        //   handItem (+0x1C), room (+0x24), virus_stage (+0x27).
        // - File 2 (0x0065D140, 0x2CB): s16 x (+0x08), s16 z (+0x0A), f32 y (+0x0C), yaw (+0x10), hp (+0x12),
        //   status (+0x14), room (+0x18), virus_stage (+0x19), handItem (+0x1A).
        if (!is_f2 && len >= 0x2Cu) {
            t.action = msg[0x04];
            t.pos_x = read_f32_le(&msg[0x08]);
            t.pos_y = read_f32_le(&msg[0x0C]);
            t.pos_z = read_f32_le(&msg[0x10]);
            t.yaw = read_i16_le(&msg[0x14]);
            t.hp = read_i16_le(&msg[0x16]);
            t.status_flags = read_u32_le(&msg[0x18]);
            t.hand_slot = msg[0x1C];
            t.room_id = msg[0x24];
            t.virus_stage = std::min<std::uint8_t>(msg[0x27], 3u);
        } else if (is_f2 && len >= 0x26u) {
            t.action = msg[0x04];
            t.pos_x = static_cast<float>(read_i16_le(&msg[0x08]));
            t.pos_z = static_cast<float>(read_i16_le(&msg[0x0A]));
            t.pos_y = read_f32_le(&msg[0x0C]);
            t.yaw = read_i16_le(&msg[0x10]);
            t.hp = read_i16_le(&msg[0x12]);
            t.status_flags = read_u32_le(&msg[0x14]);
            t.room_id = msg[0x18];
            t.virus_stage = std::min<std::uint8_t>(msg[0x19], 3u);
            t.hand_slot = msg[0x1A];
        }
        break;
    }
    case 2u: {
        // Compact movement + status + virus_stage update (F1: 0x18B, F2: 0x14B)
        if (!is_f2 && len >= 0x17u) {
            t.pos_x = read_f32_le(&msg[0x04]);
            t.pos_y = read_f32_le(&msg[0x08]);
            t.pos_z = read_f32_le(&msg[0x0C]);
            t.status_flags = read_u32_le(&msg[0x10]);
            t.yaw = read_i16_le(&msg[0x14]);
            t.virus_stage = std::min<std::uint8_t>(msg[0x16], 3u);
        } else if (is_f2 && len >= 0x13u) {
            t.status_flags = read_u32_le(&msg[0x04]);
            t.pos_x = static_cast<float>(read_i16_le(&msg[0x08]));
            t.pos_z = static_cast<float>(read_i16_le(&msg[0x0A]));
            t.pos_y = read_f32_le(&msg[0x0C]);
            t.yaw = read_i16_le(&msg[0x10]);
            t.virus_stage = std::min<std::uint8_t>(msg[0x12], 3u);
        }
        break;
    }
    case 5u: {
        // Damage / hit reaction state (F1: 0x34B, F2: 0x38B)
        if (!is_f2 && len >= 0x22u) {
            t.action = msg[0x04];
            t.pos_x = static_cast<float>(read_i16_le(&msg[0x08]));
            t.pos_y = static_cast<float>(read_i16_le(&msg[0x0A]));
            t.pos_z = static_cast<float>(read_i16_le(&msg[0x0C]));
            t.yaw = read_i16_le(&msg[0x0E]);
            t.hp = read_i16_le(&msg[0x10]);
            t.room_id = msg[0x12];
            t.status_flags = read_u32_le(&msg[0x14]);
            t.virus_stage = std::min<std::uint8_t>(msg[0x21], 3u);
        } else if (is_f2 && len >= 0x24u) {
            t.action = msg[0x04];
            t.pos_x = static_cast<float>(read_i16_le(&msg[0x08]));
            t.pos_z = static_cast<float>(read_i16_le(&msg[0x0A]));
            t.pos_y = read_f32_le(&msg[0x0C]);
            t.yaw = read_i16_le(&msg[0x10]);
            t.hp = read_i16_le(&msg[0x12]);
            t.status_flags = read_u32_le(&msg[0x14]);
            t.room_id = msg[0x18];
            t.virus_stage = std::min<std::uint8_t>(msg[0x23], 3u);
        }
        break;
    }
    case 6u: {
        // File 2 compact 8-byte hand-item update (+0x04 = handItem)
        if (is_f2 && len == 8u) {
            t.hand_slot = msg[0x04];
        }
        break;
    }
    case 10u: {
        // Combine / reload + 4 main inventory slots (+0x04..+0x05 combine pair, +0x06..+0x09 items[4])
        if (len >= 0x0Au) {
            const std::uint8_t ca = msg[0x04u];
            const std::uint8_t cb = msg[0x05u];
            const std::uint16_t pair_key = static_cast<std::uint16_t>((static_cast<std::uint16_t>(ca) << 8) | cb);
            if (ca != 0u && cb != 0u && ca != cb && pair_key != member->last_combine_pair) {
                member->last_combine_pair = pair_key;
                RoomItemSlotState& sa = room.item_slots[ca];
                RoomItemSlotState& sb = room.item_slots[cb];
                if (sa.known_id && sb.known_id) {
                    auto weapon_cap = [](std::uint16_t wid) -> std::int16_t {
                        switch (wid) {
                        case 0x00: case 0x01: case 0x02: case 0x05: case 0x191:
                        case 0xC8: case 0xC9: case 0xCA: case 0xD3: return 15;
                        case 0x08: case 0xD1: return 20;
                        case 0x190: case 0xD2: case 0x03: case 0xCB: case 0x0B: case 0x0C: return 7;
                        case 0x04: case 0xCC: case 0x0D: return 6;
                        case 0x07: case 0xCD: return 5;
                        case 0x0A: case 0xCE: case 0x0E: case 0xCF: return 30;
                        case 0x17: case 0x18: case 0x19: case 0x1B: return 12;
                        case 0x20: return 1;
                        default: return 0;
                        }
                    };
                    const std::int16_t cap = weapon_cap(sa.item_id);
                    if (cap > 0 && sb.count > 0) {
                        const std::int16_t cur = std::max<std::int16_t>(0, sa.count);
                        const std::int16_t add = std::min<std::int16_t>(static_cast<std::int16_t>(cap - cur), sb.count);
                        if (add > 0) {
                            sa.count = static_cast<std::int16_t>(cur + add);
                            sb.count = static_cast<std::int16_t>(sb.count - add);
                        }
                    } else if (sa.item_id == 0x12Cu && sb.item_id == 0x12Cu) {
                        sa.item_id = 0x12Fu; sa.count = 1; sb.count = 0;
                    } else if ((sa.item_id == 0x12Cu && sb.item_id == 0x12Eu) || (sa.item_id == 0x12Eu && sb.item_id == 0x12Cu)) {
                        sa.item_id = 0x131u; sa.count = 1; sb.count = 0;
                    } else if ((sa.item_id == 0x12Cu && sb.item_id == 0x12Du) || (sa.item_id == 0x12Du && sb.item_id == 0x12Cu)) {
                        sa.item_id = 0x132u; sa.count = 1; sb.count = 0;
                    } else if ((sa.item_id == 0x12Fu && sb.item_id == 0x12Cu) || (sa.item_id == 0x12Cu && sb.item_id == 0x12Fu)) {
                        sa.item_id = 0x130u; sa.count = 1; sb.count = 0;
                    } else if ((sa.item_id == 0x131u && sb.item_id == 0x12Du) || (sa.item_id == 0x132u && sb.item_id == 0x12Eu)) {
                        sa.item_id = 0x134u; sa.count = 1; sb.count = 0;
                    }
                }
            }
            for (std::size_t i = 0; i < 4u; ++i) t.inventory_slots[i] = msg[0x06u + i];
        }
        break;
    }
    case 11u: {
        // Zombified player transformation (len = 0x14)
        if (len >= 0x10u) {
            t.zombified = true;
            t.virus_stage = 3u;
        }
        break;
    }
    case 12u: {
        // 4 main inventory slots (+0x04..+0x07)
        if (len >= 8u) {
            for (std::size_t i = 0; i < 4u; ++i) t.inventory_slots[i] = msg[0x04u + i];
        }
        break;
    }
    case 14u: {
        // Status + HP delta (+0x04 u32 status, +0x08 s16 hp)
        if (len >= 0x0Au) {
            t.status_flags = read_u32_le(&msg[0x04]);
            t.hp = read_i16_le(&msg[0x08]);
        }
        break;
    }
    case 15u: {
        // 4 knapsack / special extraItems[1..4] slots (+0x04..+0x07)
        if (len >= 8u) {
            for (std::size_t i = 0; i < 4u; ++i) t.pack_slots[i] = msg[0x04u + i];
        }
        break;
    }
    default:
        break;
    }

    refresh_member_derived_telemetry(room, *member);
}

void WorldState::inspect_mcsls_inner_frame(GameRoom& room,
                                           std::uint8_t fallback_slot,
                                           std::span<const std::uint8_t> inner_mcsls_frame) {
    if (inner_mcsls_frame.size() < 2u) return;
    const std::uint16_t hdr_le = read_u16_le(inner_mcsls_frame.data());
    const std::uint8_t raw_slot = static_cast<std::uint8_t>((hdr_le >> 12) & 0x0Fu);
    const std::size_t app_len = hdr_le & 0x0FFFu;
    if (raw_slot == 0x0Fu || app_len == 0u || inner_mcsls_frame.size() < 2u + app_len) return;

    const std::uint8_t sender_slot = (raw_slot < 4u) ? raw_slot : (fallback_slot & 0x03u);
    ++room.mcsls_packets;

    const auto app = inner_mcsls_frame.subspan(2u, app_len);
    std::size_t off = 0;
    while (off + 12u <= app.size()) {
        const std::uint16_t chan = read_u16_le(&app[off]);
        const std::uint8_t total_len = app[off + 3u];
        if (chan == 0u || chan >= 10u || total_len < 12u) break;
        const std::size_t padded = (static_cast<std::size_t>(total_len) + 3u) & ~std::size_t(3u);
        if (off + total_len > app.size()) break;

        const std::uint16_t to_id = read_u16_le(&app[off + 8u]);
        const std::uint8_t flags_cid = app[off + 11u];
        const std::span<const std::uint8_t> msg(&app[off + 12u], total_len - 12u);

        auto find_member_slot = [&](std::uint8_t s) -> RoomMember* {
            for (auto& m : room.members) {
                if (m.slot_index == s) return &m;
            }
            return nullptr;
        };

        if ((flags_cid & 0x80u) != 0u) {
            // Control-list packet (aq09.c -> sync_host_sub): msg[3] is sync_host_sub's d[0x0B].
            const std::uint8_t pslot = (to_id >= 1u && to_id <= 4u) ? static_cast<std::uint8_t>(to_id - 1u) : sender_slot;
            if (msg.size() >= 8u && msg[3] == 0u && msg[0] == 1u) {
                // ItemMsg kind 1: player requests to pick up ground ItemSlot msg[4] in room msg[5]
                const std::uint8_t item_slot = msg[4];
                const std::uint8_t in_room = msg[5];
                if (item_slot != 0u) {
                    room.item_slots[item_slot].owner_slot = pslot;
                }
                if (RoomMember* m = find_member_slot(pslot)) {
                    m->had_ground_pickup = true;
                    m->telemetry.active = true;
                    m->telemetry.room_id = in_room;
                    m->last_telemetry_ms = steady_millis();
                    refresh_member_derived_telemetry(room, *m);
                }
            } else if (msg.size() >= 11u && msg[3] == 4u && msg[4] == 2u) {
                // Host room-owner table delta (emit_changed_room_owner_rows): [room_id, p0, p1, p2, p3] * count
                const std::size_t mlen = std::min<std::size_t>(msg[1], msg.size());
                for (std::size_t p = 6u; p + 5u <= mlen; p += 5u) {
                    const std::uint8_t rid = msg[p];
                    for (std::size_t k = 1u; k <= 4u; ++k) {
                        const std::uint8_t pl = msg[p + k];
                        if (pl < 4u) {
                            if (RoomMember* m = find_member_slot(pl)) {
                                m->telemetry.room_id = rid;
                            }
                        }
                    }
                }
            }
        } else if (chan >= 1u && chan <= 4u) {
            const std::uint8_t pslot = static_cast<std::uint8_t>(chan - 1u);
            if (msg.size() >= 4u && msg[0] == 0u) {
                // Coalesced bundle of 4-byte-aligned CharMsg entries (flush_peer_message_accumulators)
                const std::size_t bundle_end = std::min<std::size_t>(msg[1], msg.size());
                std::size_t sub = 4u;
                while (sub + 4u <= bundle_end) {
                    const std::uint8_t slen = msg[sub + 1u];
                    if (slen < 4u || sub + slen > bundle_end) break;
                    decode_char_msg(room, pslot, msg.subspan(sub, slen));
                    sub += (static_cast<std::size_t>(slen) + 3u) & ~std::size_t(3u);
                }
            } else if (msg.size() >= 4u) {
                decode_char_msg(room, pslot, msg);
            }
        } else if (chan == 5u) {
            // Net_RecvFlagMsg: type 9 = ItemSlot operation (op 0 = UseOne, 1/2/4 = consume/destroy, 3 = drop)
            if (msg.size() >= 8u && msg[0] == 9u) {
                const std::uint16_t slot = read_u16_le(&msg[4]);
                const std::uint8_t who = msg[6];
                const std::uint8_t op = msg[7];
                if (slot > 0u && slot < 256u) {
                    RoomItemSlotState& st = room.item_slots[slot];
                    if (op == 0u) {
                        ++st.uses_observed;
                        if (st.count > 0) --st.count;
                    } else if (op == 1u || op == 2u || op == 4u) {
                        if (st.count > 0) st.count = 0;
                        if (op == 2u || op == 4u) st.owner_slot = 0xFFu;
                    } else if (op == 3u) {
                        st.owner_slot = 0xFFu;
                    }
                    if (who < 4u) {
                        if (RoomMember* m = find_member_slot(who)) {
                            refresh_member_derived_telemetry(room, *m);
                        }
                    } else {
                        for (auto& m : room.members) refresh_member_derived_telemetry(room, m);
                    }
                }
            }
        } else if (chan == 6u) {
            // Scenario setup & lifecycle: msg 0 = RNG seed (seeds Item_LoadPlacesOnline!), msg 1 = character/costume/NPC
            if (msg.size() >= 8u && msg[0] == 0u) {
                const std::uint16_t new_seed = read_u16_le(&msg[6]);
                if (!room.online_items_seeded || room.rng_seed != new_seed) {
                    room.rng_seed = new_seed;
                    const std::size_t n = populate_online_scenario_items(
                        room.game, room.scenario_id, room.difficulty, new_seed, room.item_slots);
                    if (n > 0u) room.online_items_seeded = true;
                    for (auto& m : room.members) refresh_member_derived_telemetry(room, m);
                }
            } else if (msg.size() >= 8u && msg[0] == 1u) {
                const std::uint8_t pslot = msg[4];
                const std::uint8_t char_id = msg[5];
                const std::uint8_t costume = msg[6];
                const std::uint8_t npc_mdl = msg[7];
                if (pslot < 4u) {
                    if (RoomMember* m = find_member_slot(pslot)) {
                        LivePlayerTelemetry& t = m->telemetry;
                        t.active = true;
                        ++t.packets_decoded;
                        m->last_telemetry_ms = steady_millis();
                        if (char_id < 8u) t.character_id = static_cast<std::int16_t>(char_id);
                        t.costume = costume;
                        t.npc_model = npc_mdl;
                        t.max_hp = character_default_max_hp(t.character_id, room.game, room.hp_handicap);
                        if (t.hp <= 0) t.hp = t.max_hp;
                        refresh_member_derived_telemetry(room, *m);
                    }
                }
            }
        } else if (chan == 7u) {
            // Room transition & direct position messages
            if (msg.size() >= 0x16u && msg[0] == 2u) {
                const std::int16_t pslot = read_i16_le(&msg[0x14]);
                if (pslot >= 0 && pslot < 4) {
                    if (RoomMember* m = find_member_slot(static_cast<std::uint8_t>(pslot))) {
                        m->telemetry.active = true;
                        ++m->telemetry.packets_decoded;
                        m->telemetry.pos_x = read_f32_le(&msg[0x04]);
                        m->telemetry.pos_y = read_f32_le(&msg[0x08]);
                        m->telemetry.pos_z = read_f32_le(&msg[0x0C]);
                        m->telemetry.yaw = read_i16_le(&msg[0x10]);
                        m->last_telemetry_ms = steady_millis();
                        refresh_member_derived_telemetry(room, *m);
                    }
                }
            } else if (msg.size() >= 8u && msg[0] == 4u && msg[4] == 0u) {
                const std::uint8_t pslot = msg[5];
                const std::uint8_t rid = msg[6];
                if (pslot < 4u) {
                    if (RoomMember* m = find_member_slot(pslot)) {
                        m->telemetry.active = true;
                        ++m->telemetry.packets_decoded;
                        m->telemetry.room_id = rid;
                        m->last_telemetry_ms = steady_millis();
                        refresh_member_derived_telemetry(room, *m);
                    }
                }
            }
        }

        if (padded == 0u || off + padded < off) break;
        off += padded;
    }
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

    // Passively decode live NETAQ telemetry without mutating inner_mcsls_frame.
    inspect_mcsls_inner_frame(*room, sender_slot, inner_mcsls_frame);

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

    // Check whether any SNAP UDP peers exist in this room.
    bool any_snap = false;
    for (const auto& peer : room->members) {
        if (peer.user_id != sender_user_id && peer.transport == TransportKind::SnapUdp) {
            any_snap = true;
            break;
        }
    }

    // 2. Synthesize JP session barrier / ping replies on behalf of SNAP peers so JP mcsls enters MCSLS_ST_GAME cleanly.
    if (any_snap && tag == 0x90u && jp_outer_frame.size() >= 3 && sinks_.send_jp_tcp && sender_member->relay_conn_id != 0) {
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
    if (any_snap && tag == 0x20u && jp_outer_frame.size() >= 7 && sinks_.send_jp_tcp && sender_member->relay_conn_id != 0) {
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

    // 3. Bridge JP keepalive (0xF0) & app-data (0x40/0x50/0x70/0x80) to SNAP UDP peers + passive telemetry decoder.
    if (tag == 0xF0u) {
        if (any_snap && sinks_.send_snap_udp) {
            std::uint8_t ka[2];
            write_u16_le(ka, static_cast<std::uint16_t>((sender_slot & 0x0Fu) << 12));
            for (const auto& peer : room->members) {
                if (peer.user_id != sender_user_id && peer.transport == TransportKind::SnapUdp && peer.transport_conn_id != 0) {
                    sinks_.send_snap_udp(peer.transport_conn_id, sender_user_id, false, ka);
                }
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

        if (complete.size() >= 2) {
            inspect_mcsls_inner_frame(*room, sender_slot, complete);
            if (any_snap && sinks_.send_snap_udp) {
                for (const auto& peer : room->members) {
                    if (peer.user_id != sender_user_id && peer.transport == TransportKind::SnapUdp &&
                        peer.transport_conn_id != 0) {
                        sinks_.send_snap_udp(peer.transport_conn_id, sender_user_id, true, complete);
                    }
                }
            }
        }
    }
}

}  // namespace umbrellanet
