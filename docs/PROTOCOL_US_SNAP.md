# US & PAL Sega/Nokia SNAP & `app01` Wire Protocol (`SLUS_207.65`, `SLUS_209.84`, `SLES_533.19`)

Instruction-verified specification disassembled from retail PS2 binaries (`main` ELF + unpacked `MWo3` `BIN/3.DAT` `netwk` and `BIN/5.DAT`/`6.DAT` `nethttp`).

## 1. Key Disassembly Findings

Static analysis of the MIPS R5900 code establishes three critical facts required for live PCSX2 interoperability:

1. **`app01.reo.capcom.sf.yav4.com:10127` (`0x278F`) is a pre-lobby TCP configuration gate, not a UDP game relay.**
   Opened via `SNAVETCP.IRX` `SOCK_STREAM` immediately after DNAS, `:10127` exchanges 8-byte big-endian frames with `"MINAMIOH"` stream-XOR blobs to check live patches, fetch `TOP_INFOR.HTM` and EULA pages, optionally override `regweb`/`snap01` endpoints, and download File 2's dynamic `PlazaTable` before SNAP starts.
2. **`snap01` listens on UDP port `9090` (`0x2382`), not port `100`.**
   The constant `100` (`0x64`) passed to `kkLogin` is the 32-bit SNAP Vendor/Operator ID. Inside `kkLogin` (`0x001E0DE4` in `SLUS_207.65` v1.01, `0x001E16F4` in v2.00, `0x00166C8C` in `SLUS_209.84`, `0x001DB8C4` in `SLES_533.19`), the destination port is `0x2382` (`9090`) over `SOCK_DGRAM`.
3. **In-game `mcsls` runs directly over SNAP UDP (`cmd 0x0F`) on the existing room session.**
   `CnInetMcsInitialize` hooks SNAP callbacks `0x12` (reliable `0xA000`) and `0x14` (unreliable `0x2000`) on the active `kkClient` socket and sends inner `mcsls` records (`[u16_le ((slot << 12) | len)][AQ_bytes]`) that are byte-for-byte identical to the inner `mcsls` queue of the Japanese releases.

## 2. Regional & Disc Revision Matrix

| Parameter | US File 1 v1.01 (`SLUS_207.65`) | US File 1 v2.00 (`SLUS_207.65`) | US File 2 (`SLUS_209.84`) | PAL File 2 (`SLES_533.19`) |
|---|---|---|---|---|
| SNAP SDK | `kkClient Ver 2.1 Build:Dec  3 2003 09:33:25` | Identical (`0` opcode diffs in `kkClient`/`app01`) | Identical | Identical |
| Pre-lobby TCP gate | `app01.reo.capcom.sf.yav4.com:10127` | `app01.reo.capcom.sf.yav4.com:10127` | `app01.reo.capcom.sf.yav4.com:10127` | `app01.reo.capcom.sf.yav4.com:10127` |
| `app01` app / ver | `"BIO-VOL1"` / `"1000"` (`game_no=1`) | `"BIO-V1-2"` / `"1000"` (`game_no=1`) | `"BIO-VOL2"` / `"1000"` (`game_no=4`) | `"BIO-VOL2"` / `"1000"` (`game_no=4`) |
| Notice path | `"01/TOP_INFOR.HTM"` | `"01/TOP_INFOR.HTM"` | `"04/TOP_INFOR.HTM"` | `"06/%02d/TOP_INFOR.HTM"` (`00..04`) |
| Mini-browser URL | `http://regweb.reo.capcom.sf.yav4.com/reweb/index.jsp` | Same | Same | Same |
| SNAP auth host | `snap01.reo.capcom.sf.yav4.com` | `snap01.reo.capcom.sf.yav4.com` | `snap01.capcom.client.sf.yav4.com` | `snap01.capcom.client.sf.yav4.com` |
| SNAP UDP port | `9090` (`0x2382`) | `9090` (`0x2382`) | `9090` (`0x2382`) | `9090` (`0x2382`) |
| SNAP auth realm | `"%s@cei-auth"` | `"%s@cei-auth"` | `"%s@cei-auth"` | `"%s@cee-auth"` |
| SNAP SKU / `app_id` | `0x0000CAE0` (`51936`) / `0xF7E00001` | `0x0000CAE0` (`51936`) / `0xF7E00001` | `0x0000CA19` (`51737`) | `0x0000CAF3` (`51955`) |
| SNAP Vendor ID | `100` (`0x64`) | `100` (`0x64`) | `100` (`0x64`) | `100` (`0x64`) |

