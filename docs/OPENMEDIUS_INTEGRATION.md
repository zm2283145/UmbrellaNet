# OpenMedius Integration & PCSX2 Deployment Guide

`UmbrellaNet` (`GPL-3.0`) is designed to run either as a standalone daemon (`umbrellanet_server`) or embedded inside `OpenMedius` (`D:\Claude\OpenMedius`) hosting the **`reobf1`** (*Resident Evil Outbreak*) and **`reobf2`** (*Resident Evil Outbreak File #2*) game modules.

## 1. Port & Firewall Matrix

Open the following ports on the host running `OpenMedius` or `umbrellanet_server`:

| Port | Proto | Service | Titles / Regions |
|---|---|---|---|
| `80` (configurable, e.g. `8080`) | TCP | `regweb` mini-browser (`/reweb/index.jsp`) + JP KDDI `CRS-*.jsp` (`/00000002/`, `/00000010/`) + `/api/status` | US, PAL, JP (F1 & F2) |
| `10127` | TCP | `app01.reo.capcom.sf.yav4.com` pre-lobby gate (`TOP_INFOR.HTM`, EULA, F2 `PlazaTable`) | US & PAL (F1 & F2) |
| `9090` | UDP | `snap01` `kkClient Ver 2.1` Auth, Lobby, Room & in-game `mcsls` RUDP/UDP relay | US & PAL (F1 & F2) |
| `8300` | TCP | JP `cnLBS` Lobby Server (File 1) | JP (`SLPM-65428`) |
| `8690` | TCP | JP `GSLOGIN` + `mcsls` Game Relay (File 1) | JP (`SLPM-65428`) |
| `8200` | TCP | JP `cnLBS` Lobby Server (File 2) | JP (`SLPM-65692`) |
| `8590` | TCP | JP `GSLOGIN` + `mcsls` Game Relay (File 2) | JP (`SLPM-65692`) |
| `53` *(optional)* | UDP | Built-in DNS responder (or handled by OpenMedius's `DnsResponder`) | All PS2 / PCSX2 clients |

## 2. CMake Wiring in `OpenMedius`

Add `UmbrellaNet` as a subdirectory (sibling checkout `../UmbrellaNet` or submodule) in `D:\Claude\OpenMedius\CMakeLists.txt` and link `umbrellanet` into `omega_online`:

```cmake
set(UMBRELLANET_BUILD_STANDALONE OFF CACHE BOOL "" FORCE)
set(UMBRELLANET_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../UmbrellaNet" "${CMAKE_CURRENT_BINARY_DIR}/umbrellanet")

target_link_libraries(omega_online PUBLIC umbrellanet)
```

`umbrellanet` uses C++20 with zero external dependencies (`ws2_32` on Windows, `Threads::Threads` on POSIX), matching `OpenMedius`'s exact toolchain flags.

## 3. Registering `reobf1` and `reobf2` in `OpenMedius`

Include `<umbrellanet/openmedius_adapter.hpp>` in `src/games/game_modules_registry.hpp`:

```cpp
#pragma once
#include "sfos/sfos_module.hpp"
#include "sfdm/sfdm_module.hpp"
#include "socom2/socom2_module.hpp"
#include "killzone/killzone_module.hpp"
#include "tmho/tmho_module.hpp"
#include "rcuya/rcuya_module.hpp"
#include <umbrellanet/openmedius_adapter.hpp>

namespace omega::online::games {

inline std::vector<ServerConfig::GameModuleConfig> builtin_game_modules() {
    return {
        make_sfos_module(),
        make_sfdm_module(),
        make_socom2_module(),
        make_killzone_module(),
        make_tmho_module(),
        make_rcuya_module(),
        umbrellanet::openmedius::make_reobf1_module<ServerConfig::GameModuleConfig>(),
        umbrellanet::openmedius::make_reobf2_module<ServerConfig::GameModuleConfig>(),
    };
}

}  // namespace omega::online::games
```

### Default Discord Cards (`online_server.cpp`)
Inside `ServerConfig::default_module_discord_card_config(std::string_view game_id)`:

```cpp
if (game_id == "reobf1" || game_id == "reobf2") {
    return umbrellanet::openmedius::make_discord_card<ServerConfig::DiscordCardConfig>(game_id);
}
```

## 4. Embedding the Runtime & DNS in `omega_server_main.cpp`

Follow the exact same pattern `omega_server_main.cpp` uses for `UyaDmeServer`:

```cpp
#include <umbrellanet/openmedius_adapter.hpp>

// 1. Construct from OpenMedius public_ip / bind_ip and module configs:
umbrellanet::ServerOptions unet_opts;
unet_opts.bind_ip = first_bind;          // e.g. "0.0.0.0"
unet_opts.public_ip = cfg.public_ip;     // advertised in SNAP cmd 0x2D & JP GSINFO 0x6916
unet_opts.http_port = 80;                // or 8080 if OpenMedius web portal uses 80
unet_opts.auto_register_on_login = true; // frictionless PCSX2 first-time login

umbrellanet::openmedius::EmbeddedHost outbreak_host(unet_opts, log);
outbreak_host.sync_from_modules(cfg.game_modules);

std::string unet_err;
if (!outbreak_host.start(&unet_err)) {
    log("UmbrellaNet start failed: " + unet_err);
}

// 2. Register SNAP + KDDI domains in OpenMedius's DnsResponder (when dns_port is active):
if (public_ipv4) {
    umbrellanet::openmedius::register_dns_hosts(dns_responder, *public_ipv4);
}

// 3. Inside the main server loop (alongside `if (uya_dme) uya_dme->poll(0);`):
outbreak_host.poll(0);

// 4. Query live counts/sessions + in-game NETAQ telemetry for online_web_players / online_web_admin:
const auto snap = outbreak_host.snapshot();
// snap.reobf1.online_players, snap.reobf1.active_matches,
// snap.reobf2.online_players, snap.reobf2.active_matches
// Every RoomMemberSummary & PlayerSessionView also exposes `.telemetry` (LivePlayerTelemetry):
//   character_name, room_id, room_name ("J's BAR", "Main Hall", etc.), pos_x/y/z,
//   hp/max_hp (scaled per character & File 2 D_00728450 handicap), condition, bleeding, poisoned,
//   virus_stage / virus_min_pct..virus_max_pct, equipped_weapon, equipped_category, equipped_ammo,
//   personal_item_id/name/icon/note, has_backpack, items[4] (with item_category), pack_items[4]
// Every RoomSummaryView also exposes:
//   wait_limit_s, match_elapsed_s, launched_players, departed_members[] (depart_reason: "disconnected"|"quit_downed"|"died")
```

Alternatively, `outbreak_host.start_background(&unet_err)` runs its own background poll loop and stops cleanly in `stop()` / destructor.

### Public Live Status Monitor (`/players`) & Standalone Admin Console (`/admin`)
- **`GET /players` (public, no token required)**: PS2 Outbreak CRT Status Monitor featuring animated green ECG heartbeat + sweeping green CRT scanner bars (`IN LOBBY`, `OPEN GAMES`, `IN PROGRESS`), `Horizontal`/`Vertical` and `File #1 and File #2 side by side` toggles, amber state-change card highlights, `STARTS IN` countdowns & `PLAYING` elapsed clocks, custom inline SVG vector survivor portraits & item/personal/backpack artwork, and `Died` / `Quit while downed` / `Disconnected` slot retention.
- **`GET /admin` (optional `--admin-token <secret>`)**: Full moderation console reusing the same custom vector survivor cards plus kick, force-close room, account create/reset/ban/unban/delete, live `TOP_INFOR.HTM` MOTD editor, and `DATABASE.HTM` ranking management.

## 5. DNS Hostnames Required for PS2 / PCSX2

`umbrellanet::openmedius::kRequiredDnsHostnames` (and standalone `--dns-port 53`) resolves all Outbreak hostnames to `public_ip`:

- `app01.reo.capcom.sf.yav4.com` — US/PAL File 1 & File 2 TCP `:10127` pre-lobby gate
- `snap01.reo.capcom.sf.yav4.com` — US File 1 (`SLUS_207.65`) UDP `:9090` SNAP server
- `snap01.capcom.client.sf.yav4.com` — US File 2 (`SLUS_209.84`) & PAL File 2 (`SLES_533.19`) UDP `:9090` SNAP server
- `regweb.reo.capcom.sf.yav4.com` — US/PAL in-game account registration mini-browser (`TCP :80`)
- `www01.kddi-mmbb.jp` and `kddi-mmbb.jp` — JP File 1 & File 2 portal

If using `OpenMedius`'s config file directly, you can also append them to `dns_names=`:
```ini
dns_names=app01.reo.capcom.sf.yav4.com,snap01.reo.capcom.sf.yav4.com,snap01.capcom.client.sf.yav4.com,regweb.reo.capcom.sf.yav4.com,www01.kddi-mmbb.jp,kddi-mmbb.jp
```

## 6. Live Testing with PCSX2 (`SLUS_207.65` & `SLUS_209.84`)

1. **PCSX2 Network & HDD Settings**:
   - Enable **Ethernet** (`Settings -> Network & HDD -> Enable Ethernet`).
   - **Device Type**:
     - *Sockets* mode works on a single PC if PCSX2's Primary DNS is pointed at your server IP (note: Sockets mode intercepts DNS via OS resolver unless PCSX2's internal DNS/hosts override or TAP/PCAP adapter is used; **PCAP Switched / Bridge** or **TAP** with PS2 manual DNS pointed at `<server_ip>` is recommended so UDP source ports and custom DNS behave identically to hardware).
2. **DNAS Bypass / Replacement**:
   - Retail `SLUS_207.65` and `SLUS_209.84` run Sony DNAS (`gate1.us.dnas.playstation.org:443`) before connecting to `app01.reo.capcom.sf.yav4.com:10127`.
   - Either point `dns_dnas_ip=` (in `OpenMedius` or `umbrellanet_server --dnas-ip <ip>`) to your existing DNAS replacement instance (the same one `OpenMedius` already uses for PS2 titles), **or** enable a standard PCSX2 DNAS-skip `.pnach` cheat when testing locally.
3. **In-Game Network Setup & Login**:
   - Create a PS2 Network Configuration inside Outbreak's `Network Play -> Network Configuration` menu (DHCP IP, Primary DNS = `<OpenMedius_IP>`).
   - Enter any username and password (`1`–`14` ASCII characters) on the login screen (or register first in the `Account Registration` mini-browser). With `auto_register_on_login = true` (default), `UmbrellaNet` automatically provisions new accounts on first SNAP login and verifies the password on subsequent logins.
   - Select **Scenario Mode (`DOWN TOWN`)** or **Free Mode (`UP TOWN`)** in File 1 (or any of the 10 Plazas in File 2), enter an Area, create or join a Room, and launch a match. Every `app01` and `SNAP` opcode is logged with hex summaries when `--verbose` / `verbose_wire_log = true` is enabled.
