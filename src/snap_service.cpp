// SPDX-License-Identifier: GPL-3.0-or-later
#include "umbrellanet/snap_service.hpp"
#include "umbrellanet/crypto.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <set>

namespace umbrellanet {

namespace {

constexpr std::uint16_t kFlagReliable = 0x8000u;
constexpr std::uint16_t kFlagAck = 0x4000u;
constexpr std::uint16_t kFlagUnrelNoAck = 0x2000u;
constexpr std::uint16_t kFlagChanScope = 0x1000u;
constexpr std::uint16_t kFlagMorePkts = 0x0800u;
constexpr std::uint16_t kFlagChatTyped = 0x0400u;

constexpr std::uint32_t kFourccOid = 0x4F494400u;   // "OID\0"
constexpr std::uint32_t kFourccLoid = 0x4C4F4944u;  // "LOID"
constexpr std::uint32_t kFourccName = 0x4E414D45u;  // "NAME"
constexpr std::uint32_t kFourccStat = 0x53544154u;  // "STAT"
constexpr std::uint32_t kFourccUser = 0x55534552u;  // "USER"
constexpr std::uint32_t kFourccMaxi = 0x4D415849u;  // "MAXI"

std::uint64_t endpoint_key(std::uint32_t ip, std::uint16_t port) noexcept {
    return (static_cast<std::uint64_t>(ip) << 16) | port;
}

std::string read_fixed_cstr(const std::uint8_t* p, std::size_t max_len) {
    std::size_t n = 0;
    while (n < max_len && p[n] != 0) ++n;
    return std::string(reinterpret_cast<const char*>(p), n);
}

std::string strip_snap_handle_dashes(std::string s) {
    while (!s.empty() && (s.back() == '-' || s.back() == '\0' || s.back() == ' ')) s.pop_back();
    return s;
}

void write_fixed_cstr(std::uint8_t* dst, std::size_t cap, std::string_view s) {
    std::memset(dst, 0, cap);
    const std::size_t n = std::min(cap > 0 ? cap - 1 : 0, s.size());
    if (n > 0) std::memcpy(dst, s.data(), n);
}

void append_room_or_chan_entry36(std::vector<std::uint8_t>& out,
                                 std::string_view name16,
                                 std::uint32_t cur,
                                 std::uint32_t flags,
                                 std::uint32_t stat,
                                 std::uint32_t max_u,
                                 std::uint32_t oid) {
    const std::size_t base = out.size();
    out.resize(base + 16u, 0u);
    std::memcpy(out.data() + base, name16.data(), std::min<std::size_t>(15u, name16.size()));
    append_u32_be(out, cur);
    append_u32_be(out, flags);
    append_u32_be(out, stat);
    append_u32_be(out, max_u);
    append_u32_be(out, oid);
}

// Verified at SLUS_207.65 0x001DE25C / 0x0058AC48 & SLUS_209.84 0x005A17D0..0x005A188C:
// cmd 0x49 (kkSearchRooms) uses 40-byte entries: [name16, 0, cur_users, flags, room_stat, max_players, room_oid].
void append_room_search_entry40(std::vector<std::uint8_t>& out,
                                std::string_view name16,
                                std::uint32_t cur,
                                std::uint32_t flags,
                                std::uint32_t stat,
                                std::uint32_t max_u,
                                std::uint32_t oid) {
    const std::size_t base = out.size();
    out.resize(base + 16u, 0u);
    std::memcpy(out.data() + base, name16.data(), std::min<std::size_t>(15u, name16.size()));
    append_u32_be(out, 0u);
    append_u32_be(out, cur);
    append_u32_be(out, flags);
    append_u32_be(out, stat);
    append_u32_be(out, max_u);
    append_u32_be(out, oid);
}

// Verified at SLUS_207.65 0x001DE60C..0x001DE6A8 & SLUS_209.84 0x00164528:
// cmd 0x25 (kkSearchUsers) uses 272-byte entries: [name16, online, area_oid, room_oid, 240, profile[240]].
void append_user_search_entry272(std::vector<std::uint8_t>& out,
                                 std::string_view name16,
                                 std::uint32_t online_state,
                                 std::uint32_t area_oid,
                                 std::uint32_t room_oid,
                                 const std::array<std::uint8_t, 240>& profile) {
    const std::size_t base = out.size();
    out.resize(base + 16u, 0u);
    std::memcpy(out.data() + base, name16.data(), std::min<std::size_t>(15u, name16.size()));
    append_u32_be(out, online_state);
    append_u32_be(out, area_oid);
    append_u32_be(out, room_oid);
    append_u32_be(out, 0xF0u);
    out.insert(out.end(), profile.begin(), profile.end());
}

void append_member_entry264(std::vector<std::uint8_t>& out, const RoomMember& m) {
    const std::size_t base = out.size();
    out.resize(base + 16u, 0u);
    std::memcpy(out.data() + base, m.handle_16.data(), std::min<std::size_t>(15u, m.handle_16.size()));
    append_u32_be(out, m.user_id);
    append_u32_be(out, 0xF0u);
    out.insert(out.end(), m.profile.begin(), m.profile.end());
}

}  // namespace

SnapService::SnapService(const ServerOptions& opts, WorldState& world, LogCallback log)
    : opts_(opts), world_(world), log_(std::move(log)) {}

bool SnapService::start(std::uint32_t bind_ip_host,
                        std::uint32_t public_ip_host,
                        std::uint16_t port,
                        std::string* error) {
    public_ip_host_ = public_ip_host;
    return udp_.open(bind_ip_host, port, error);
}

void SnapService::stop() {
    udp_.close();
    sessions_.clear();
    pending_auth_by_ep_.clear();
    pending_tickets_.clear();
}

std::optional<std::vector<SnapService::WirePacket>> SnapService::parse_datagram(std::span<const std::uint8_t> dgram) {
    // Minimum SNAP datagram = 16-byte header + 4-byte 0xBA4766xx trailer = 20 bytes
    if (dgram.size() < 20u) return std::nullopt;
    const std::uint32_t trailer = read_u32_be(dgram.data() + dgram.size() - 4u);
    if ((trailer & 0xFFFFFF00u) != 0xBA476600u) return std::nullopt;

    const std::size_t body_end = dgram.size() - 4u;
    std::vector<WirePacket> out;
    std::size_t off = 0;
    while (off + 16u <= body_end) {
        const std::uint16_t fl = read_u16_be(dgram.data() + off);
        const std::uint16_t pkt_len = static_cast<std::uint16_t>(fl & 0x03FFu);
        if (pkt_len < 16u || off + pkt_len > body_end) return std::nullopt;

        WirePacket pkt;
        pkt.flags = static_cast<std::uint16_t>(fl & 0xFC00u);
        pkt.corr_id = dgram[off + 2u];
        pkt.cmd = dgram[off + 3u];
        pkt.session_id = read_u32_be(dgram.data() + off + 4u);
        pkt.seq = read_u32_be(dgram.data() + off + 8u);
        pkt.ack = read_u32_be(dgram.data() + off + 12u);
        pkt.payload.assign(dgram.begin() + static_cast<std::ptrdiff_t>(off + 16u),
                           dgram.begin() + static_cast<std::ptrdiff_t>(off + pkt_len));
        out.push_back(std::move(pkt));

        off += pkt_len;
        if ((fl & kFlagMorePkts) == 0u) break;
    }
    if (out.empty()) return std::nullopt;
    return out;
}

std::vector<std::uint8_t> SnapService::serialize_datagram(std::span<const WirePacket> pkts) {
    std::vector<std::uint8_t> out;
    if (pkts.empty()) return out;

    // Verified at SLUS_207.65 0x001DCC4C & SLUS_209.84 0x00162AF4..0x00162B10:
    // kkClient clamps UDP recvfrom buffers to 896 (0x380) bytes -> 876B max payload (896 - 16B hdr - 4B trailer).
    for (std::size_t i = 0; i < pkts.size(); ++i) {
        const WirePacket& p = pkts[i];
        const std::size_t pay_len = std::min<std::size_t>(p.payload.size(), 876u);
        const std::uint16_t pkt_len = static_cast<std::uint16_t>(16u + pay_len);
        std::uint16_t flags = static_cast<std::uint16_t>(p.flags & ~kFlagMorePkts);
        if (i + 1u < pkts.size()) flags |= kFlagMorePkts;

        append_u16_be(out, static_cast<std::uint16_t>((flags & 0xFC00u) | (pkt_len & 0x03FFu)));
        out.push_back(p.corr_id);
        out.push_back(p.cmd);
        append_u32_be(out, p.session_id);
        append_u32_be(out, p.seq);
        append_u32_be(out, p.ack);
        out.insert(out.end(), p.payload.begin(), p.payload.begin() + static_cast<std::ptrdiff_t>(pay_len));
    }
    // Mandatory 4-byte kkClient datagram trailer
    out.push_back(0xBAu);
    out.push_back(0x47u);
    out.push_back(0x66u);
    out.push_back(0x11u);
    return out;
}

void SnapService::poll() {
    while (auto dg = udp_.receive()) {
        handle_datagram(dg->peer_ip, dg->peer_port, dg->data);
    }

    // Retransmit ONLY the oldest unacknowledged reliable packet (tx_window.front()) per session so out-of-order
    // resends behind a sequence gap can never double-seat room members, and evict dead idle sessions (> 180s).
    const std::uint64_t now = steady_millis();
    std::vector<std::uint32_t> expired_sids;
    for (auto& [sid, sess] : sessions_) {
        if (sess.last_seen_ms > 0 && now > sess.last_seen_ms && (now - sess.last_seen_ms) >= 180000u) {
            expired_sids.push_back(sid);
            continue;
        }
        while (!sess.tx_window.empty()) {
            RetransmitEntry& front = sess.tx_window.front();
            if (now - front.last_sent_ms < 1500u) break;
            if (front.retries >= 4) {
                sess.tx_window.erase(sess.tx_window.begin());
                continue;
            }
            ++front.retries;
            front.last_sent_ms = now;
            const WirePacket one[1] = {front.pkt};
            udp_.send_to(sess.peer_ip, sess.peer_port, serialize_datagram(one));
            break;
        }
    }
    for (std::uint32_t sid : expired_sids) {
        auto it = sessions_.find(sid);
        if (it == sessions_.end()) continue;
        const std::uint32_t dead_uid = it->second.user_id;
        const std::uint32_t dead_ch = it->second.current_channel_oid;
        const std::uint32_t dead_rm = it->second.current_room_oid;
        const GameTitle dead_game = it->second.game;
        sessions_.erase(it);
        if (dead_rm != 0) {
            std::vector<std::uint32_t> notify_uids;
            std::uint32_t rm_chan = dead_ch;
            if (const GameRoom* rm = world_.find_room_by_oid(dead_rm)) {
                rm_chan = rm->channel_oid;
                for (const auto& m : rm->members) {
                    if (m.user_id != dead_uid && m.transport == TransportKind::SnapUdp) {
                        notify_uids.push_back(m.user_id);
                    }
                }
            }
            const bool destroyed = world_.leave_room(dead_rm, dead_uid);
            for (std::uint32_t uid : notify_uids) {
                if (SnapSession* ps = find_session_by_user(uid)) {
                    deliver_or_queue_room_leave(*ps, dead_uid);
                }
            }
            if (destroyed && rm_chan != 0) {
                broadcast_lobby_room_destroyed(rm_chan, dead_uid, dead_rm);
            }
        }
        if (dead_game == GameTitle::File2 && dead_ch != 0) {
            broadcast_f2_area_member_event(dead_ch, dead_uid, false);
        }
    }
}

std::uint32_t SnapService::channel_population(const AreaChannel& ch) const {
    std::set<std::uint32_t> uids;
    if (ch.plaza_id == 0u) {
        // Top Server Select / Mode Gate ("obmft"): count all active players in this game across SNAP + rooms.
        for (const auto& [sid, s] : sessions_) {
            if (s.game == ch.game) uids.insert(s.user_id);
        }
        for (const auto& pd : world_.plazas(ch.game)) {
            for (std::uint16_t a = 1u; a <= pd.area_count; ++a) {
                if (const AreaChannel* sub = world_.find_channel_by_plaza_area(ch.game, pd.plaza_id, a)) {
                    for (const GameRoom* rm : world_.list_rooms_in_channel(sub->channel_oid, false)) {
                        for (const auto& m : rm->members) uids.insert(m.user_id);
                    }
                }
            }
        }
        return static_cast<std::uint32_t>(uids.size());
    }

    for (const auto& [sid, s] : sessions_) {
        if (s.current_channel_oid == ch.channel_oid) uids.insert(s.user_id);
    }
    for (const GameRoom* rm : world_.list_rooms_in_channel(ch.channel_oid, false)) {
        for (const auto& m : rm->members) uids.insert(m.user_id);
    }
    return static_cast<std::uint32_t>(uids.size());
}

std::vector<PlayerSessionView> SnapService::active_players(GameTitle game) const {
    std::vector<PlayerSessionView> out;
    const std::uint64_t now_ms = steady_millis();
    for (const auto& [sid, s] : sessions_) {
        if (s.game != game) continue;
        PlayerSessionView v;
        v.user_id = s.user_id;
        v.username = s.username;
        v.nickname = s.handle_16;
        v.game = s.game;
        v.region = s.region;
        v.transport = TransportKind::SnapUdp;
        v.channel_oid = s.current_channel_oid;
        v.room_oid = s.current_room_oid;
        v.peer_ip = s.peer_ip;
        v.connected_s = (now_ms > s.created_ms && s.created_ms > 0) ? ((now_ms - s.created_ms) / 1000u) : 0u;
        v.in_game = s.in_game;
        out.push_back(std::move(v));
    }
    return out;
}

bool SnapService::kick_user(std::uint32_t user_id) {
    SnapSession* s = find_session_by_user(user_id);
    if (!s) return false;
    const std::uint32_t sid = s->session_id;
    const std::uint32_t old_ch = s->current_channel_oid;
    const std::uint32_t old_rm = s->current_room_oid;
    const GameTitle old_game = s->game;

    // Notify SNAP client of session logout/termination (cmd 0x02 async push) before erasing
    if (!s->in_game) {
        const std::uint32_t ex[1] = {0u};
        send_async_reply(*s, kFlagChanScope, 0u, 0x02u, ex);
    }
    sessions_.erase(sid);

    if (old_rm != 0) {
        std::vector<std::uint32_t> notify_uids;
        std::uint32_t rm_chan = old_ch;
        if (const GameRoom* rm = world_.find_room_by_oid(old_rm)) {
            rm_chan = rm->channel_oid;
            for (const auto& m : rm->members) {
                if (m.user_id != user_id && m.transport == TransportKind::SnapUdp) {
                    notify_uids.push_back(m.user_id);
                }
            }
        }
        const bool destroyed = world_.leave_room(old_rm, user_id);
        for (std::uint32_t uid : notify_uids) {
            if (SnapSession* ps = find_session_by_user(uid)) {
                deliver_or_queue_room_leave(*ps, user_id);
            }
        }
        if (destroyed && rm_chan != 0) {
            broadcast_lobby_room_destroyed(rm_chan, user_id, old_rm);
        }
    }
    if (old_game == GameTitle::File2 && old_ch != 0) {
        broadcast_f2_area_member_event(old_ch, user_id, false);
    }
    return true;
}

void SnapService::on_room_force_closed(std::uint32_t room_oid) {
    if (room_oid == 0) return;
    std::vector<std::uint8_t> push_destroy;
    append_u32_be(push_destroy, room_oid);
    for (auto& [sid, s] : sessions_) {
        if (s.current_room_oid == room_oid) {
            const bool was_in_game = s.in_game;
            s.current_room_oid = 0;
            s.in_game = false;
            s.pending_leaves.clear();
            if (!was_in_game) {
                send_reliable(s, 0u, 0u, 0x05u, s.user_id, push_destroy);
            }
        }
    }
}

void SnapService::deliver_or_queue_room_leave(SnapSession& peer_sess, std::uint32_t departed_uid) {
    if (peer_sess.in_game) {
        if (std::find(peer_sess.pending_leaves.begin(), peer_sess.pending_leaves.end(), departed_uid) ==
            peer_sess.pending_leaves.end()) {
            peer_sess.pending_leaves.push_back(departed_uid);
        }
        return;
    }
    std::vector<std::uint8_t> left4;
    append_u32_be(left4, departed_uid);
    send_reliable(peer_sess, 0u, 0u, 0x07u, departed_uid, left4);
}

void SnapService::broadcast_lobby_room_created(std::uint32_t channel_oid,
                                               std::uint32_t actor_uid,
                                               const GameRoom& room) {
    if (channel_oid == 0) return;
    std::vector<std::uint8_t> entry36;
    append_room_or_chan_entry36(entry36,
                                room.name,
                                static_cast<std::uint32_t>(room.members.size()),
                                room.flags,
                                room.room_stat,
                                room.max_players,
                                room.room_oid);
    for (auto& [sid, peer] : sessions_) {
        if (peer.user_id == actor_uid) continue;
        if (peer.current_channel_oid == channel_oid && peer.current_room_oid == 0 && !peer.in_game) {
            send_reliable(peer, kFlagChanScope, 0u, 0x04u, actor_uid, entry36);
        }
    }
}

void SnapService::broadcast_lobby_room_destroyed(std::uint32_t channel_oid,
                                                 std::uint32_t actor_uid,
                                                 std::uint32_t room_oid) {
    if (channel_oid == 0 || room_oid == 0) return;
    std::vector<std::uint8_t> body4;
    append_u32_be(body4, room_oid);
    for (auto& [sid, peer] : sessions_) {
        if (peer.user_id == actor_uid) continue;
        if (peer.current_channel_oid == channel_oid && peer.current_room_oid == 0 && !peer.in_game) {
            send_reliable(peer, kFlagChanScope, 0u, 0x05u, actor_uid, body4);
        }
    }
}

void SnapService::broadcast_f2_area_member_event(std::uint32_t channel_oid,
                                                 std::uint32_t actor_uid,
                                                 bool joined) {
    const AreaChannel* ch = world_.find_channel_by_oid(channel_oid);
    if (!ch || ch->game != GameTitle::File2 || ch->plaza_id == 0) return;

    std::vector<std::uint8_t> payload;
    if (joined) {
        RoomMember m;
        m.user_id = actor_uid;
        if (const SnapSession* actor = find_session_by_user(actor_uid)) {
            m.handle_16 = actor->handle_16;
        }
        if (const AccountRecord* acc = world_.find_account_by_id(actor_uid)) {
            if (m.handle_16.empty()) m.handle_16 = acc->username;
            m.profile = acc->profile;
        }
        append_member_entry264(payload, m);
    } else {
        append_u32_be(payload, actor_uid);
    }

    for (auto& [sid, peer] : sessions_) {
        if (peer.user_id == actor_uid) continue;
        if (peer.current_channel_oid == channel_oid && peer.current_room_oid == 0 && !peer.in_game) {
            send_reliable(peer, kFlagChanScope, 0u, joined ? 0x06u : 0x07u, actor_uid, payload);
        }
    }
}

SnapService::SnapSession* SnapService::find_session_by_user(std::uint32_t user_id) {
    for (auto& [sid, s] : sessions_) {
        if (s.user_id == user_id) return &s;
    }
    return nullptr;
}

SnapService::SnapSession* SnapService::find_session_by_endpoint(std::uint32_t peer_ip, std::uint16_t peer_port) {
    for (auto& [sid, s] : sessions_) {
        if (s.peer_ip == peer_ip && s.peer_port == peer_port) return &s;
    }
    return nullptr;
}

void SnapService::acknowledge_tx_window(SnapSession& sess, std::uint32_t ack_seq) {
    sess.tx_window.erase(
        std::remove_if(sess.tx_window.begin(),
                       sess.tx_window.end(),
                       [&](const RetransmitEntry& e) { return static_cast<std::int32_t>(ack_seq - e.seq) >= 0; }),
        sess.tx_window.end());
}

void SnapService::send_pure_ack(SnapSession& sess, std::uint32_t ack_seq) {
    WirePacket p;
    p.flags = static_cast<std::uint16_t>(kFlagAck | kFlagUnrelNoAck);  // 0x6000 -> wire 0x6010
    p.corr_id = 0;
    p.cmd = 0x00u;
    p.session_id = sess.session_id;
    p.seq = 0;
    p.ack = ack_seq;
    const WirePacket arr[1] = {p};
    udp_.send_to(sess.peer_ip, sess.peer_port, serialize_datagram(arr));
}

void SnapService::send_reliable(SnapSession& sess,
                                std::uint16_t base_flags,
                                std::uint8_t corr_id,
                                std::uint8_t cmd,
                                std::uint32_t hdr_session_or_sender,
                                std::span<const std::uint8_t> payload) {
    WirePacket p;
    p.flags = static_cast<std::uint16_t>((base_flags | kFlagReliable) & ~kFlagUnrelNoAck);
    if (sess.has_rel_rx) {
        p.flags |= kFlagAck;
        p.ack = sess.last_acked_rx_seq;
    }
    p.corr_id = corr_id;
    p.cmd = cmd;
    p.session_id = hdr_session_or_sender;
    p.seq = sess.rel_tx_seq++;
    p.payload.assign(payload.begin(), payload.end());

    const WirePacket arr[1] = {p};
    udp_.send_to(sess.peer_ip, sess.peer_port, serialize_datagram(arr));

    sess.tx_window.push_back(RetransmitEntry{p.seq, std::move(p), steady_millis(), 0});
}

void SnapService::send_unreliable(SnapSession& sess,
                                  std::uint16_t base_flags,
                                  std::uint8_t corr_id,
                                  std::uint8_t cmd,
                                  std::uint32_t hdr_session_or_sender,
                                  std::span<const std::uint8_t> payload) {
    WirePacket p;
    p.flags = static_cast<std::uint16_t>((base_flags | kFlagUnrelNoAck) & ~kFlagReliable);
    if (sess.has_rel_rx) {
        p.flags |= kFlagAck;
        p.ack = sess.last_acked_rx_seq;
    }
    p.corr_id = corr_id;
    p.cmd = cmd;
    p.session_id = hdr_session_or_sender;
    p.seq = sess.unrel_tx_seq++;
    p.payload.assign(payload.begin(), payload.end());

    const WirePacket arr[1] = {p};
    udp_.send_to(sess.peer_ip, sess.peer_port, serialize_datagram(arr));
}

void SnapService::send_async_reply(SnapSession& sess,
                                   std::uint16_t scope_flags,
                                   std::uint8_t corr_id,
                                   std::uint32_t subcmd,
                                   std::span<const std::uint32_t> extra_u32_be) {
    std::vector<std::uint8_t> body;
    body.reserve(4u + extra_u32_be.size() * 4u);
    append_u32_be(body, subcmd);
    for (std::uint32_t w : extra_u32_be) append_u32_be(body, w);
    send_reliable(sess, scope_flags, corr_id, 0x28u, sess.session_id, body);
}

void SnapService::send_async_error(SnapSession& sess,
                                   std::uint16_t scope_flags,
                                   std::uint8_t corr_id,
                                   std::uint32_t subcmd,
                                   std::uint32_t error_code) {
    std::vector<std::uint8_t> body;
    append_u32_be(body, subcmd);
    append_u32_be(body, error_code);
    send_reliable(sess, scope_flags, corr_id, 0x27u, sess.session_id, body);
}

void SnapService::send_mcsls_to_session(std::uint32_t snap_session_id,
                                        std::uint32_t sender_user_id,
                                        bool reliable,
                                        std::span<const std::uint8_t> inner_mcsls_frame) {
    auto it = sessions_.find(snap_session_id);
    if (it == sessions_.end()) return;
    if (reliable) {
        // 0xA000 = Reliable room-scope broadcast (kFlagReliable, no 0x1000, no 0x0400)
        send_reliable(it->second, 0u, 0u, 0x0Fu, sender_user_id, inner_mcsls_frame);
    } else {
        send_unreliable(it->second, 0u, 0u, 0x0Fu, sender_user_id, inner_mcsls_frame);
    }
}

void SnapService::handle_datagram(std::uint32_t peer_ip,
                                  std::uint16_t peer_port,
                                  std::span<const std::uint8_t> bytes) {
    const auto pkts = parse_datagram(bytes);
    if (!pkts) {
        if (log_ && opts_.verbose_wire_log) {
            log_("[snap] dropped malformed UDP datagram from " + format_ipv4(peer_ip) + ":" +
                 std::to_string(peer_port) + " (" + std::to_string(bytes.size()) + "B)");
        }
        return;
    }

    for (const WirePacket& pkt : *pkts) {
        if (log_ && opts_.verbose_wire_log && pkt.cmd != 0x00u && pkt.cmd != 0x14u) {
            char desc[160];
            std::snprintf(desc,
                          sizeof(desc),
                          "[snap] RX %s:%u cmd=0x%02X flags=0x%04X corr=%u sid=0x%08X seq=%u ack=%u len=%zu ",
                          format_ipv4(peer_ip).c_str(),
                          peer_port,
                          pkt.cmd,
                          pkt.flags,
                          pkt.corr_id,
                          pkt.session_id,
                          pkt.seq,
                          pkt.ack,
                          pkt.payload.size());
            log_(std::string(desc) + hex_preview(pkt.payload, 24));
        }

        if (pkt.cmd == 0x2Cu) {
            handle_auth_request(peer_ip, peer_port, pkt);
            continue;
        }
        if (pkt.cmd == 0x41u) {
            handle_auth_challenge_reply(peer_ip, peer_port, pkt);
            continue;
        }
        if (pkt.cmd == 0x01u) {
            handle_ticket_login(peer_ip, peer_port, pkt);
            continue;
        }

        SnapSession* sess = nullptr;
        if (auto sit = sessions_.find(pkt.session_id); sit != sessions_.end()) {
            sess = &sit->second;
            sess->peer_ip = peer_ip;
            sess->peer_port = peer_port;
        } else {
            sess = find_session_by_endpoint(peer_ip, peer_port);
        }
        if (!sess) continue;

        sess->last_seen_ms = steady_millis();
        if ((pkt.flags & kFlagAck) != 0u) {
            acknowledge_tx_window(*sess, pkt.ack);
        }
        if (pkt.cmd == 0x00u) continue;  // Pure ACK

        if ((pkt.flags & kFlagReliable) != 0u) {
            if (pkt.seq < sess->expected_rel_rx_seq) {
                // Duplicate retransmission: re-ACK latest received sequence and ignore duplicate delivery.
                send_pure_ack(*sess, sess->last_acked_rx_seq);
                continue;
            }
            if (pkt.seq - sess->expected_rel_rx_seq <= 1024u) {
                sess->has_rel_rx = true;
                sess->last_acked_rx_seq = pkt.seq;
                sess->expected_rel_rx_seq = pkt.seq + 1u;
            }
            // Always send immediate ACK (and piggyback on any synchronous response) so kkClient never stalls.
            send_pure_ack(*sess, pkt.seq);
        }

        handle_session_packet(*sess, pkt);
    }
}

void SnapService::handle_auth_request(std::uint32_t peer_ip, std::uint16_t peer_port, const WirePacket& pkt) {
    if (pkt.payload.size() < 40u) return;

    const std::string auth_user = read_fixed_cstr(pkt.payload.data(), 40u);
    std::uint32_t sku_word = 0x0000CAE0u;
    if (pkt.payload.size() >= 0x28u) {
        sku_word = read_u32_be(pkt.payload.data() + 0x24u);
    }
    // Also check offset +0x64 in case a test/SDK caller uses raw 134B layout
    if ((sku_word & 0xFE00u) != 0xCA00u && pkt.payload.size() >= 0x68u) {
        sku_word = read_u32_be(pkt.payload.data() + 0x64u);
    }

    // kkLogin modifies flags via (sku & 0xFFFE) | 0x0100:
    // US F1 0xCAE0 -> 0xCBE0 (& 0xFEFE == 0xCAE0)
    // US F2 0xCA19 -> 0xCB18 (& 0xFEFE == 0xCA18)
    // PAL F2 0xCAF3 -> 0xCBF2 (& 0xFEFE == 0xCAF2)
    const std::uint32_t masked_sku = sku_word & 0xFEFEu;
    GameTitle title = GameTitle::File1;
    ClientRegion region = ClientRegion::NtscU;
    if (masked_sku == 0xCA18u) {
        title = GameTitle::File2;
        region = ClientRegion::NtscU;
    } else if (masked_sku == 0xCAF2u || auth_user.find("@cee-auth") != std::string::npos) {
        title = GameTitle::File2;
        region = ClientRegion::Pal;
    }

    // Look up or auto-provision account. Note that in direct-ticket mode (no 0x40 challenge), kkClient decrypts
    // cmd 0x2D using the password typed on the PS2; if wrong, kkClient detects username mismatch at +0x00!
    // When auto_register_on_login is enabled and user is not registered yet, default password "" or SNAP-SWAN
    // challenge can capture/verify; if account already exists via regweb/API, we encrypt with acc->password!
    AccountRecord* acc = world_.find_account_by_name(auth_user);
    if (!acc && opts_.auto_register_on_login) {
        // Default password to clean username if not pre-registered via regweb, OR use SNAP-SWAN challenge when
        // password isn't known yet? Wait: if a first-time user types ANY password on PS2 without visiting regweb,
        // wait: if we don't know what password they typed on the PS2, encrypting cmd 0x2D with a guessed password
        // would fail Blowfish decryption! Let's check: how can the server know or accept a first-time PS2 user's
        // password if they didn't visit regweb?
        // Look at Stage 2 (cmd 0x40 -> cmd 0x41 -> cmd 0x2D with "SNAP-SWAN"):
        // Wait: in cmd 0x40, server encrypts plain_chal with SHA1(password || nonce) — which ALSO requires knowing
        // password UNLESS: if plain_chal is all zeros or wait — client decrypts enc_chal with SHA1(pass || nonce)
        // and sends back BF_encrypt("SNAP-SWAN", decrypted_chal)! Wait: the server DOES NOT HAVE TO REJECT cmd 0x41
        // for a brand-new account!! When an unknown user logs in for the FIRST time and auto_register_on_login is
        // true, if we send cmd 0x40, the client responds with cmd 0x41 AND switches its Stage-3 key at kk+0x484 to
        // "SNAP-SWAN"!! Then we send cmd 0x2D encrypted with "SNAP-SWAN", and the PS2 logs in with ANY password on
        // first boot with ZERO regweb step needed!!
        acc = world_.register_or_update_account(auth_user, "");
        if (acc && opts_.account_db_callback) {
            opts_.account_db_callback(acc->username, "", true);
        }
    }

    if (!acc || acc->banned) {
        // Send cmd 0x2E Auth Error (err_code = 0x13)
        std::vector<std::uint8_t> err_body;
        append_u16_be(err_body, udp_.port());
        append_u16_be(err_body, 0u);
        append_u32_be(err_body, 0x13u);
        WirePacket ep;
        ep.flags = static_cast<std::uint16_t>(kFlagUnrelNoAck | kFlagChanScope);  // 0x3000
        ep.cmd = 0x2Eu;
        ep.payload = std::move(err_body);
        const WirePacket arr[1] = {ep};
        udp_.send_to(peer_ip, peer_port, serialize_datagram(arr));
        return;
    }

    PendingAuth pending;
    pending.user_id = acc->user_id;
    pending.auth_user = auth_user;
    pending.clean_user = acc->username;
    pending.password = acc->password;
    pending.game = title;
    pending.region = region;
    pending.created_ms = steady_millis();
    for (std::size_t i = 0; i < 16; ++i) {
        pending.nonce[i] = static_cast<std::uint8_t>(0x31u + i);
        pending.plain_chal[i] = static_cast<std::uint8_t>(0xA0u + i);
    }

    char tbuf[33];
    std::snprintf(tbuf, sizeof(tbuf), "UNET-%08X-%08X", acc->user_id, static_cast<unsigned>(pending.created_ms & 0xFFFFFFFFu));
    const std::string tstr(tbuf);
    pending.ticket.assign(tstr.begin(), tstr.end());
    pending_tickets_[tstr] = pending;

    // Use cmd 0x40 ("SNAP-SWAN") challenge whenever:
    //  a) opts_.snap_use_challenge is enabled, OR
    //  b) the auto-created account has an empty stored password (so first-time PCSX2 login works with ANY password!).
    if (opts_.snap_use_challenge || acc->password.empty()) {
        pending_auth_by_ep_[endpoint_key(peer_ip, peer_port)] = pending;

        std::vector<std::uint8_t> chal_plain(0x114u, 0u);  // 276 bytes (pad to 280 = multiple of 8? Wait: 276 is 34*8 + 4; check 8-byte blocks)
        write_u32_be(chal_plain.data() + 0x00u, udp_.port());
        write_u32_be(chal_plain.data() + 0x04u, 16u);
        std::memcpy(chal_plain.data() + 0x08u, pending.nonce.data(), 16u);
        write_u32_be(chal_plain.data() + 0x90u, 16u);

        std::array<std::uint8_t, 16> enc_chal = pending.plain_chal;
        if (!acc->password.empty()) {
            std::vector<std::uint8_t> sha_in(acc->password.begin(), acc->password.end());
            sha_in.insert(sha_in.end(), pending.nonce.begin(), pending.nonce.end());
            const auto digest = sha1_digest(sha_in);
            Blowfish bf_pw(digest);
            bf_pw.encrypt_ecb(enc_chal);
        }
        std::memcpy(chal_plain.data() + 0x94u, enc_chal.data(), 16u);

        Blowfish bf_swan("SNAP-SWAN");
        bf_swan.encrypt_ecb(chal_plain);  // Encrypts first 272 bytes (34 blocks of 8B; trailing 4B untouched, matching BF_ecb loop)

        WirePacket cp;
        cp.flags = static_cast<std::uint16_t>(kFlagUnrelNoAck | kFlagChanScope);  // 0x3000
        cp.corr_id = 0;
        cp.cmd = 0x40u;
        cp.payload = std::move(chal_plain);
        const WirePacket arr[1] = {cp};
        udp_.send_to(peer_ip, peer_port, serialize_datagram(arr));
        return;
    }

    send_auth_ticket(peer_ip, peer_port, pending, acc->password);
}

void SnapService::handle_auth_challenge_reply(std::uint32_t peer_ip, std::uint16_t peer_port, const WirePacket& pkt) {
    const auto key = endpoint_key(peer_ip, peer_port);
    auto it = pending_auth_by_ep_.find(key);
    if (it == pending_auth_by_ep_.end() || pkt.payload.size() < 0x88u) return;

    // ACK reliable cmd 0x41 (seq = 0)
    if ((pkt.flags & kFlagReliable) != 0u) {
        WirePacket ack;
        ack.flags = static_cast<std::uint16_t>(kFlagAck | kFlagUnrelNoAck);
        ack.cmd = 0x00u;
        ack.ack = pkt.seq;
        const WirePacket ack_arr[1] = {ack};
        udp_.send_to(peer_ip, peer_port, serialize_datagram(ack_arr));
    }

    const PendingAuth pending = it->second;
    pending_auth_by_ep_.erase(it);

    if (!pending.password.empty()) {
        std::vector<std::uint8_t> dec(pkt.payload.begin(), pkt.payload.end());
        Blowfish bf_swan("SNAP-SWAN");
        bf_swan.decrypt_ecb(dec);
        const std::uint32_t clen = read_u32_be(dec.data());
        if (clen != 16u || std::memcmp(dec.data() + 4u, pending.plain_chal.data(), 16u) != 0) {
            std::vector<std::uint8_t> err_body;
            append_u16_be(err_body, udp_.port());
            append_u16_be(err_body, 0u);
            append_u32_be(err_body, 0x13u);
            WirePacket ep;
            ep.flags = static_cast<std::uint16_t>(kFlagUnrelNoAck | kFlagChanScope);
            ep.cmd = 0x2Eu;
            ep.payload = std::move(err_body);
            const WirePacket arr[1] = {ep};
            udp_.send_to(peer_ip, peer_port, serialize_datagram(arr));
            return;
        }
    }

    // After cmd 0x40/0x41, kkClient replaces kk+0x484 with "SNAP-SWAN" for Stage 3 decryption!
    send_auth_ticket(peer_ip, peer_port, pending, "SNAP-SWAN");
}

void SnapService::send_auth_ticket(std::uint32_t peer_ip,
                                   std::uint16_t peer_port,
                                   const PendingAuth& pending,
                                   std::string_view bf_key) {
    // 320-byte (0x140 = 40 * 8B) SnapAuthTicketPlain
    std::vector<std::uint8_t> plain(0x140u, 0u);
    write_fixed_cstr(plain.data() + 0x00u, 40u, pending.auth_user);
    write_u32_be(plain.data() + 0x28u, public_ip_host_);
    write_u32_be(plain.data() + 0x2Cu, udp_.port());
    write_u32_be(plain.data() + 0x30u, udp_.port());
    const std::uint32_t tlen = static_cast<std::uint32_t>(std::min<std::size_t>(pending.ticket.size(), 220u));
    write_u32_be(plain.data() + 0x34u, tlen);
    write_u32_be(plain.data() + 0x38u, pending.user_id);
    std::memcpy(plain.data() + 0x3Cu, pending.ticket.data(), tlen);

    Blowfish bf(bf_key);
    bf.encrypt_ecb(plain);

    WirePacket tp;
    tp.flags = static_cast<std::uint16_t>(kFlagUnrelNoAck | kFlagChanScope);  // 0x3000
    tp.corr_id = 0;
    tp.cmd = 0x2Du;
    tp.payload = std::move(plain);
    const WirePacket arr[1] = {tp};
    udp_.send_to(peer_ip, peer_port, serialize_datagram(arr));
}

void SnapService::handle_ticket_login(std::uint32_t peer_ip, std::uint16_t peer_port, const WirePacket& pkt) {
    // Support 550B (0x226, 240B profile) & File 2 310B (0x136, 0B profile credential-check) retail PS2 cmd 0x01
    // layouts, as well as synthetic test layouts.
    std::string ticket_str;
    std::string handle_16;
    std::array<std::uint8_t, 240> init_profile{};
    bool has_init_profile = false;

    const std::uint32_t retail_prof_len = (pkt.payload.size() >= 0x10u) ? read_u32_be(pkt.payload.data() + 4u) : 0xFFFFFFFFu;
    const std::uint32_t retail_vendor = (pkt.payload.size() >= 0x10u) ? read_u32_be(pkt.payload.data() + 8u) : 0u;
    if (pkt.payload.size() >= 0x128u &&
        ((retail_prof_len == 240u && pkt.payload.size() >= 0x218u) ||
         (retail_prof_len == 0u && retail_vendor == 100u))) {
        // Retail PS2 Outbreak (SLUS_207.65 / SLUS_209.84 kkLogin 0x001E0DF0..0x001E0F70 + kkSendAuthTicket 0x001DC400):
        //   +0x00..+0x03: u32 host
        //   +0x04..+0x07: u32_be init_profile_len (240 in lobby login, 0 in File 2 credential check)
        //   +0x08..+0x0B: u32_be vendor (100)
        //   +0x0C..+0x0D: u16_be port
        //   +0x0E..+0x0F: u16_be subvendor
        //   +0x10..+0x1F: char handle_16[16]
        //   +0x20..+0x23: u32_be sku_word
        //   +0x24..+0x27: u32_be ticket_len
        //   +0x28..+0x127: u8 ticket[256]
        //   +0x128..+0x217: u8 init_profile[240] (present when init_profile_len == 240)
        //   +0x128+len..+13: 14B TLV ("RM", "CL")
        handle_16 = strip_snap_handle_dashes(read_fixed_cstr(pkt.payload.data() + 0x10u, 16u));
        const std::uint32_t raw_tlen = read_u32_be(pkt.payload.data() + 0x24u);
        if (raw_tlen > 0u && raw_tlen <= 256u) {
            ticket_str.assign(reinterpret_cast<const char*>(pkt.payload.data() + 0x28u), raw_tlen);
        }
        if (retail_prof_len == 240u && pkt.payload.size() >= 0x218u) {
            std::memcpy(init_profile.data(), pkt.payload.data() + 0x128u, 240u);
            has_init_profile = true;
        }

        if (log_ && opts_.verbose_wire_log) {
            log_("[snap] cmd=0x01 retail prof_len=" + std::to_string(retail_prof_len) +
                 " handle=" + handle_16 + " tlen=" + std::to_string(raw_tlen) + " ticket=" + ticket_str);
        }
        if (ticket_str.empty() || pending_tickets_.find(ticket_str) == pending_tickets_.end()) {
            const std::string_view full(reinterpret_cast<const char*>(pkt.payload.data()), pkt.payload.size());
            for (const auto& [tkey, p] : pending_tickets_) {
                if (full.find(tkey) != std::string_view::npos || p.clean_user == handle_16) {
                    ticket_str = tkey;
                    break;
                }
            }
        }
    } else if (pkt.payload.size() >= 0x210u) {
        const std::uint32_t tlen = std::min<std::uint32_t>(read_u32_be(pkt.payload.data()), 260u);
        ticket_str.assign(reinterpret_cast<const char*>(pkt.payload.data() + 4u), tlen);
        handle_16 = strip_snap_handle_dashes(read_fixed_cstr(pkt.payload.data() + 0x110u, 16u));
        std::memcpy(init_profile.data(), pkt.payload.data() + 0x120u, 240u);
        has_init_profile = true;
    } else if (pkt.payload.size() >= 0x128u) {
        const std::uint32_t tlen = std::min<std::uint32_t>(read_u32_be(pkt.payload.data() + 0x48u), 220u);
        if (0x4Cu + tlen <= pkt.payload.size()) {
            ticket_str.assign(reinterpret_cast<const char*>(pkt.payload.data() + 0x4Cu), tlen);
        }
    }

    auto tit = pending_tickets_.find(ticket_str);
    if (tit == pending_tickets_.end()) return;
    const PendingAuth pending = tit->second;
    pending_tickets_.erase(tit);

    AccountRecord* acc = world_.find_account_by_id(pending.user_id);
    if (!acc || acc->banned) return;
    if (has_init_profile) acc->profile = init_profile;

    // Remove any stale session for the same user_id
    if (SnapSession* old = find_session_by_user(acc->user_id)) {
        if (old->current_room_oid != 0) world_.leave_room(old->current_room_oid, acc->user_id);
        sessions_.erase(old->session_id);
    }

    // Create fresh SnapSession with rel_tx_seq = 0, expected_rel_rx_seq = 0 (matches kkSendAuthTicket reset!)
    SnapSession sess;
    sess.session_id = next_session_id_++;
    sess.user_id = acc->user_id;
    sess.username = acc->username;
    sess.handle_16 = handle_16.empty() ? acc->username : handle_16;
    sess.game = pending.game;
    sess.region = pending.region;
    sess.peer_ip = peer_ip;
    sess.peer_port = peer_port;
    sess.created_ms = steady_millis();
    sess.last_seen_ms = sess.created_ms;

    const std::uint32_t sid = sess.session_id;
    auto [sit, _] = sessions_.emplace(sid, std::move(sess));

    if (log_) {
        log_("[snap] login OK user=" + sit->second.username + " uid=" + std::to_string(sit->second.user_id) +
             " game=" + game_module_id(sit->second.game) + " sid=0x" + std::to_string(sid));
    }

    // Send cmd 0x29 SessionBind + LoginComplete (reliable seq = 0, flags = 0xB000, 12B)
    std::vector<std::uint8_t> bind_body;
    append_u32_be(bind_body, udp_.port());
    append_u32_be(bind_body, 1u);
    append_u32_be(bind_body, sid);
    send_reliable(sit->second, kFlagChanScope, 0u, 0x29u, sid, bind_body);
}

void SnapService::handle_session_packet(SnapSession& sess, const WirePacket& pkt) {
    const std::uint8_t cmd = static_cast<std::uint8_t>(pkt.cmd & 0x7Fu);

    switch (cmd) {
    case 0x02u: {  // Logout
        if (sess.current_room_oid != 0) {
            const std::uint32_t old_rm = sess.current_room_oid;
            std::uint32_t rm_chan = sess.current_channel_oid;
            std::vector<std::uint32_t> notify_uids;
            if (const GameRoom* rm = world_.find_room_by_oid(old_rm)) {
                rm_chan = rm->channel_oid;
                for (const auto& m : rm->members) {
                    if (m.user_id != sess.user_id && m.transport == TransportKind::SnapUdp) {
                        notify_uids.push_back(m.user_id);
                    }
                }
            }
            const bool destroyed = world_.leave_room(old_rm, sess.user_id);
            sess.current_room_oid = 0;
            for (std::uint32_t uid : notify_uids) {
                if (SnapSession* ps = find_session_by_user(uid)) {
                    deliver_or_queue_room_leave(*ps, sess.user_id);
                }
            }
            if (destroyed && rm_chan != 0) {
                broadcast_lobby_room_destroyed(rm_chan, sess.user_id, old_rm);
            }
        }
        if (sess.game == GameTitle::File2 && sess.current_channel_oid != 0) {
            broadcast_f2_area_member_event(sess.current_channel_oid, sess.user_id, false);
        }
        const std::uint32_t ex[1] = {0u};
        send_async_reply(sess, 0u, pkt.corr_id, 0x01u, ex);
        sessions_.erase(sess.session_id);
        return;
    }

    case 0x14u: {  // RTT Ping Probe -> Suppress echo while GAME.BIN overwrites NETWK.BIN callback slot 40!
        if (!sess.in_game) {
            send_unreliable(sess, 0u, pkt.corr_id, 0x14u, sess.session_id, pkt.payload);
        }
        return;
    }

    case 0x0Cu: {  // Save Persistent Profile (240B)
        if (AccountRecord* acc = world_.find_account_by_id(sess.user_id)) {
            const std::size_t n = std::min<std::size_t>(pkt.payload.size(), acc->profile.size());
            std::memcpy(acc->profile.data(), pkt.payload.data(), n);
            if (sess.current_room_oid != 0) {
                if (GameRoom* rm = world_.find_room_by_oid(sess.current_room_oid)) {
                    for (auto& m : rm->members) {
                        if (m.user_id == sess.user_id) m.profile = acc->profile;
                    }
                }
            }
        }
        const std::uint32_t ex[1] = {0u};
        send_async_reply(sess, 0u, pkt.corr_id, 0x0Cu, ex);
        return;
    }

    case 0x43u: {  // Load Persistent Profile -> direct cmd = 0x43 (252B)
        const std::uint32_t target_uid =
            (pkt.payload.size() >= 4u) ? read_u32_be(pkt.payload.data()) : sess.user_id;
        const AccountRecord* acc = world_.find_account_by_id(target_uid);
        std::vector<std::uint8_t> out;
        append_u32_be(out, target_uid);
        append_u32_be(out, 0u);
        append_u32_be(out, 0xF0u);
        if (acc) {
            out.insert(out.end(), acc->profile.begin(), acc->profile.end());
        } else {
            out.resize(out.size() + 0xF0u, 0u);
        }
        send_reliable(sess, 0u, 0u, 0x43u, sess.session_id, out);
        return;
    }

    case 0x48u:    // Search SNAP Channels by Filter -> direct cmd = 0x48 (36B entries, <= 24/page)
    case 0x49u: {  // Search SNAP Rooms by Filter -> direct cmd = 0x49 (40B entries, <= 21 rows, STAT bitmask)
        std::uint32_t max_results = 64u;
        std::uint8_t crit_count = 0u;
        if (pkt.payload.size() >= 8u) {
            max_results = std::max<std::uint32_t>(1u, read_u32_be(pkt.payload.data()));
            crit_count = pkt.payload[4];
        }

        std::optional<std::uint32_t> target_oid;
        std::optional<std::uint32_t> parent_loid;
        std::vector<std::pair<std::uint32_t, std::uint32_t>> stat_masks;  // (mask, expected)
        std::string exact_name;
        std::string min_name;
        std::string max_name;

        std::size_t off = 8u;
        for (std::uint8_t i = 0; i < crit_count && off + 5u <= pkt.payload.size(); ++i) {
            const std::uint32_t tag = read_u32_be(pkt.payload.data() + off);
            const std::uint8_t op = pkt.payload[off + 4u];
            const std::uint8_t ctype = static_cast<std::uint8_t>(op >> 5);
            if (ctype == 0u && off + 9u <= pkt.payload.size()) {
                const std::uint32_t v = read_u32_be(pkt.payload.data() + off + 5u);
                if (tag == kFourccOid) target_oid = v;
                else if (tag == kFourccLoid) parent_loid = v;
                else if (tag == kFourccStat) stat_masks.emplace_back(0xFFFFFFFFu, v);
                off += 9u;
            } else if (ctype == 1u && off + 13u <= pkt.payload.size()) {
                if (tag == kFourccStat) {
                    const std::uint32_t mask = read_u32_be(pkt.payload.data() + off + 5u);
                    const std::uint32_t expected = read_u32_be(pkt.payload.data() + off + 9u);
                    stat_masks.emplace_back(mask, expected);
                }
                off += 13u;
            } else if (ctype == 2u && off + 21u <= pkt.payload.size()) {
                const std::string s = read_fixed_cstr(pkt.payload.data() + off + 5u, 16u);
                if (tag == kFourccName) {
                    const std::uint8_t cmp = static_cast<std::uint8_t>(op & 0x1Fu);
                    if (cmp == 1u) exact_name = s;       // 0x41 'A' ==
                    else if (cmp == 4u) min_name = s;    // 0x44 'D' >=
                    else if (cmp == 6u) max_name = s;    // 0x46 'F' <=
                }
                off += 21u;
            } else {
                break;
            }
        }

        if (cmd == 0x48u) {
            const auto chans = world_.search_snap_channels(sess.game, target_oid, exact_name, min_name, max_name);
            const std::size_t total = std::min<std::size_t>(chans.size(), max_results);
            if (total == 0u) {
                std::vector<std::uint8_t> out;
                append_u32_be(out, 0u);
                append_u32_be(out, 0u);
                append_u32_be(out, 0u);
                send_reliable(sess, kFlagChanScope, 0u, 0x48u, sess.session_id, out);
            } else {
                // 12B list hdr + 24 * 36B = 876B (exact 896B kkClient UDP datagram cap!)
                for (std::size_t start = 0; start < total; start += 24u) {
                    const std::size_t cnt = std::min<std::size_t>(24u, total - start);
                    const bool more_pages = (start + cnt < total);
                    std::vector<std::uint8_t> out;
                    append_u32_be(out, 0u);
                    append_u32_be(out, static_cast<std::uint32_t>(total));
                    append_u32_be(out, static_cast<std::uint32_t>(cnt));
                    for (std::size_t i = 0; i < cnt; ++i) {
                        const AreaChannel& ch = *chans[start + i];
                        const std::uint32_t users_in_chan = channel_population(ch);
                        append_room_or_chan_entry36(out, ch.snap_name, users_in_chan, 0u, 0u, ch.max_users, ch.channel_oid);
                    }
                    send_reliable(sess, kFlagChanScope, more_pages ? 1u : 0u, 0x48u, sess.session_id, out);
                }
            }
        } else {
            std::vector<const GameRoom*> cand_rooms;
            if (target_oid) {
                if (const GameRoom* r = world_.find_room_by_oid(*target_oid)) cand_rooms.push_back(r);
            } else {
                const std::uint32_t chan = parent_loid.value_or(sess.current_channel_oid);
                cand_rooms = world_.list_rooms_in_channel(chan, false);
            }

            std::vector<const GameRoom*> rooms;
            for (const GameRoom* r : cand_rooms) {
                if (!exact_name.empty() && r->name != exact_name) continue;
                if (!min_name.empty() && r->name < min_name) continue;
                if (!max_name.empty() && r->name > max_name) continue;
                bool stat_ok = true;
                for (const auto& [mask, expected] : stat_masks) {
                    if ((r->room_stat & mask) != expected) {
                        stat_ok = false;
                        break;
                    }
                }
                if (!stat_ok) continue;
                rooms.push_back(r);
            }

            // cmd 0x49 uses 40-byte entries, unpaged, capped at <= 21 rows (12 + 21 * 40 = 852B <= 876B!)
            const std::size_t cnt = std::min<std::size_t>(std::min<std::size_t>(rooms.size(), max_results), 21u);
            std::vector<std::uint8_t> out;
            append_u32_be(out, 0u);
            append_u32_be(out, static_cast<std::uint32_t>(cnt));
            append_u32_be(out, static_cast<std::uint32_t>(cnt));
            for (std::size_t i = 0; i < cnt; ++i) {
                const GameRoom& r = *rooms[i];
                append_room_search_entry40(out,
                                           r.name,
                                           static_cast<std::uint32_t>(r.members.size()),
                                           r.flags,
                                           r.room_stat,
                                           r.max_players,
                                           r.room_oid);
            }
            send_reliable(sess, kFlagChanScope, 0u, 0x49u, sess.session_id, out);
        }
        return;
    }

    case 0x06u: {  // Join Channel (0x1000 set) vs Join Room (0x1000 clear)
        const bool is_channel = (pkt.flags & kFlagChanScope) != 0u;
        if (pkt.payload.size() < 4u) return;
        const std::uint32_t target_oid = read_u32_be(pkt.payload.data());

        if (is_channel) {
            const AreaChannel* ch = world_.find_channel_by_oid(target_oid);
            if (!ch) {
                send_async_error(sess, kFlagChanScope, pkt.corr_id, 0x06u, 1u);
                return;
            }
            const std::uint32_t prev_ch = sess.current_channel_oid;
            // Clean up any stale room membership if the client backed out to Area/Server Select without cmd 0x07 Rm.
            if (sess.current_room_oid != 0) {
                const std::uint32_t stale_rm = sess.current_room_oid;
                std::uint32_t rm_chan = prev_ch;
                sess.current_room_oid = 0;
                sess.in_game = false;
                sess.pending_leaves.clear();
                std::vector<std::uint32_t> notify_uids;
                if (const GameRoom* rm = world_.find_room_by_oid(stale_rm)) {
                    rm_chan = rm->channel_oid;
                    for (const auto& m : rm->members) {
                        if (m.user_id != sess.user_id && m.transport == TransportKind::SnapUdp) {
                            notify_uids.push_back(m.user_id);
                        }
                    }
                }
                const bool destroyed = world_.leave_room(stale_rm, sess.user_id);
                for (std::uint32_t uid : notify_uids) {
                    if (SnapSession* ps = find_session_by_user(uid)) {
                        deliver_or_queue_room_leave(*ps, sess.user_id);
                    }
                }
                if (destroyed && rm_chan != 0) {
                    broadcast_lobby_room_destroyed(rm_chan, sess.user_id, stale_rm);
                }
            }
            if (prev_ch != 0 && prev_ch != target_oid && sess.game == GameTitle::File2) {
                broadcast_f2_area_member_event(prev_ch, sess.user_id, false);
            }
            sess.current_channel_oid = target_oid;
            const std::uint32_t cur_users = channel_population(*ch);
            const std::uint32_t ex[4] = {target_oid, cur_users, ch->max_users, 0u};
            send_async_reply(sess, kFlagChanScope, pkt.corr_id, 0x06u, ex);
            if (prev_ch != target_oid && sess.game == GameTitle::File2 && ch->plaza_id > 0) {
                broadcast_f2_area_member_event(target_oid, sess.user_id, true);
            }
            return;
        }

        // Join Room (flags = 0xA000, payload: [u32_be room_oid][u32_be flags][char pass[16]])
        std::string pass;
        if (pkt.payload.size() >= 24u) {
            pass = read_fixed_cstr(pkt.payload.data() + 8u, 16u);
        }
        RoomMember joiner;
        joiner.user_id = sess.user_id;
        joiner.transport = TransportKind::SnapUdp;
        joiner.region = sess.region;
        joiner.handle_16 = sess.handle_16;
        joiner.transport_conn_id = sess.session_id;
        if (const AccountRecord* acc = world_.find_account_by_id(sess.user_id)) {
            joiner.profile = acc->profile;
        }

        const auto st = world_.join_room(target_oid, pass, joiner);
        if (st != WorldState::JoinRoomStatus::Ok) {
            const std::uint32_t err = (st == WorldState::JoinRoomStatus::Full) ? 0x0Fu : 0x10u;
            send_async_error(sess, 0u, pkt.corr_id, 0x06u, err);
            return;
        }

        sess.current_room_oid = target_oid;
        const GameRoom* rm = world_.find_room_by_oid(target_oid);
        const std::uint32_t ex[4] = {
            target_oid,
            rm ? static_cast<std::uint32_t>(rm->members.size()) : 1u,
            rm ? rm->max_players : 4u,
            rm ? rm->room_stat : 0u,
        };
        send_async_reply(sess, 0u, pkt.corr_id, 0x06u, ex);

        // Notify existing non-in_game SNAP peers in room via cmd 0x06 Push (264B, hdr.session_id = joiner.user_id)
        if (rm) {
            std::vector<std::uint8_t> push264;
            append_member_entry264(push264, joiner);
            for (const auto& m : rm->members) {
                if (m.user_id != sess.user_id && m.transport == TransportKind::SnapUdp) {
                    if (SnapSession* peer_sess = find_session_by_user(m.user_id); peer_sess && !peer_sess->in_game) {
                        send_reliable(*peer_sess, 0u, 0u, 0x06u, sess.user_id, push264);
                    }
                }
            }
        }
        return;
    }

    case 0x07u: {  // Leave Channel (0x1000 set) or Leave Room (0x1000 clear)
        const bool is_channel = (pkt.flags & kFlagChanScope) != 0u;
        if (is_channel) {
            const std::uint32_t old_ch = sess.current_channel_oid;
            sess.current_channel_oid = 0;
            const std::uint32_t ex[1] = {old_ch};
            send_async_reply(sess, kFlagChanScope, pkt.corr_id, 0x07u, ex);
            if (old_ch != 0 && sess.game == GameTitle::File2) {
                broadcast_f2_area_member_event(old_ch, sess.user_id, false);
            }
            return;
        }
        const std::uint32_t old_rm = sess.current_room_oid;
        sess.current_room_oid = 0;
        sess.in_game = false;
        sess.pending_leaves.clear();
        if (old_rm != 0) {
            std::vector<std::uint32_t> notify_uids;
            std::uint32_t rm_chan = sess.current_channel_oid;
            if (const GameRoom* rm = world_.find_room_by_oid(old_rm)) {
                rm_chan = rm->channel_oid;
                for (const auto& m : rm->members) {
                    if (m.user_id != sess.user_id && m.transport == TransportKind::SnapUdp) {
                        notify_uids.push_back(m.user_id);
                    }
                }
            }
            const bool destroyed = world_.leave_room(old_rm, sess.user_id);
            for (std::uint32_t uid : notify_uids) {
                if (SnapSession* ps = find_session_by_user(uid)) {
                    deliver_or_queue_room_leave(*ps, sess.user_id);
                }
            }
            if (destroyed && rm_chan != 0) {
                broadcast_lobby_room_destroyed(rm_chan, sess.user_id, old_rm);
            }
        }
        const std::uint32_t ex[1] = {old_rm};
        send_async_reply(sess, 0u, pkt.corr_id, 0x07u, ex);
        return;
    }

    case 0x04u: {  // Create Room (44B: name[16], u32 max, pass[16], u32 flags, u32 stat_init)
        if (pkt.payload.size() < 44u || sess.current_channel_oid == 0) {
            send_async_error(sess, kFlagChanScope, pkt.corr_id, 0x04u, 1u);
            return;
        }
        const std::string name = read_fixed_cstr(pkt.payload.data(), 16u);
        const std::uint32_t max_members = read_u32_be(pkt.payload.data() + 0x10u);
        const std::string pass = read_fixed_cstr(pkt.payload.data() + 0x14u, 16u);
        const std::uint32_t rflags = read_u32_be(pkt.payload.data() + 0x24u);
        const std::uint32_t stat_init = read_u32_be(pkt.payload.data() + 0x28u);

        RoomMember host;
        host.user_id = sess.user_id;
        host.transport = TransportKind::SnapUdp;
        host.region = sess.region;
        host.handle_16 = sess.handle_16;
        host.transport_conn_id = sess.session_id;
        if (const AccountRecord* acc = world_.find_account_by_id(sess.user_id)) {
            host.profile = acc->profile;
        }

        GameRoom* room = world_.create_room(
            sess.game, sess.current_channel_oid, 0, name, pass, max_members, rflags, stat_init, host);
        if (!room) {
            send_async_error(sess, kFlagChanScope, pkt.corr_id, 0x04u, 0x0Fu);
            return;
        }
        sess.current_room_oid = room->room_oid;
        const std::uint32_t ex[2] = {room->room_oid, room->max_players};
        send_async_reply(sess, kFlagChanScope, pkt.corr_id, 0x04u, ex);
        broadcast_lobby_room_created(sess.current_channel_oid, sess.user_id, *room);
        return;
    }

    case 0x05u: {  // Destroy Room (4B: [u32_be room_oid])
        const std::uint32_t roid =
            (pkt.payload.size() >= 4u) ? read_u32_be(pkt.payload.data()) : sess.current_room_oid;
        std::vector<std::uint32_t> notify_uids;
        std::uint32_t rm_chan = sess.current_channel_oid;
        if (const GameRoom* rm = world_.find_room_by_oid(roid)) {
            rm_chan = rm->channel_oid;
            for (const auto& m : rm->members) {
                if (m.user_id != sess.user_id && m.transport == TransportKind::SnapUdp) {
                    notify_uids.push_back(m.user_id);
                }
            }
        }
        world_.destroy_room(roid);
        if (sess.current_room_oid == roid) {
            sess.current_room_oid = 0;
            sess.in_game = false;
            sess.pending_leaves.clear();
        }
        std::vector<std::uint8_t> push_destroy;
        append_u32_be(push_destroy, roid);
        for (std::uint32_t uid : notify_uids) {
            if (SnapSession* ps = find_session_by_user(uid)) {
                const bool was_in_game = ps->in_game;
                if (ps->current_room_oid == roid) {
                    ps->current_room_oid = 0;
                    ps->in_game = false;
                    ps->pending_leaves.clear();
                }
                if (!was_in_game) {
                    send_reliable(*ps, 0u, 0u, 0x05u, sess.user_id, push_destroy);
                }
            }
        }
        const std::uint32_t ex[1] = {roid};
        send_async_reply(sess, 0u, pkt.corr_id, 0x05u, ex);
        broadcast_lobby_room_destroyed(rm_chan, sess.user_id, roid);
        return;
    }

    case 0x08u: {  // Set Room Attribute (retail PS2 8B: [u32_be fourcc][u32_be val], or 12B: [fourcc][len][val])
        if (pkt.payload.size() < 8u || sess.current_room_oid == 0) {
            send_async_error(sess, 0u, pkt.corr_id, 0x08u, 1u);
            return;
        }
        const std::uint32_t fourcc = read_u32_be(pkt.payload.data());
        const std::uint32_t val =
            (pkt.payload.size() >= 12u) ? read_u32_be(pkt.payload.data() + 8u) : read_u32_be(pkt.payload.data() + 4u);
        GameRoom* rm = world_.find_room_by_oid(sess.current_room_oid);
        if (rm) {
            if (fourcc == kFourccStat) {
                WorldState::apply_snap_stat_to_room(*rm, val);
            } else if (fourcc == kFourccMaxi) {
                rm->max_players = std::clamp<std::uint32_t>(val, 1u, 4u);
            }

            // Broadcast cmd 0x08 push (12B: [room_oid, fourcc, val]) to non-in_game SNAP room peers
            std::vector<std::uint8_t> push12;
            append_u32_be(push12, rm->room_oid);
            append_u32_be(push12, fourcc);
            append_u32_be(push12, val);
            for (const auto& m : rm->members) {
                if (m.user_id != sess.user_id && m.transport == TransportKind::SnapUdp) {
                    if (SnapSession* ps = find_session_by_user(m.user_id); ps && !ps->in_game) {
                        send_reliable(*ps, 0u, 0u, 0x08u, sess.user_id, push12);
                    }
                }
            }
        }
        const std::uint32_t ex[3] = {sess.current_room_oid, fourcc, val};
        send_async_reply(sess, 0u, pkt.corr_id, 0x08u, ex);
        return;
    }

    case 0x09u: {  // Get Channel/Room Attr -> direct cmd = 0x09 (12B: [oid, fourcc, val])
        if (pkt.payload.size() < 8u) return;
        const std::uint32_t raw_oid = read_u32_be(pkt.payload.data());
        const std::uint32_t fourcc = read_u32_be(pkt.payload.data() + 4u);
        const bool is_chan = (pkt.flags & kFlagChanScope) != 0u;
        const std::uint32_t resolved_oid =
            raw_oid != 0u ? raw_oid : (is_chan ? sess.current_channel_oid : sess.current_room_oid);
        std::uint32_t val = 0u;
        if (const GameRoom* rm = world_.find_room_by_oid(resolved_oid)) {
            if (fourcc == kFourccStat) val = rm->room_stat;
            else if (fourcc == kFourccMaxi) val = rm->max_players;
            else if (fourcc == kFourccUser) val = static_cast<std::uint32_t>(rm->members.size());
        } else if (const AreaChannel* ch = world_.find_channel_by_oid(resolved_oid)) {
            if (fourcc == kFourccUser) val = channel_population(*ch);
            else if (fourcc == kFourccMaxi) val = ch->max_users;
            else if (fourcc == kFourccStat) val = 0u;
        }
        std::vector<std::uint8_t> out;
        append_u32_be(out, resolved_oid);
        append_u32_be(out, fourcc);
        append_u32_be(out, val);
        const std::uint16_t scope = static_cast<std::uint16_t>(pkt.flags & kFlagChanScope);
        send_reliable(sess, scope, pkt.corr_id, 0x09u, sess.session_id, out);
        return;
    }

    case 0x0Au: {  // Get Member List -> direct cmd = 0x0A (corr = 0, 12 + count * 264B)
        const bool is_chan = (pkt.flags & kFlagChanScope) != 0u;
        std::uint32_t oid = (pkt.payload.size() >= 4u) ? read_u32_be(pkt.payload.data()) : 0u;
        if (oid == 0u) oid = is_chan ? sess.current_channel_oid : sess.current_room_oid;
        std::vector<RoomMember> list;
        if (is_chan) {
            for (const auto& [sid, s] : sessions_) {
                if (s.current_channel_oid != oid) continue;
                RoomMember m;
                m.user_id = s.user_id;
                m.handle_16 = s.handle_16;
                if (const AccountRecord* acc = world_.find_account_by_id(s.user_id)) m.profile = acc->profile;
                list.push_back(std::move(m));
            }
        } else if (const GameRoom* rm = world_.find_room_by_oid(oid)) {
            list = rm->members;
        }

        // Fit within 1023B max SNAP packet (16B hdr + 12B list hdr + 3 * 264B = 820B per page; 4th in 2nd page!)
        if (list.empty()) {
            std::vector<std::uint8_t> out;
            append_u32_be(out, oid);
            append_u32_be(out, 0u);
            append_u32_be(out, 0u);
            send_reliable(sess, static_cast<std::uint16_t>(pkt.flags & kFlagChanScope), 0u, 0x0Au, sess.session_id, out);
            return;
        }
        const std::uint16_t scope = static_cast<std::uint16_t>(pkt.flags & kFlagChanScope);
        for (std::size_t start = 0; start < list.size(); start += 3u) {
            const std::size_t cnt = std::min<std::size_t>(3u, list.size() - start);
            const bool more_pages = (start + cnt < list.size());
            std::vector<std::uint8_t> out;
            append_u32_be(out, oid);
            append_u32_be(out, static_cast<std::uint32_t>(list.size()));
            append_u32_be(out, static_cast<std::uint32_t>(cnt));
            for (std::size_t i = 0; i < cnt; ++i) {
                append_member_entry264(out, list[start + i]);
            }
            send_reliable(sess, scope, more_pages ? 1u : 0u, 0x0Au, sess.session_id, out);
        }
        return;
    }

    case 0x0Bu: {  // List Rooms in Channel -> direct cmd = 0x0B (paginated <= 24 entries/packet -> 876B payload <= 896B datagram!)
        const std::uint32_t chan_oid =
            (pkt.payload.size() >= 4u && read_u32_be(pkt.payload.data()) != 0u) ? read_u32_be(pkt.payload.data())
                                                                                : sess.current_channel_oid;
        const auto rooms = world_.list_rooms_in_channel(chan_oid, false);
        if (rooms.empty()) {
            std::vector<std::uint8_t> out;
            append_u32_be(out, chan_oid);
            append_u32_be(out, 0u);
            append_u32_be(out, 0u);
            send_reliable(sess, kFlagChanScope, 0u, 0x0Bu, sess.session_id, out);
            return;
        }
        for (std::size_t start = 0; start < rooms.size(); start += 24u) {
            const std::size_t cnt = std::min<std::size_t>(24u, rooms.size() - start);
            const bool more_pages = (start + cnt < rooms.size());
            std::vector<std::uint8_t> out;
            append_u32_be(out, chan_oid);
            append_u32_be(out, static_cast<std::uint32_t>(rooms.size()));
            append_u32_be(out, static_cast<std::uint32_t>(cnt));
            for (std::size_t i = 0; i < cnt; ++i) {
                const GameRoom& r = *rooms[start + i];
                append_room_or_chan_entry36(out,
                                            r.name,
                                            static_cast<std::uint32_t>(r.members.size()),
                                            r.flags,
                                            r.room_stat,
                                            r.max_players,
                                            r.room_oid);
            }
            send_reliable(sess, kFlagChanScope, more_pages ? 1u : 0u, 0x0Bu, sess.session_id, out);
        }
        return;
    }

    case 0x0Du: {  // Start / End Game Session (4B: [u32_be param] — 1=start, 0/0xF7E00001/0xF7C00001=return from game)
        const std::uint32_t param = (pkt.payload.size() >= 4u) ? read_u32_be(pkt.payload.data()) : 0u;
        if (param == 1u && sess.current_room_oid != 0) {
            sess.in_game = true;
            sess.pending_leaves.clear();
            world_.start_match(sess.current_room_oid);
            if (GameRoom* rm = world_.find_room_by_oid(sess.current_room_oid)) {
                for (auto& m : rm->members) {
                    if (m.user_id == sess.user_id) m.in_game_connected = true;
                }
                // Push cmd 0x0C game-session state ONLY to room peers not yet inside GAME.BIN!
                // Once delivered, mark peer in_game so subsequent lobby callbacks are suppressed.
                std::vector<std::uint8_t> push12;
                append_u32_be(push12, rm->room_oid);
                append_u32_be(push12, sess.user_id);
                append_u32_be(push12, 1u);
                for (const auto& m : rm->members) {
                    if (m.user_id != sess.user_id && m.transport == TransportKind::SnapUdp) {
                        if (SnapSession* ps = find_session_by_user(m.user_id); ps && !ps->in_game) {
                            send_reliable(*ps, 0u, 0u, 0x0Cu, sess.user_id, push12);
                            ps->in_game = true;
                        }
                    }
                }
            }
        } else {
            sess.in_game = false;
            bool retain_room = true;
            if (sess.current_room_oid != 0) {
                const std::uint32_t finished_rm = sess.current_room_oid;
                std::uint32_t rm_chan = sess.current_channel_oid;
                if (GameRoom* rm = world_.find_room_by_oid(finished_rm)) {
                    rm_chan = rm->channel_oid;
                    for (auto& m : rm->members) {
                        if (m.user_id == sess.user_id) m.in_game_connected = false;
                    }
                    bool any_still_in_game = false;
                    for (const auto& m : rm->members) {
                        if (m.in_game_connected) any_still_in_game = true;
                    }
                    if (!any_still_in_game) {
                        rm->room_stat &= ~0x40000000u;
                        rm->jp_status = 3u;
                        rm->match_started_ms = 0u;
                        rm->departed_members.clear();
                    }
                    // In File 1 Scenario Mode (plaza_id == 1, obms01..obms05), scenarios return to Town/Area lobby.
                    // In File 2 (all Plazas) and File 1 Free Mode (plaza_id == 2, obmf01..obmf20), players STAY in
                    // their waiting room on 0xF7E00001 / 0xF7C00001!
                    if (rm->game == GameTitle::File1 && rm->plaza_id == 1u) {
                        retain_room = false;
                    }
                } else {
                    retain_room = false;
                }

                if ((param == 0xF7E00001u || param == 0xF7C00001u) && !retain_room) {
                    sess.current_room_oid = 0;
                    sess.pending_leaves.clear();
                    const bool destroyed = world_.leave_room(finished_rm, sess.user_id);
                    if (destroyed && rm_chan != 0) {
                        broadcast_lobby_room_destroyed(rm_chan, sess.user_id, finished_rm);
                    }
                }
            }

            // Reply to cmd 0x0D first, then flush any pending_leaves queued while GAME.BIN was active!
            const std::uint32_t ex[1] = {0u};
            send_async_reply(sess, 0u, pkt.corr_id, 0x0Du, ex);
            if (!sess.pending_leaves.empty() && sess.current_room_oid != 0) {
                const auto leaves = std::move(sess.pending_leaves);
                sess.pending_leaves.clear();
                for (std::uint32_t departed_uid : leaves) {
                    std::vector<std::uint8_t> left4;
                    append_u32_be(left4, departed_uid);
                    send_reliable(sess, 0u, 0u, 0x07u, departed_uid, left4);
                }
            } else {
                sess.pending_leaves.clear();
            }
            return;
        }
        const std::uint32_t ex[1] = {0u};
        send_async_reply(sess, 0u, pkt.corr_id, 0x0Du, ex);
        return;
    }

    case 0x25u: {  // Search Users (kkSearchUsers) -> direct cmd = 0x25 (12B hdr + N * 272B, <= 3 rows/page <= 876B)
        const std::string target_h =
            strip_snap_handle_dashes(read_fixed_cstr(pkt.payload.data(), std::min<std::size_t>(16u, pkt.payload.size())));
        const std::uint32_t max_res =
            (pkt.payload.size() >= 20u && read_u32_be(pkt.payload.data() + 16u) > 0u)
                ? read_u32_be(pkt.payload.data() + 16u)
                : 32u;

        struct UserHit {
            std::string name;
            std::uint32_t online = 0;
            std::uint32_t area_oid = 0;
            std::uint32_t room_oid = 0;
            std::array<std::uint8_t, 240> profile{};
        };
        std::vector<UserHit> hits;

        auto ci_eq = [](std::string_view a, std::string_view b) {
            if (a.size() != b.size()) return false;
            for (std::size_t i = 0; i < a.size(); ++i) {
                if (std::tolower(static_cast<unsigned char>(a[i])) !=
                    std::tolower(static_cast<unsigned char>(b[i]))) {
                    return false;
                }
            }
            return true;
        };

        for (const auto& [sid, s] : sessions_) {
            if (!target_h.empty() && !ci_eq(s.handle_16, target_h) && !ci_eq(s.username, target_h)) continue;
            if (target_h.empty() && s.game != sess.game) continue;
            UserHit h;
            h.name = !s.handle_16.empty() ? s.handle_16 : s.username;
            h.online = s.in_game ? 2u : 1u;
            h.area_oid = s.current_channel_oid;
            h.room_oid = s.current_room_oid;
            if (const AccountRecord* acc = world_.find_account_by_id(s.user_id)) h.profile = acc->profile;
            hits.push_back(std::move(h));
            if (hits.size() >= max_res) break;
        }

        if (hits.empty() && !target_h.empty()) {
            if (const AccountRecord* acc = world_.find_account_by_name(target_h)) {
                UserHit h;
                h.name = acc->username;
                h.online = 0u;
                h.area_oid = 0u;
                h.room_oid = 0u;
                h.profile = acc->profile;
                hits.push_back(std::move(h));
            }
        }

        if (hits.empty()) {
            std::vector<std::uint8_t> out;
            append_u32_be(out, 0u);
            append_u32_be(out, 0u);
            append_u32_be(out, 0u);
            send_reliable(sess, kFlagChanScope, 0u, 0x25u, sess.session_id, out);
            return;
        }

        for (std::size_t start = 0; start < hits.size(); start += 3u) {
            const std::size_t cnt = std::min<std::size_t>(3u, hits.size() - start);
            const bool more_pages = (start + cnt < hits.size());
            std::vector<std::uint8_t> out;
            append_u32_be(out, 0u);
            append_u32_be(out, static_cast<std::uint32_t>(hits.size()));
            append_u32_be(out, static_cast<std::uint32_t>(cnt));
            for (std::size_t i = 0; i < cnt; ++i) {
                const auto& h = hits[start + i];
                append_user_search_entry272(out, h.name, h.online, h.area_oid, h.room_oid, h.profile);
            }
            send_reliable(sess, kFlagChanScope, more_pages ? 1u : 0u, 0x25u, sess.session_id, out);
        }
        return;
    }

    case 0x10u: {  // Waiting-Room / Lobby Unicast Relay (CMD_SEND_TARGET): [u32_be target_uid][u32_be zero][msg...]
        if (pkt.payload.size() < 4u) return;
        const std::uint32_t target_uid = read_u32_be(pkt.payload.data());
        if (SnapSession* dst = find_session_by_user(target_uid)) {
            const std::uint16_t extra_flags = static_cast<std::uint16_t>(pkt.flags & (kFlagChanScope | kFlagChatTyped));
            // Suppress lobby/waiting-room unicasts if destination is inside GAME.BIN!
            if (dst->in_game) return;
            std::vector<std::uint8_t> fwd(pkt.payload.begin(), pkt.payload.end());
            if (fwd.size() >= 8u) {
                // Zero target session ID at +4..+7 before forwarding reliably (0x8000 | (flags & 0x1400))
                std::memset(fwd.data() + 4u, 0, 4u);
            }
            // CRITICAL: hdr.session_id MUST be sender's user_id so netwk:0x00583440 identifies sender!
            send_reliable(*dst, extra_flags, 0u, 0x10u, sess.user_id, fwd);
        }
        return;
    }

    case 0x0Fu: {  // Broadcast: Chat (flags & 0x0400) vs In-Game mcsls ((flags & 0x1400) == 0)
        if ((pkt.flags & kFlagChatTyped) != 0u) {
            const bool is_chan_chat = (pkt.flags & kFlagChanScope) != 0u;
            for (auto& [sid, peer] : sessions_) {
                if (peer.user_id == sess.user_id || peer.in_game) continue;
                if (is_chan_chat && peer.current_channel_oid == sess.current_channel_oid &&
                    sess.current_channel_oid != 0) {
                    send_reliable(peer,
                                  static_cast<std::uint16_t>(kFlagChanScope | kFlagChatTyped),
                                  0u,
                                  0x0Fu,
                                  sess.user_id,
                                  pkt.payload);
                } else if (!is_chan_chat && peer.current_room_oid == sess.current_room_oid &&
                           sess.current_room_oid != 0) {
                    send_reliable(peer, kFlagChatTyped, 0u, 0x0Fu, sess.user_id, pkt.payload);
                }
            }
            return;
        }

        // Raw mcsls broadcast -> route through WorldState (delivers to SNAP & cross-region JP TCP peers!)
        if (sess.current_room_oid != 0) {
            const bool is_rel = (pkt.flags & kFlagReliable) != 0u;
            world_.route_from_snap_mcsls(sess.current_room_oid, sess.user_id, is_rel, pkt.payload);
        }
        return;
    }

    default: {
        if (log_ && opts_.verbose_wire_log) {
            log_("[snap] unhandled session cmd=0x" + std::to_string(cmd));
        }
        return;
    }
    }
}

}  // namespace umbrellanet
