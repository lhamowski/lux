#pragma once

#include "tcp_acceptor_mock.hpp"

#include <lux/io/net/base/socket_factory.hpp>

#include <memory>
#include <tuple>
#include <vector>

namespace test {

// Creates mock TCP acceptors only; the socket factory methods return nullptr.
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
        std::ignore = handler;
        return nullptr;
    }

    lux::net::base::tcp_socket_ptr create_ssl_tcp_socket(const lux::net::base::tcp_socket_config& config,
                                                         lux::net::base::ssl_context& ssl_context,
                                                         lux::net::base::tcp_socket_handler& handler) override
    {
        std::ignore = config;
        std::ignore = ssl_context;
        std::ignore = handler;
        return nullptr;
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
    lux::net::base::tcp_acceptor_ptr create_acceptor(lux::net::base::tcp_acceptor_handler& handler)
    {
        auto acceptor = std::make_unique<tcp_acceptor_mock>(handler);
        created_acceptors_.push_back(acceptor.get());
        return acceptor;
    }

public:
    // Be careful with this - created acceptors are not owned by this factory.
    std::vector<tcp_acceptor_mock*> created_acceptors_{};
};

} // namespace test
