# Japanese KDDI MMBB & Capcom `cnLBS` Wire Protocol (`SLPM-65428` & `SLPM-65692`)

Clean-room specification derived from the matching PS2 client decompilation (`src/online/`) and cross-checked against retail packet layouts. All multi-byte integers in `cnLBS` and `GSLOGIN` headers/payloads are **big-endian (`_be`)** unless explicitly marked **`_le`**. Application payloads inside `mcsls` are **little-endian (`_le`)**.

## 1. Title & Endpoint Matrix

| Parameter | Biohazard Outbreak (`SLPM-65428`, `reobf1`) | Biohazard Outbreak File 2 (`SLPM-65692`, `reobf2`) |
|---|---|---|
| Disc build | `v1.00` (`v1.01` live patch optional over `cnLBS`) | `v1.00` (no live patch) |
| DNAS host | `gate1.jp.dnas.playstation.org:443` | `gate1.jp.dnas.playstation.org:443` |
| KDDI portal host | `www01.kddi-mmbb.jp` (`kddi-mmbb.jp`) | `www01.kddi-mmbb.jp` (`kddi-mmbb.jp`) |
| KDDI entry URL | `https://www01.kddi-mmbb.jp/00000002/CRS-top.jsp` | `https://www01.kddi-mmbb.jp/00000010/CRS-top.jsp` |
| In-lobby `lbs://` root | `lbs://lbs/02/DATABASE.HTM` | `lbs://lbs/05/DATABASE.HTM` |
| `cnLBS` TCP lobby port | `8300` (`0x206C`) | `8200` (`0x2008`) |
| TCP game relay port | `8690` (`0x21F2`) | `8590` (`0x218E`) |
| Max Plazas / Areas / Rooms | `2` Towns, `20` Areas, `30` Rooms (`4` players) | `10` Plazas, `15` Areas, `30` Rooms (`4` players) |

Terminology mapping in `CnetSys_w`:
- **Plaza (`0x6203`–`0x620A`)**: Town/Server mode (`EAST TOWN` / `WEST TOWN` in File 1; `PlazaTable[0..9]` in File 2).
- **Lobby (`0x6301`–`0x630A`)**: Area floor inside a Town/Plaza.
- **Room (`0x6401`–`0x660E`, `0x6501`–`0x650A`)**: 4-player game slot.
- **Annex (`0x6210`–`0x6215`)**: After-Game Lobby (AGL).

## 2. KDDI MMBB Portal (`CRS-*.jsp`)

The PS2 HTTP client (`User-Agent: KDDI/Multi-Matching-BB_Browser`) accepts EUC-JP or Shift-JIS HTML up to 32 KiB (`0x8000` bytes).

### Parser Comment Rule (`Html_Comment`)
A `CRS-*` directive comment and its `<CSV>` payload **must sit in two separate HTML comments**. When `Html_Comment` matches `<!--CRS-game-start-->` or `<!--CRS-lbs-info-get-->`, it sets `csvKind` and skips immediately to `-->`; only a subsequent non-keyword comment scans for `<CSV>...</CSV>`.

### Login & Session Handoff (`<!--CRS-game-start-->`)
1. Client requests `/00000002/CRS-top.jsp` (File 1) or `/00000010/CRS-top.jsp` (File 2).
2. Login form inputs preceded by `<!--INPUT-ID-->` and `<!--INPUT-PWD-->` bind to the Memory Card's saved ID and password (`<= 14` chars).
3. Successful authentication returns:
   ```html
   <html><head><!--CRS-game-start-->
   <META HTTP-EQUIV=Content-Type CONTENT=text/html;CHARSET=EUC-JP></head>
   <!--<CSV>
   "OK",
   "12345678",
   "http://www01.kddi-mmbb.jp/00000002/CRS-lbs-info-get.jsp",
   "http://www01.kddi-mmbb.jp/00000002/CRS-game-end.jsp",
   </CSV>--></html>
   ```
   Field 2 is an exact 8-digit decimal `connection-id` (`10000000`–`99999999`).
4. Client automatically `POST`s `connection-id=<8digits>&user-id=<id>` (or reversed field order on retry) to Field 3 (`CRS-lbs-info-get.jsp`).

### Lobby Directory Reply (`<!--CRS-lbs-info-get-->`)
Returns `"OK"` followed by 1–10 groups of 6 quoted strings:
1. `"<host>:<port>"` (e.g. `"192.168.1.10:8300"` or `":8200"`)
2. `"<current_players>"`
3. `"<max_players>"`
4. `"<12char_key>,<display_name>[,<mode_digit>]"`
   - File 1 requires two entries with `<mode_digit>` `'1'` (`EAST TOWN`, Scenario Mode) and `'2'` (`WEST TOWN`, Free Mode).
   - File 2 requires one or more server entries (e.g. `"0ad601082008,UMBRELLA SERVER"`); its 10 Plazas are chosen inside `cnLBS`.
