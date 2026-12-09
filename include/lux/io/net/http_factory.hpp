#pragma once

#include <lux/fwd.hpp>
#include <lux/io/net/base/http_factory.hpp>

namespace lux::net {

// Clients created here keep using socket_factory for every new connection, so socket_factory must outlive them as
// well as this factory.
class http_factory : public lux::net::base::http_factory
{
public:
    http_factory(lux::net::base::socket_factory& socket_factory);

public:
    // lux::net::base::http_factory implementation
    lux::net::base::http_server_ptr create_http_server(const lux::net::base::http_server_config& config,
                                                       lux::net::base::http_server_handler& handler) override;

    lux::net::base::http_server_ptr create_https_server(const lux::net::base::http_server_config& config,
                                                        lux::net::base::http_server_handler& handler,
                                                        lux::net::base::ssl_context& ssl_context) override;

    lux::net::base::http_client_ptr create_http_client(const lux::net::base::hostname_endpoint& destination,
                                                       const lux::net::base::http_client_config& config) override;

    lux::net::base::http_client_ptr create_https_client(const lux::net::base::hostname_endpoint& destination,
                                                        const lux::net::base::http_client_config& config,
                                                        lux::net::base::ssl_context& ssl_context) override;

private:
    lux::net::base::socket_factory& socket_factory_;
};

} // namespace lux::net