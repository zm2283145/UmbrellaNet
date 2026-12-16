// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace umbrellanet {

// Big-endian / little-endian wire helpers.
constexpr std::uint16_t read_u16_be(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>((static_cast<std::uint16_t>(p[0]) << 8) | p[1]);
}
constexpr std::uint32_t read_u32_be(const std::uint8_t* p) noexcept {
    return (static_cast<std::uint32_t>(p[0]) << 24) | (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8) | static_cast<std::uint32_t>(p[3]);
}
constexpr std::uint16_t read_u16_le(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(p[0] | (static_cast<std::uint16_t>(p[1]) << 8));
}
inline void write_u16_be(std::uint8_t* p, std::uint16_t v) noexcept {
    p[0] = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
    p[1] = static_cast<std::uint8_t>(v & 0xFFu);
}
inline void write_u32_be(std::uint8_t* p, std::uint32_t v) noexcept {
    p[0] = static_cast<std::uint8_t>((v >> 24) & 0xFFu);
    p[1] = static_cast<std::uint8_t>((v >> 16) & 0xFFu);
    p[2] = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
    p[3] = static_cast<std::uint8_t>(v & 0xFFu);
}
inline void write_u16_le(std::uint8_t* p, std::uint16_t v) noexcept {
    p[0] = static_cast<std::uint8_t>(v & 0xFFu);
    p[1] = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
}
inline void append_u16_be(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
}
inline void append_u32_be(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
}
inline void append_u32_le(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
}

// Standard 16-round Blowfish-ECB matching Sega/Nokia kkClient 2.1 (big-endian u32 block pairs).
class Blowfish {
public:
    explicit Blowfish(std::span<const std::uint8_t> key);
    explicit Blowfish(std::string_view key);

    void encrypt_block(std::uint32_t& xl, std::uint32_t& xr) const noexcept;
    void decrypt_block(std::uint32_t& xl, std::uint32_t& xr) const noexcept;

    void encrypt_ecb(std::span<std::uint8_t> data) const noexcept;
    void decrypt_ecb(std::span<std::uint8_t> data) const noexcept;

private:
    std::uint32_t feistel(std::uint32_t x) const noexcept;
    std::array<std::uint32_t, 18> p_{};
    std::array<std::array<std::uint32_t, 256>, 4> s_{};
};

// FIPS 180-4 SHA-1 (used by kkClient cmd 0x40/0x41 challenge & account digest checks).
std::array<std::uint8_t, 20> sha1_digest(std::span<const std::uint8_t> data) noexcept;
std::array<std::uint8_t, 20> sha1_digest(std::string_view text) noexcept;

// US/PAL app01:10127 "MINAMIOH" blob codec: [u16_be (N+2)][u16_be csum15][u8 cipher[N]].
void append_minamioh_blob(std::vector<std::uint8_t>& out,
                          std::span<const std::uint8_t> plain,
                          std::uint16_t salt16,
                          std::uint8_t pkt_seq);
void append_minamioh_str(std::vector<std::uint8_t>& out,
                         std::string_view text,
                         std::uint16_t salt16,
                         std::uint8_t pkt_seq);
std::optional<std::vector<std::uint8_t>> decode_minamioh_blob(std::span<const std::uint8_t> in,
                                                              std::size_t& offset,
                                                              std::uint16_t salt16,
                                                              std::uint8_t pkt_seq);
std::optional<std::string> decode_minamioh_str(std::span<const std::uint8_t> in,
                                               std::size_t& offset,
                                               std::uint16_t salt16,
                                               std::uint8_t pkt_seq);

// JP cnLBS "LOCKROCK" string codec:
// - Client->Server EncStr: [u16_be (N+2)][u16_be sum15][u8 scrambled[N]]
// - Server->Client PlainStr: [u16_be N][u8 raw[N]]
void append_jp_plain_bytes(std::vector<std::uint8_t>& out, std::span<const std::uint8_t> raw);
void append_jp_plain_str(std::vector<std::uint8_t>& out, std::string_view text);
std::vector<std::uint8_t> encode_jp_enc_bytes(std::span<const std::uint8_t> plain,
                                              std::uint16_t seed,
                                              std::uint16_t pkt_id);
std::optional<std::vector<std::uint8_t>> decode_jp_enc_bytes(std::span<const std::uint8_t> in,
                                                             std::size_t& offset,
                                                             std::uint16_t seed,
                                                             std::uint16_t pkt_id);
std::optional<std::string> decode_jp_enc_str(std::span<const std::uint8_t> in,
                                             std::size_t& offset,
                                             std::uint16_t seed,
                                             std::uint16_t pkt_id);

// JP KDDI 8-digit <-> 10-digit session ID codec (mmbbc_encode).
std::string mmbbc_encode(std::string_view sess8, std::uint16_t pkt_id);
std::optional<std::string> mmbbc_decode(std::string_view encoded10, std::uint16_t pkt_id);

// Concise hex preview for wire diagnostics.
std::string hex_preview(std::span<const std::uint8_t> bytes, std::size_t max_bytes = 32);

}  // namespace umbrellanet