## 3. `regweb` Account Mini-Browser (`TCP :80`)

`http://regweb.reo.capcom.sf.yav4.com/reweb/index.jsp` is opened when the user selects Account Registration or Edit Account (or before SNAP login when no User ID is saved at `0x0038D800` in File 1 / File 2 Memory Card data, which greys out the **"Go Online"** button at `0x00607FE4..0x00607FF4`).
- Supports HTTP/1.0 `GET` and `POST` (`application/x-www-form-urlencoded`) and uppercase HTML 3.2 forms (`<FORM METHOD="POST" ACTION="/reweb/register">`, `<INPUT TYPE="TEXT|PASSWORD|SUBMIT">`, `<!--INPUT-ID-->`, `<!--INPUT-PWD-->`, `<!--<GAME-STYLE>"BACK=ON:AMUSA_MENU_BACK"</GAME-STYLE>-->`).
- Note: Capcom's `<META HTTP-EQUIV="REFRESH">` parser (`tagAct_303`/`tagAct_304`) reads `CONTENT="0"` and `URL="..."` as separate attributes rather than `CONTENT="0;URL=..."`, and `lbs://` links do **not** populate the US/PAL SNAP credential buffer (`0x008A6540` in F1 / `0x008A6950` in F2).
- **Verified US & PAL Credential Capture & Exit Sequence (`SLUS_207.65` `0x005ACE5C`, `0x005AD0EC..0x005AD154`, `0x00597024..0x00597124`; `SLUS_209.84` `0x005C726C..0x005C72D4`; `SLES_533.19` `0x005E7514..0x005E7564`)**:
  1. Emit **`<!--AM-USA-COMP-SIGNUP-->`** first so `Html_Comment` sets `gHtml->pageKind = 37` (`0x25`) on `HTML_PASS_DRAW` without opening the JP MMBB modal.
  2. Emit **`<!--INPUT-IDS-->{username}<!--INPUT-IDE-->`**: at `<!--INPUT-IDS-->`, `gHtml->cur` points to `"INPUT-IDS-->..."`; `Html_Comment` computes `s1 = gHtml->cur + gPageCommentKeywords[INPUT_IDS].size (10) + 2 = gHtml->cur + 12` (skipping the exact 12 bytes `"INPUT-IDS-->"`), finds `end = strstr(gHtml->cur, "<!--INPUT-IDE-->")`, copies `min(end - s1, 15)` bytes, and calls `Form_SetLoginId` (`0x0059FB00` F1 / `0x005B9F70` F2) to populate `0x008A6540` / `0x008A6950`.
  3. Render `<A HREF="AMUSA_GAME_BACK">Continue to Login</A>` and `<A HREF="AMUSA_MENU_BACK">Return to Menu</A>`:
     - `AMUSA_GAME_BACK` sets browser `exit_code` (`0x0067DA98`) `= 2` and closes the browser; `0x00608488..0x006086CC` sees `0x008A6540[0] != '\0'` and `exit_code == 2`, copies the ID into `0x0038D800` and `0x008A64F0`, saves to Memory Card, **enables "Go Online"**, and returns directly to the SNAP login prompt.
     - `AMUSA_MENU_BACK` sets `exit_code = 1` and returns cleanly to the Network Menu.

## 4. `app01.reo.capcom.sf.yav4.com:10127` Pre-Lobby TCP Gate

