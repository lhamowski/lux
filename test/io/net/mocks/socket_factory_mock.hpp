#pragma once

#include "tcp_acceptor_mock.hpp"
#include "tcp_socket_mock.hpp"

#include <lux/io/net/base/socket_factory.hpp>

#include <memory>
#include <system_error>
#include <tuple>
#include <vector>

namespace test {

// Creates mock TCP acceptors and mock outbound TCP sockets; create_udp_socket returns nullptr.
class socket_factory_mock : public lux::net::base::socket_factory
{
public:
    // lux::net::base::socket_factory implementation
    lux::net::base::udp_socket_ptr create_udp_socket(const lux::net::base::udp_socket_config& config,
                                                     lux::net::base::udp_socket_handler& handler) override
    {
        std::ignore = config;
        std::ignore = handler;
        return nullptr;
    }

    lux::net::base::tcp_socket_ptr create_tcp_socket(const lux::net::base::tcp_socket_config& config,
                                                     lux::net::base::tcp_socket_handler& handler) override
    {
        std::ignore = config;
        return create_socket(handler);
    }

    lux::net::base::tcp_socket_ptr create_ssl_tcp_socket(const lux::net::base::tcp_socket_config& config,
                                                         lux::net::base::ssl_context& ssl_context,
                                                         lux::net::base::tcp_socket_handler& handler) override
    {
        std::ignore = config;
        std::ignore = ssl_context;
        return create_socket(handler);
    }

    lux::net::base::tcp_acceptor_ptr create_tcp_acceptor(const lux::net::base::tcp_acceptor_config& config,
                                                         lux::net::base::tcp_acceptor_handler& handler) override
    {
        std::ignore = config;
        return create_acceptor(handler);
    }

    lux::net::base::tcp_acceptor_ptr create_ssl_tcp_acceptor(const lux::net::base::tcp_acceptor_config& config,
                                                             lux::net::base::ssl_context& ssl_context,
                                                             lux::net::base::tcp_acceptor_handler& handler) override
    {
        std::ignore = config;
        std::ignore = ssl_context;
        return create_acceptor(handler);
    }

private:
    lux::net::base::tcp_socket_ptr create_socket(lux::net::base::tcp_socket_handler& handler)
    {
        auto socket = std::make_unique<tcp_socket_mock>(handler, socket_connect_error_);
        created_sockets_.push_back(socket.get());
        return socket;
    }

    lux::net::base::tcp_acceptor_ptr create_acceptor(lux::net::base::tcp_acceptor_handler& handler)
    {
        auto acceptor = std::make_unique<tcp_acceptor_mock>(handler);
        created_acceptors_.push_back(acceptor.get());
        return acceptor;
    }

public:
    // Be careful with this - created acceptors are not owned by this factory.
    std::vector<tcp_acceptor_mock*> created_acceptors_{};

    // Be careful with this - created sockets are not owned by this factory and may already be destroyed.
    std::vector<tcp_socket_mock*> created_sockets_{};

    // Returned by connect() of every socket created from now on
    std::error_code socket_connect_error_{};
};

} // namespace test
