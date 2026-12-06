#pragma once

#include <lux/io/net/base/tcp_acceptor.hpp>
#include <lux/support/move.hpp>

#include <cstddef>
#include <optional>
#include <system_error>

namespace test {

class tcp_acceptor_mock : public lux::net::base::tcp_acceptor
{
public:
    explicit tcp_acceptor_mock(lux::net::base::tcp_acceptor_handler& handler) : handler_{handler}
    {
    }

public:
    // lux::net::base::tcp_acceptor implementation
    std::error_code listen(const lux::net::base::endpoint& endpoint) override
    {
        ++listen_call_count_;
        endpoint_ = endpoint;
        return {};
    }

    std::error_code close() override
    {
        ++close_call_count_;
        endpoint_.reset();
        return {};
    }

    std::optional<lux::net::base::endpoint> local_endpoint() const override
    {
        return endpoint_;
    }

public:
    void simulate_accept(lux::net::base::tcp_inbound_socket_ptr socket_ptr)
    {
        handler_.on_accepted(lux::move(socket_ptr));
    }

public:
    std::size_t listen_call_count() const
    {
        return listen_call_count_;
    }

    std::size_t close_call_count() const
    {
        return close_call_count_;
    }

private:
    lux::net::base::tcp_acceptor_handler& handler_;
    std::optional<lux::net::base::endpoint> endpoint_{};

private:
    std::size_t listen_call_count_{0};
    std::size_t close_call_count_{0};
};

} // namespace test