### 8-Byte Frame Header & `"MINAMIOH"` Blob Encoding
```text
Offset  Size  Type     Field        Description
0x00    2     u16_be   body_len     Payload byte length after this 8-byte header
0x02    1     u8       pkt_type     0x01 = Request, 0x02 = Reply (echoes seq), 0x10 = Server Push
0x03    1     u8       major        Command group (0x10, 0x60, 0x61, 0x62, 0x64, 0x65)
0x04    1     u8       minor        Subcommand
0x05    1     u8       seq          Sequence number (used in blob cipher/checksum)
0x06    1     s8       status       0x00 = OK, 0xFF (-1) = Error
0x07    1     u8       magic        Always 0xFF
```

Each encrypted string/data `blob` inside `body` has layout `[u16_be (N + 2)][u16_be csum15][u8 cipher[N]]`:
- `K = "MINAMIOH"` (Base64 `"TUlOQU1JT0g="`), `salt16` = `u16` from `(0x10, 0x02)` (`0` prior to `(0x10, 0x02)`), `seq` = byte `0x05` of the containing packet.
- `csum15 = (sum(plain[0..N-1]) + seq * 0x101) & 0x7FFF`.
- `cipher[i] = plain[i] ^ K[i & 7] ^ ((salt16 + seq + i) & 0xFF)`.

### Session State Machine (Server Speaks First!)
1. **Handshake (both F1 & F2)**:
   - Server -> Client: `(0x10, 0x01)` `pkt_type=0x01, seq=1, len=0` -> Client replies `pkt_type=0x02, seq=1, len=0`.
   - Server -> Client: `(0x10, 0x02)` `pkt_type=0x01, seq=2, len=2` `[u16_be salt]` -> Client stores `salt` and replies `pkt_type=0x02, seq=2` with `[blob(serial)][u8 game_no][u8 1][blob("1000")][u8 dnas_id[4]]`.
   - Server Push: `(0x60, 0x01)` `pkt_type=0x10, seq=3, len=1` `[0x00]` (`patch_needed = 0`).
2. **File 1 (`game_no == 1`) Client Queries**:
   - *(Optional before `0x60,0x01`)* Server Push `(0x61, 0x10)`: `[u16_be snap_port][blob(regweb_url)][blob(snap_host)]`.
   - `(0x61, 0x01)` `[u32_be 0][blob("01/TOP_INFOR.HTM")]` -> Reply `[0x01][u32_be 0][blob(path)][u32_be size]` (or `[0x00]` if none), followed by `(0x61, 0x02)` chunk reads `[blob(path)][u32_be off][u16_be max]` -> `[blob(path)][u32_be off][blob(chunk)]` using `<BODY>...<END>` markup.
   - `(0x64, 0x01)` (`0`B) -> Reply `[u16_be 0]` (use built-in EULA).
   - `(0x62, 0x01)` `[blob("")]` -> Reply `[u8 0]`.
   - In-lobby `lbs://lbs/01/DATABASE.HTM` (File 1) & `lbs://lbs/04/DATABASE.HTM` (File 2) strip `"lbs://lbs/"` and fetch `"01/DATABASE.HTM"` / `"04/DATABASE.HTM"` via `(0x61, 0x01)` & `(0x61, 0x02)`, rendered by the HTML 3.2 browser (`0x0058B800` -> `0x0058BF10`) with `<!--<GAME-STYLE>"BACK=ON:mmbb://BACK_TO_MENU"</GAME-STYLE>-->`.
   - Post-game score/ranking upload `(0x63, 0x01)` (`0x001F5CC0`): sends `[u8 b0][u8 scenario][u8 diff][blob(gamesess)][u8×2][u32_be clear_time][u32_be result_points]...` -> Reply `(0x02, 0x63, 0x01)` (`0`B).
   - `(0x10, 0x04)` (`0`B) -> Reply `(0x10, 0x04)` (`0`B) **and keep TCP `ESTABLISHED` so the PS2 closes first** (see `ERR:D907` rule below), advancing client to `snap01:9090`.