5. `"<description_1>"` (`<BODY>...<END>`)
6. `"<description_2>"`

## 3. `cnLBS` TCP Framing (`8300` / `8200`)

### 12-Byte Header
```text
Offset  Size  Type     Field    Description
0x00    1     u8       who      0x18 = Lobby Server, 0x81 = Lobby Client, 0x28 = Game Server, 0x82 = Game Client
0x01    1     u8       qsw      0x01 = Query, 0x02 = Answer (must echo pkt_id), 0x10 = Broadcast
0x02    2     u16_be   cmd      Opcode (e.g. 0x6101 LOGIN, 0x6916 GSINFO, 0x1031 GSLOGIN)
0x04    2     u16_be   len      Payload byte length after this 12-byte header
0x06    2     u16_be   pkt_id   Sequence ID (qsw=0x02 answers MUST echo the request's pkt_id)
0x08    1     u8       err      0x00 = OK, 0xFF = Error ([u16_be len][error markup])
0x09    3     u8[3]    pad      Always FF FF FF
```

### String Scrambling (`"LOCKROCK"`) & Session ID Encoding
- **Server -> Client (`PlainStr`)**: `[u16_be N][u8 plain[N]]` (unscrambled Shift-JIS/ASCII, no NUL).
- **Client -> Server (`EncStr`)**: `[u16_be (N + 2)][u16_be sum15][u8 cipher[N]]`:
  - `K = "LOCKROCK"` (`4C 4F 43 4B 52 4F 43 4B`), `seed` = `u16_be` sent by server in `0x6101` (`0x2837`).
  - `sum15 = sum(plain[0..N-1]) & 0x7FFF`.
  - `cipher[i] = plain[i] ^ K[i & 7] ^ ((seed + (pkt_id & 0xFF) + i) & 0xFF)`.
- **10-Digit `mmbbc_encode` Session ID**:
  - Split 8-digit session ID into `A = d0..d3` (`0000..9999`) and `B = d4..d7` (`0000..9999`).
  - Format `A' = (A + pkt_id) % 100000` and `B' = (B + pkt_id) % 100000` as 10 ASCII digits `"%05d%05d"`.

### Login & Burst Handshake
1. **Server speaks first on `accept()`**: sends `0x6101` (`who=0x18, qsw=0x01`), payload `[u16_be seed]` (`0x2837`).
2. **Client answers `0x6101`** (`qsw=0x02`): `[u16_be 0x000A][u8 mmbbc[10]][EncStr pass]`.
   - *File 2 only*: client immediately queries `0x61A0` (`[u8 flag]`) -> reply `[u32_be 0x0009012C, u32_be 0x00000258]`.
3. **Server queries `0x6103`** (`CHECKVERSION`, `qsw=0x01`, `0` bytes).
4. **Client runs 4 RTT probes (`0x600E`)**: `EncStr("0")` -> server replies `PlainStr("0")` (`00 01 30`).
5. **Client answers `0x6103`** (`33` bytes).
   - *File 2 only*: client queries `0x61A1` -> reply `[u32_be 0x00000384, u32_be 0x00000708]`.
6. **Server pushes `0x6131`** (`IDHNPAIRS`, `qsw=0x10`): `[u8 count]` + `count * ([00 06][id_6B][PlainStr nick][00 00])` (skipping `0x6121`–`0x6125` marks File 1 up-to-date).
7. **Client queries `0x6132`** (`HNSELECT`): `EncStr(id_6B)` (`"******"` for new slot) + `EncStr(nick)` -> server replies `[00 06][assigned_id_6B]`, then broadcasts **`0x6104` (`LOGIN_DONE`, `0`B)**.
8. **Post-login**: client sends `0x6141` (`LOGIN_FINISH`), `0x614C` (`MOTHEDAY`), `0x6881`/`0x6882`, and `0x6190` (`CHARSELECT`, `EncStr` wrapping `0xD0` bytes of `NetMiniData`).
   - **`0x6881` / `0x6882`**:
     - *File 1*: Return `err=0xFF` when no custom dictionary override is configured so `online_front_end_short.c` keeps the disc's Shift-JIS keyboard dictionary intact.
     - *File 2*: Return `count=3`, sizes `[0x0000025D, 0x00000004, 0x0000025D]`, serving the `605`-byte `PlazaTable` (`10 * 0x3C` entries + `5`-byte trailer `{0x00, 0x06, 0x1F, 0x01, 0x00}`). Note `0x6882` repeats `actual_len` as `[u8 file_idx][u32_be off][u32_be actual_len][u16_be actual_len][data]`.

