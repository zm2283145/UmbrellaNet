// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "umbrellanet/app01_gate.hpp"
#include "umbrellanet/http_portal.hpp"
#include "umbrellanet/jp_service.hpp"
#include "umbrellanet/net_io.hpp"
#include "umbrellanet/snap_service.hpp"
#include "umbrellanet/types.hpp"
#include "umbrellanet/world_state.hpp"

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace umbrellanet {

class UmbrellaNetServer {
public:
    explicit UmbrellaNetServer(ServerOptions opts = {}, LogCallback log = {});
    ~UmbrellaNetServer();

    UmbrellaNetServer(const UmbrellaNetServer&) = delete;
    UmbrellaNetServer& operator=(const UmbrellaNetServer&) = delete;

    // Starts all configured listeners on the calling thread (use poll() in an external event loop).
    bool start(std::string* error = nullptr);

    // Starts all listeners and spawns an internal background polling thread.
    bool start_background(std::string* error = nullptr);

    // Stops background thread (if running) and closes all sockets cleanly.
    void stop();

    // Non-blocking / bounded tick for embedding inside OpenMedius's main loop or standalone loop.
    void poll(int timeout_ms = 5);

    bool is_running() const noexcept { return running_.load(); }
    const ServerOptions& options() const noexcept { return opts_; }
    BoundPorts bound_ports() const;
    ServerSnapshot snapshot() const;
    std::string status_json() const;

    // Direct access to WorldState for administrative actions or test fixtures (guarded internally by mutex).
    AccountRecord* create_or_update_account(std::string_view username, std::string_view password);
    void set_top_infor(std::string f1, std::string f2);
    bool kick_player(std::uint32_t user_id);
    bool close_room(std::uint32_t room_oid);
    bool set_account_banned(std::uint32_t user_id, bool banned);
    bool delete_account(std::uint32_t user_id);
    void clear_rankings(std::optional<GameTitle> game = std::nullopt);
    bool seed_room_item_slot(std::uint32_t room_oid,
                             std::uint8_t slot_index,
                             std::uint16_t item_id,
                             std::int16_t count);

private:
    ServerSnapshot snapshot_locked() const;
    std::string status_json_locked() const;
    bool kick_player_locked(std::uint32_t user_id);
    bool close_room_locked(std::uint32_t room_oid);
    HttpPortal::AdminApiResponse handle_admin_api_locked(std::string_view method,
                                                         std::string_view path,
                                                         std::string_view query,
                                                         std::string_view body);

    ServerOptions opts_;
    LogCallback log_;
    mutable std::mutex mu_;
    std::atomic<bool> running_{false};
    std::atomic<bool> stop_bg_{false};
    std::thread bg_thread_;

    WorldState world_;
    std::unique_ptr<HttpPortal> http_;
    std::unique_ptr<App01Gate> app01_;
    std::unique_ptr<SnapService> snap_;
    std::unique_ptr<JpTitleService> jp_f1_;
    std::unique_ptr<JpTitleService> jp_f2_;
    std::unique_ptr<DnsServer> dns_;
    BoundPorts ports_{};
};

}  // namespace umbrellanet