3. **File 2 (`game_no == 4`, US & PAL) Client Queries**:
   - `(0x61, 0x10)` (`0`B) -> Reply `[u16_be snap_port_or_0][blob(regweb_or_empty)][blob(snap_host_or_empty)]`.
   - `(0x62, 0x10)` (`0`B) -> Reply `68` zero bytes (`17 * u32_be` default tuning).
   - `(0x61, 0x01)` / `(0x61, 0x02)` for `"04/TOP_INFOR.HTM"` (or `"06/%02d/TOP_INFOR.HTM"` on PAL).
   - Mode-dependent EULA/extra checks `(0x64, 0x01)` -> `[u16_be 0]`, `(0x64, 0x03)` -> `[u16_be 0]`, `(0x61, 0x03)` -> `[u16_be 0]`, `(0x61, 0x05)` -> `[u16_be 0]`.
   - Runtime timeouts `(0x62, 0x12)` -> `[u32_be 0]`, `(0x62, 0x11)` -> `[u32_be 0]`, `(0x62, 0x13)` -> `8 * u16_be` (`16`B).
   - **Dynamic `PlazaTable` (`0x65, 0x01..0x10`)**:
     - `(0x65, 0x01)` `[u32_be rev]` -> `[0x01][u32_be 0][u32_be 1]`.
     - `(0x65, 0x03)` `[u16_be off][u16_be max]` -> `[u16_be total_cats][u16_be off][u8 count]` + `{blob cat_name, blob short_id, u8 rules[8], blob desc}`.
     - `(0x65, 0x02)` `[u32_be rev][blob(cat_name)]` -> `[0x01][u32_be 0][u32_be 1]`.
     - `(0x65, 0x04)` `[u16_be off][u16_be max][blob(cat_name)]` -> `[u16_be total][u16_be off][u8 count]` + `{blob snap_prefix, blob plaza_name, u8 rules[8], blob desc, u16_be flags, u16_be max_players, u32_be attr}`.
     - `(0x65, 0x10)` `[u8 count][count * blob(snap_prefix)][blob(cat_name)]` -> `[u8 count][count * u16_be players][blob(cat_name)]`.
   - `(0x10, 0x04)` (`0`B) -> Reply `(0x10, 0x04)` (`0`B) without immediate server `FIN` (and do **not** send `(0x10, 0x06)`).

### Client-First TCP Close Rule (`Ave_TcpStat == 4` / `ERR:D907`)
In `SLUS_207.65` `app01` state 1 (`0x001F6284`: `jal Ave_TcpStat`, `0x001F62EC`: `beq v1, 4`), every VBlank poll checks `Ave_TcpStat(sock) == 4` (`ESTABLISHED`) **before** calling `0x001F3CF0` to read queued TCP bytes. If the server sends `(0x02, 0x10, 0x04..0x07)` and immediately sends a TCP `FIN`, `SNAVETCP.IRX` transitions `Ave_TcpStat` to `CLOSE_WAIT` (`!= 4`) before the next VBlank poll reads `(0x02, 0x10, 0x04)`, taking `0x001F62F4..0x001F6318` (`err = 7`, `state = 7` -> `NETWK.BIN` `0x00584330` `"ERR:D907"`). Keeping the TCP socket open for a grace window (`5000 ms` fallback) allows the PS2 to read `(0x02, 0x10, 0x04)`, advance state `1 -> 2` (`0x001F64A0`), and call `Ave_TcpClose` + `Ave_TcpDelete` (`0x001F6640`) cleanly on the following frame (~17 ms).

## 5. `kkClient Ver 2.1` SNAP UDP Protocol (`:9090`)

