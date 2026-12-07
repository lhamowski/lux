#pragma once

#include <lux/io/net/base/tcp_socket.hpp>
#include <lux/support/assert.hpp>
#include <lux/support/move.hpp>

#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <tuple>

namespace test {

class tcp_inbound_socket_mock : public lux::net::base::tcp_inbound_socket
{
public:
    ~tcp_inbound_socket_mock() override
    {
        if (destroy_callback_)
        {
            destroy_callback_();
        }
    }

public:
    // lux::net::base::tcp_inbound_socket implementation
    void set_handler(lux::net::base::tcp_inbound_socket_handler& handler) override
    {
        ++set_handler_call_count_;
        handler_ = &handler;
    }

    std::error_code send(const std::span<const std::byte>& data) override
    {
        std::ignore = data;
        ++send_call_count_;
        return {};
    }

    void read() override
    {
        ++read_call_count_;
    }

    // Leaves the disconnect pending, as a real socket does while it still sends queued data
    std::error_code disconnect(const bool send_pending) override
    {
        std::ignore = send_pending;
        ++disconnect_call_count_;
        return {};
    }

    bool is_connected() const override
    {
        return true;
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
    // The handler may destroy this socket, so nothing touches members after the call
    void simulate_disconnect(const std::error_code& ec)
    {
        LUX_ASSERT(handler_, "Handler must be set before simulating a disconnect");
        handler_->on_disconnected(*this, ec);
    }

    void simulate_data_read(const std::string& data)
    {
        LUX_ASSERT(handler_, "Handler must be set before simulating a read");
        handler_->on_data_read(*this, std::as_bytes(std::span{data}));
    }

    void simulate_data_sent(const std::string& data)
    {
        LUX_ASSERT(handler_, "Handler must be set before simulating a send completion");
        handler_->on_data_sent(*this, std::as_bytes(std::span{data}));
    }

    void set_destroy_callback(std::function<void()> callback)
    {
        destroy_callback_ = lux::move(callback);
    }

public:
    std::size_t set_handler_call_count() const
    {
        return set_handler_call_count_;
    }

    std::size_t send_call_count() const
    {
        return send_call_count_;
    }

    std::size_t read_call_count() const
    {
        return read_call_count_;
    }

    std::size_t disconnect_call_count() const
    {
        return disconnect_call_count_;
    }

private:
    lux::net::base::tcp_inbound_socket_handler* handler_{nullptr};
    std::function<void()> destroy_callback_{};

private:
    std::size_t set_handler_call_count_{0};
    std::size_t send_call_count_{0};
    std::size_t read_call_count_{0};
    std::size_t disconnect_call_count_{0};
};

} // namespace test
