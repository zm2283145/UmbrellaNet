# UmbrellaNet

Clean-room C++20 server suite (`GPL-3.0`) for **Resident Evil Outbreak** (`reobf1`) and **Resident Evil Outbreak File #2** (`reobf2`) across **NTSC-U/C**, **PAL**, and **NTSC-J** PlayStation 2 / PCSX2 clients.

`UmbrellaNet` runs in two modes from the same static library (`umbrellanet`):
1. **Standalone server (`umbrellanet_server`)** — self-contained CLI server with optional UDP DNS responder (`:53`) and JSON status endpoint (`/api/status`).
2. **Embedded `OpenMedius` game modules (`reobf1` & `reobf2`)** — zero-dependency header + library adapter (`include/umbrellanet/openmedius_adapter.hpp`) matching `omega::online::ServerConfig::GameModuleConfig`, `DiscordCardConfig`, `DnsResponder`, and `omega_server`'s non-blocking `poll()` lifecycle.

## Supported Discs & Stacks

| Game ID | Region | Serial | Stack | Entry -> Lobby -> Game |
|---|---|---|---|---|
| `reobf1` | NTSC-U/C | `SLUS-20765` (v1.01 & v2.00) | Capcom `app01` + Sega/Nokia SNAP (`kkClient 2.1`) | `app01:10127` (TCP) -> `snap01:9090` (UDP) -> SNAP `cmd 0x0F` `mcsls` |
| `reobf1` | NTSC-J | `SLPM-65428` (v1.00 / v1.01) | KDDI MMBB `CRS` + Capcom `cnLBS` | `CRS` (`:80`) -> `cnLBS:8300` (TCP) -> `GSLOGIN:8690` (TCP) |
| `reobf2` | NTSC-U/C | `SLUS-20984` | Capcom `app01` + Sega/Nokia SNAP (`kkClient 2.1`) | `app01:10127` (TCP) -> `snap01:9090` (UDP) -> SNAP `cmd 0x0F` `mcsls` |
| `reobf2` | PAL | `SLES-53319` | Capcom `app01` + Sega/Nokia SNAP (`kkClient 2.1`) | `app01:10127` (TCP) -> `snap01:9090` (UDP) -> SNAP `cmd 0x0F` `mcsls` |
| `reobf2` | NTSC-J | `SLPM-65692` | KDDI MMBB `CRS` + Capcom `cnLBS` | `CRS` (`:80`) -> `cnLBS:8200` (TCP) -> `GSLOGIN:8590` (TCP) |

## Build & Test

Requires a C++20 compiler and CMake 3.20+ (MSVC 2022+, Clang, or GCC; links only `ws2_32` on Windows or `Threads::Threads` on Linux/macOS):

```powershell
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build --output-on-failure -C Release
```

## Running Standalone

```powershell
.\build\umbrellanet_server.exe --public-ip 192.168.1.50 --http-port 80 --dns-port 53 --dnas-ip 192.168.1.51 --verbose
```

Key CLI flags:
- `--bind <ip>`: local bind IPv4 (default `0.0.0.0`)
- `--public-ip <ip>`: IPv4 advertised to PS2 clients in DNS, SNAP auth tickets (`cmd 0x2D`), and JP `GSINFO` (`0x6916`)
- `--http-port <port>`: HTTP listener for `regweb`, JP `CRS-*.jsp`, and `/api/status` (default `8080`, use `80` for unpatched PS2 HTTP)
- `--app01-port <port>`: US/PAL pre-lobby TCP gate (default `10127`)
- `--snap-port <port>`: US/PAL SNAP UDP auth, lobby, room & `mcsls` relay (default `9090`)
- `--f1-lbs-port <port>` / `--f1-gs-port <port>`: JP File 1 TCP lobby & game relay (`8300` / `8690`)
- `--f2-lbs-port <port>` / `--f2-gs-port <port>`: JP File 2 TCP lobby & game relay (`8200` / `8590`)
- `--dns-port <port>`: optional built-in UDP DNS responder (`0` = disabled; `53` = standard PS2 DNS)
- `--dnas-ip <ip>`: IPv4 returned for `gate1.*.dnas.playstation.org` when `--dns-port` is enabled
- `--verbose`: structured opcode + hex wire diagnostics for live PCSX2 testing

## Documentation

- [US & PAL SNAP / `app01` Wire Protocol](docs/PROTOCOL_US_SNAP.md)
- [JP KDDI `CRS` / `cnLBS` / `GSLOGIN` Wire Protocol](docs/PROTOCOL_JP.md)
- [OpenMedius Integration & PCSX2 Testing Guide](docs/OPENMEDIUS_INTEGRATION.md)

## License

GNU General Public License v3.0 (`GPL-3.0-only` / `GPL-3.0-or-later` compatible with `OpenMedius`). See [LICENSE](LICENSE).