### Coalesced Datagram Framing & 16-Byte Header (Big-Endian)
Every UDP datagram contains 1..56 SNAP packets followed by a mandatory 4-byte trailer **`BA 47 66 11`** (receiver validates `(be32(end - 4) & 0xFFFFFF00) == 0xBA476600`):
```text
Offset  Size  Type     Field          Description
0x00    2     u16_be   flags_and_len  [15] RELIABLE (0x8000) | [14] ACK (0x4000) | [13] UNREL/NO_ACK (0x2000)
                                      [12] CHAN_SCOPE (0x1000) | [11] MORE_PKTS (0x0800) | [10] CHAT_TYPED (0x0400)
                                      [9:0] pkt_len (16 + payload_len, max 1023)
0x02    1     u8       corr_id        Request/reply correlation ID (0 on final page of list replies)
0x03    1     u8       cmd            SNAP opcode (0x00 = Pure ACK, 0x01..0x49)
0x04    4     u32_be   session_id     0 pre-bind; session_id client->server; sender_user_id on peer pushes/relays
0x08    4     u32_be   seq            0-based sequence (separate reliable vs unreliable counters!)
0x0C    4     u32_be   ack            Acknowledged reliable seq when ACK (0x4000) is set
```

### Single-Port `:9090` Sequence Lifecycle
`kkSetDestAddr(kk, ipv4, port)` resets `unrel_tx_seq`, `rel_tx_seq`, and `rel_rx_seq` to `0` whenever `ipv4 != 0` (`cmd 0x01` `kkSendAuthTicket`), and preserves sequence numbers when `ipv4 == 0` (`cmd 0x29` `SessionBind`). Auth, Lobby, and Room/Game traffic therefore run cleanly on a single UDP port (`9090`):
1. **Client `cmd 0x2C` (`92`B, `flags=0x3000`)**: `auth_user[32]` (`"%s@cei-auth"` / `"%s@cee-auth"`), `u32_be app_id`, `u32_be sku_flags`, `handle[16]` (`'-'` padded), `zeros[36]`.
2. **Server `cmd 0x2D` (`320`B, `flags=0x3000`)**: Blowfish-ECB encrypted (`BF_encrypt` over big-endian `u32` pairs) using key `password` (when skipping `cmd 0x40`) or `"SNAP-SWAN"` (after `0x40`/`0x41` SHA-1 challenge):
   `username[40]`, `u32_be lobby_ipv4`, `u32_be lobby_port (9090)`, `u32_be auth_port (9090)`, `u32_be ticket_len`, `u32_be user_id`, `ticket[260]`. (Auth failure sends `cmd 0x2E` `[u16_be 9090][u16_be 0][u32_be err_code]`.)
3. **Client `cmd 0x01` (`550`B = `0x226` lobby login, or `310`B = `0x136` File 2 credential check, `flags=0x3000`)**: Built by `kkLogin` (`0x001E0DF0..0x001E0F70`), `kkRecvAuthTicket` (`0x001DEF94..0x001DF014`), and `kkSendAuthTicket` (`0x001DC400..0x001DC5F4`):
   - `+0x00..+0x03`: `u32` host
   - `+0x04..+0x07`: `u32_be init_profile_len` (`240` = `0xF0` on lobby login; `0` on File 2 credential check)
   - `+0x08..+0x0B`: `u32_be vendor_id` (`100`)
   - `+0x0C..+0x0D`: `u16_be local_port` (`2000`)
   - `+0x0E..+0x0F`: `u16_be subvendor`
   - `+0x10..+0x1F`: `char handle_16[16]` (`'-'` padded)
   - `+0x20..+0x23`: `u32_be sku_word` (e.g. `0x0000CAE0` / `0x0000CA19`)
   - `+0x24..+0x27`: `u32_be ticket_len`
   - `+0x28..+0x127`: `u8 ticket[256]`
   - `+0x128..+0x217`: `u8 init_profile[240]` (present when `init_profile_len == 240`)
   - `+0x128+len..`: `14`B TLV table (`[u16_be count = 2]`, `"RM"`, `"CL"`).
   Server resets client's reliable TX/RX sequences to `0`.
4. **Server `cmd 0x29` (`12`B, `flags=0xB000`, `seq=0`)**: `[u32_be 9090][u32_be 1][u32_be session_id]`.

