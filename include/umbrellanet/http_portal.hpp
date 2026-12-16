// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "umbrellanet/net_io.hpp"
#include "umbrellanet/world_state.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>

namespace umbrellanet {

// HTTP/1.0 & HTTP/1.1 Portal serving:
// - US/PAL in-game mini-browser (/reweb/index.jsp, /reweb/register)
// - JP KDDI MMBB CRS portal (/00000002/CRS-*.jsp for File 1, /00000010/CRS-*.jsp for File 2)
// - Standalone Web Admin Dashboard (/admin) & JSON Admin API (/api/admin/*)
// - /api/status JSON & /healthz
class HttpPortal {
public:
    using StatusJsonProvider = std::function<std::string()>;
    struct AdminApiResponse {
        int status_code = 200;
        std::string body = "{\"ok\":true}";
    };
    using AdminApiHandler = std::function<AdminApiResponse(
        std::string_view method,
        std::string_view path,
        std::string_view query,
        std::string_view body)>;

    HttpPortal(const ServerOptions& opts,
               WorldState& world,
               StatusJsonProvider status_provider,
               LogCallback log,
               AdminApiHandler admin_handler = {});

    bool start(std::uint32_t bind_ip_host, std::uint16_t port, std::string* error = nullptr);
    void stop();
    void poll(int timeout_ms = 0);
    std::uint16_t port() const noexcept { return tcp_.port(); }

    void set_lbs_ports(std::uint16_t f1_lbs_port, std::uint16_t f2_lbs_port) noexcept {
        f1_lbs_port_ = f1_lbs_port;
        f2_lbs_port_ = f2_lbs_port;
    }

private:
    struct HttpConn {
        std::string rx;
        bool handled = false;
    };

    void on_data(std::uint32_t conn_id, std::span<const std::uint8_t> bytes);
    void dispatch_request(std::uint32_t conn_id,
                          std::string_view method,
                          std::string_view target,
                          std::string_view host_hdr,
                          std::string_view user_agent,
                          std::string_view auth_hdr,
                          std::string_view admin_tok_hdr,
                          std::string_view body);
    bool is_admin_authorized(std::string_view query,
                             std::string_view auth_hdr,
                             std::string_view admin_tok_hdr) const;
    void send_http(std::uint32_t conn_id,
                   int status_code,
                   std::string_view status_text,
                   std::string_view content_type,
                   std::string_view body,
                   bool force_http10);

    const ServerOptions& opts_;
    WorldState& world_;
    StatusJsonProvider status_provider_;
    AdminApiHandler admin_handler_;
    LogCallback log_;
    TcpListener tcp_;
    std::uint16_t f1_lbs_port_ = 8300;
    std::uint16_t f2_lbs_port_ = 8200;
    std::map<std::uint32_t, HttpConn> conns_;
};

}  // namespace umbrellanet