### Core Lobby, Room & Match Opcodes
- **Keepalive**: `0x6001` (`CONNCHECK`, S->C `0x01` -> C->S `0x02`, 60s), `0x6202` (`HEARTBEAT`, S->C `0x10` `00 02 00 01 03 E7 00 01`, 30s).
- **Towns / Plazas (`0x6203`–`0x620A`)**: `0x6203` count (`2` F1, `10` F2), `0x6204` name, `0x6205` counts (`[id][ja][jb][FFFF][ingame]`, 10B), `0x6206` status (`3`=open), `0x6207` enter, `0x6209` exit/jump, `0x620A` description.
- **After-Game Lobby (`0x6210`–`0x6215`)**: enter/leave/count/member list/join/leave broadcasts scoped to `gamesess`.
- **Areas (`0x6301`–`0x630A`)**: count, name, player counts (`10`B), status (`3`=open), enter (`0x6305`), exit (`0x6306`), explain (`0x6308`), member list (`0x630A`).
- **Rooms / Slots (`0x6401`–`0x6414`, `0x6501`–`0x650A`, `0x6601`–`0x660E`)**:
  - `0x6407` create, `0x6609` title, `0x660A` password, `0x660B` rule value, `0x660C` finish setup, `0x6509` scenario/HDD property, `0x6504` finalize/ready (`status = 3`), `0x6406` join, `0x6501` leave/cancel.
- **Chat, Buddy & `lbs://` (`0x6701`–`0x6802`)**:
  - `0x6701` -> `0x6702` chat (`a=0` visible on all screens), `0x6703`/`0x6707` user search, `0x6704`->`0x6705` mail, `0x670D`->`0x670E` room binary event/gesture relay, `0x6801`/`0x6802` `lbs://` HTML pages (`[PlainStr url][PlainStr html]`).
- **Match Launch (`0x6508` -> `0x6910`–`0x6917` -> `0x6002`)**:
  - Host sends `0x6508` (`STARTGAME`, `qsw=0x10`). Server assigns `gamesess` and broadcasts `0x6910` (`GETREADY`).
  - Clients query `0x6911` (`total_players`), `0x6912` (`player_num` `1..4`, where `1` = master `slot 0`), `0x6913` + `0x6917` per player, `0x6915` (`15`-char ASCII `gamesess`), `0x6914` (`18`B `[00 10 + 16B]` in **File 1** vs `34`B `[00 20 + 32B]` in **File 2**), and `0x6916` (`GSINFO`: `[00 04][ipv4_4B][00 02][u16_be port][00 00 1E 00]`), then send `0x6002` (`LOBBY_LEAVE`).

## 4. TCP Game Relay (`8690` File 1 / `8590` File 2)

### `GSLOGIN` (`0x1031`) Handshake
1. **Server speaks first on `accept()`** (12 bytes):
   `28 01 10 31 00 00 <pkt_hi> <pkt_lo> 00 FF FF FF` (`who=0x28, qsw=0x01, cmd=0x1031, len=0`).
2. **Client replies** (22 bytes):
   `82 02 10 31 00 0A <pkt_hi> <pkt_lo> 00 FF FF FF <10_ascii_mmbbc_digits>`.
3. **No server ack packet**: Client immediately enters `mcsls_init` and begins streaming `mcsls` frames. Server decodes the 8-digit session ID and binds the socket to its `gamesess` room group.

### Two-Layer `mcsls` Wire Framing on TCP
Each TCP frame after `GSLOGIN` begins with `[u8 wire_len][u8 (tag_hi | slot_lo)]` (`2 <= wire_len <= 200`, `wire_len != 0x28`):
- `0x90 | slot` (`3`B): sync barrier flag (`0`, `1`, `2`).
- `0x20 | slot` (`7`B) / `0x30 | slot` (`8`B): session ping / pong (`f32_le` net time).
- `0x40 | slot` (`2+N`B) / `0x50 | slot` (`200`B non-final fragment): application queue bytes.
- `0x70 | slot` / `0x80 | slot` (`41`B = `0x29`): `0x40`/`0x50` frame padded by 1 trailing byte whenever `wire_len` would equal `0x28` (`GAMESERVER` header byte).
- `0xF0 | slot` (`2`B): 1-second idle keepalive.

Inside `0x40`/`0x50`/`0x70`/`0x80` sits the inner application queue record shared with US/PAL:
```text
[u16_le ((slot << 12) | (app_len & 0x0FFF))] [u8 app_body[app_len]]
```
The relay forwards every post-`GSLOGIN` frame to all other peers in the match and **never echoes a frame back to its sender** (`(byte[1] & 0x0F) == me` triggers client sync error `0x15`).