### 896-Byte (`0x380`) UDP Datagram Cap & In-Scenario Callback Guard
- **`896`B Datagram Cap**: `kkClient` clamps `FIONREAD` / `recvfrom` to `896` (`0x380`) bytes (`SLUS_207.65` `0x001DCC4C`, `SLUS_209.84` `0x00162AF4..0x00162B10`), leaving `876` bytes max payload (`896 - 16B hdr - 4B trailer`). Only the oldest unacknowledged reliable packet (`tx_window.front()`) is retransmitted per session.
- **In-Scenario Overlay Overlap (`GAME.BIN` vs `NETWK.BIN`)**: Between `cmd 0x0D` `[1]` and `0xF7E00001` (`0xF7C00001` beta), `GAME.BIN` overwrites `NETWK.BIN` while `kkClient` callbacks `2..13` and ping-echo slot `40` remain registered. While `in_game` is active, lobby pushes (`0x04`–`0x08`, `0x0C`, `0x10`, chat `0x0F & 0x0400`, and `0x14` echo) are suppressed, and room peer departures are queued in `pending_leaves` and delivered as `cmd 0x07` after `0xF7E00001`.

### Command Reply Routing (`cmd 0x28` vs Direct Opcodes)
`kkClient` separates command replies into two dispatch tables:
- **Via `cmd 0x28` (`AsyncReply`: `[u32_be subcmd][...]` / `cmd 0x27` `AsyncError`: `[u32_be subcmd][u32_be err]`)**:
  - `0x02` Logout (`[1, 0]`),
  - `0x04` Create Room (`44`B req -> `12`B reply `[0x04, new_room_oid, max_members]` + `36`B `0xB000` lobby broadcast),
  - `0x05` Destroy Room (`[0x05, room_oid]` + pushes `cmd 0x05` `[u32_be room_oid]` to room & lobby peers),
  - `0x06` Join Channel (`flags=0xB000` -> `20`B `[0x06, chan_oid, cur, max, flags]`) vs Join Room (`flags=0xA000` -> `20`B `[0x06, room_oid, cur, max, room_stat]`),
  - `0x07` Leave Channel (`0xB000`) / Room (`0xA000`) (`8`B `[0x07, oid]`),
  - `0x08` Set Room Attr (`8`B retail req `[u32_be fourcc][u32_be val_be]` at `0x001E285C..0x001E2AA8` -> `16`B reply `[0x08, room_oid, fourcc, val_be]`),
  - `0x0C` Save Profile (`240`B req -> `8`B `[0x0C, 0]`),
  - `0x0D` Start/End Game Session (`4`B `[param]`: `1` = launch match; `0xF7E00001` / `0xF7C00001` = return to `NETWK.BIN` lobby -> `8`B `[0x0D, 0]`; File 1 Scenario Mode leaves the room on `0xF7E00001`, whereas File 2 and File 1 Free Mode retain the waiting room).
- **Sent Directly with `hdr.cmd == req.cmd` (`corr_id = 1` on non-final pages, `corr_id = 0` on final page, `0x2000` clear)**:
  - `0x09` Get Attr (`12`B `[oid, fourcc, val_be]`, preserving `0xA000` Room vs `0xB000` Channel/OID scope; supports `"USER"` & `"MAXI"` on both `GameRoom` OIDs and `AreaChannel` OIDs including `"obmft"` Server Select),
  - `0x0A` Member List (`12 + count * 264`B: `[oid, total, count]` + `{handle[16], user_id, 0xF0, profile[240]}`, paginated `<= 3` entries/packet; `oid == 0` on room channel resolves to `current_room_oid`),
  - `0x0B` List Rooms (`12 + count * 36`B: `[chan_oid, total, count]` + `{name[16], cur, flags, stat, max, room_oid}`, paginated `<= 24` entries/packet = `876`B payload),
  - `0x14` RTT Ping Echo (`flags=0x2000`, echoes `corr_id` and payload while `!in_game`),
  - `0x25` Search Users (`12 + count * 272`B at `0x001DE60C`: `[0, total, count]` + `{handle[16], online, area_oid, room_oid, 0xF0, profile[240]}`, paginated `<= 3` entries/packet),
  - `0x43` Load Profile (`252`B: `[user_id, 0, 0xF0, profile[240]]`),
  - `0x48` Search Channels (`12 + count * 36`B, paginated `<= 24` entries/packet),
  - `0x49` Search Rooms (`12 + count * 40`B at `0x001DE25C` / `0x005A17D0`, unpaged `<= 21` entries: `{name[16], 0, cur, flags, room_stat, max, room_oid}`, supporting type-1 8-byte `"STAT"` `(mask, expected)` bitmask filters).

