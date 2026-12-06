#pragma once

#include <lux/io/net/base/tcp_socket.hpp>
#include <lux/support/assert.hpp>

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <tuple>

namespace test {

class tcp_socket_mock : public lux::net::base::tcp_socket
{
public:
    tcp_socket_mock(lux::net::base::tcp_socket_handler& handler, const std::error_code connect_error)
        : handler_{handler}, connect_error_{connect_error}
    {
    }

public:
    // lux::net::base::tcp_socket implementation
    std::error_code connect(const lux::net::base::endpoint& endpoint) override
    {
        std::ignore = endpoint;
        ++connect_call_count_;
        return closing_ ? std::make_error_code(std::errc::operation_in_progress) : connect_error_;
    }

    std::error_code connect(const lux::net::base::hostname_endpoint& hostname_endpoint) override
    {
        std::ignore = hostname_endpoint;
        ++connect_call_count_;
        return closing_ ? std::make_error_code(std::errc::operation_in_progress) : connect_error_;
    }

    // Leaves the socket closing without reporting back, as an SSL socket does while it waits for close_notify
    std::error_code disconnect(const bool send_pending) override
    {
        std::ignore = send_pending;
        ++disconnect_call_count_;
        closing_ = connected_;
        connected_ = false;
        return {};
    }

    std::error_code send(const std::span<const std::byte>& data) override
    {
        ++send_call_count_;
        sent_data_.append(reinterpret_cast<const char*>(data.data()), data.size());
        return {};
    }

    bool is_connected() const override
    {
        return connected_;
    }

    std::optional<lux::net::base::endpoint> local_endpoint() const override
    {
        return std::nullopt;
    }

    std::optional<lux::net::base::endpoint> remote_endpoint() const override
    {
        return std::nullopt;
    }

public:
    void simulate_connected()
    {
        connected_ = true;
        handler_.on_connected(*this);
    }

    void simulate_data_read(const std::string& data)
    {
        LUX_ASSERT(connected_, "Socket must be connected to read data");
        handler_.on_data_read(*this, std::as_bytes(std::span{data}));
    }

public:
    std::size_t connect_call_count() const
    {
        return connect_call_count_;
    }

    std::size_t disconnect_call_count() const
    {
        return disconnect_call_count_;
    }

    std::size_t send_call_count() const
    {
        return send_call_count_;
    }

    const std::string& sent_data() const
    {
        return sent_data_;
    }

private:
    lux::net::base::tcp_socket_handler& handler_;
    const std::error_code connect_error_;
    bool connected_{false};
    bool closing_{false};
    std::string sent_data_{};

private:
    std::size_t connect_call_count_{0};
    std::size_t disconnect_call_count_{0};
    std::size_t send_call_count_{0};
};

} // namespace test