### `app01` `NETBIO`, `0x6301` Rankings, & File 2 / PAL Extensions
- **File 1 `NETBIO` (`0x6201` / `0x6202`)**: Serves File 0 (`48 * 72`B scenario table + `<BODY>...<END>` descriptions) and File 1 (`64`B adjustable room-rule table) in `<= 754`B (`0x02F2`) `MINAMIOH` chunks.
- **File 2 `NETBIO` (`0x6203` / `0x6204`)**: Serves the `6,012`-byte (`0x177C`) 10-Area + Titled/Quick-Start room-rule configuration blob (`10 * 484`B + `20`B + `4 * 288`B custom rules).
- **File 2 `0x6110` & `0x6503` / PAL `0x6220`**: `0x6110` overrides `regweb` with `http://regweb.reo.capcom.sf.yav4.com/reweb/signup`; `0x6503` advertises `public_ip` as the World host (`+0x20`); PAL `0x6220` returns `[0x01, 0, 0, 0, 0]` to keep `@cee-auth` alongside `06/00..05/TOP_INFOR.HTM` and `lbs://lbs/06/00..05/*`.
- **Post-Game Report (`0x6301`) & Multi-Page `DATABASE` (`0x6101`/`0x6102` up to `0x8000`B)**: Decodes `cleared`, `mode`, `scenario`, `login`, `alive_status`, `character`, `clear_ticks` (30 fps), `result_points`, 3 teammates (`name`, `alive`, `character`), and 8 network diagnostic words into Total Result Points (`RANK_PTS.HTM`) and per-scenario Fastest Clear Time (`RANK_CLR_<n>.HTM`) boards served over both `lbs://` and `/reweb/index.jsp` Notice Board.

### Room Pushes, Waiting Room Unicast (`cmd 0x10`) & `mcsls` (`cmd 0x0F`)
- **Peer Join / Leave / Attr Push**: `cmd 0x06` (`264`B, `hdr.session_id = peer_id`), `cmd 0x07` (`[u32_be left_user_id]`), `cmd 0x08` (`[room_oid, fourcc, val_be]`).
- **`"STAT"` Bitpack**: `((scenario & 0xFF) | ((max_code & 3) << 8) | ((diff & 3) << 10) | ((ff & 3) << 12) | ((comm & 1) << 14) | (has_pw ? 0x8000 : 0)) << 1`; bit `0x40000000` marks the room in-game.
- **`cmd 0x10` Waiting-Room Unicast**: Client sends `[u32_be target_user_id][u32_be target_sid][waiting_room_msg...]`. Server zeroes `+4..+7` and relays reliably (`0x8000 | (flags & 0x1400)`) to `target_user_id` with **`hdr.session_id = sender_user_id`** when `!dst.in_game`.
- **`cmd 0x0F` Broadcast**:
  - `flags = 0xB400` (channel chat) / `0xA400` (room chat): `84`B chat frame forwarded to channel/room peers.
  - `flags = 0xA000` (reliable `mcsls`) / `0x2000` (unreliable `mcsls`): raw `[u16_le ((slot << 12) | len)][AQ_bytes]` forwarded to all other room peers (and bridged across to JP TCP peers when cross-region rooms are active).
