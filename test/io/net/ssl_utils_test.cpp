#include "test_case.hpp"
#include "io/net/test_utils.hpp"

#include <lux/io/net/ssl_utils.hpp>

#include <catch2/catch_all.hpp>

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/ssl.hpp>

#include <chrono>
#include <optional>

namespace {

// Runs a TLS handshake against a local server using the given certificate and returns the client's result
boost::system::error_code handshake_with_server(boost::asio::ssl::context& client_ssl_context,
                                                const lux::test::net::test_certificate& server_certificate)
{
    boost::asio::io_context io_context{};
    auto server_ssl_context = lux::test::net::create_ssl_server_context(server_certificate);

    boost::asio::ip::tcp::acceptor acceptor{io_context, lux::test::net::make_localhost_endpoint(0)};
    boost::asio::ssl::stream<boost::asio::ip::tcp::socket> server_stream{io_context, server_ssl_context};
    boost::asio::ssl::stream<boost::asio::ip::tcp::socket> client_stream{io_context, client_ssl_context};

    acceptor.async_accept(server_stream.lowest_layer(), [&](const boost::system::error_code& ec) {
        if (!ec)
        {
            server_stream.async_handshake(boost::asio::ssl::stream_base::server,
                                          [](const boost::system::error_code&) {});
        }
    });

    std::optional<boost::system::error_code> client_result{};
    client_stream.lowest_layer().async_connect(
        lux::test::net::make_localhost_endpoint(acceptor.local_endpoint().port()),
        [&](const boost::system::error_code& ec) {
            if (ec)
            {
                client_result = ec;
                return;
            }

            client_stream.async_handshake(
                boost::asio::ssl::stream_base::client,
                [&](const boost::system::error_code& handshake_ec) { client_result = handshake_ec; });
        });

    const auto start = std::chrono::steady_clock::now();
    while (!client_result.has_value() && std::chrono::steady_clock::now() - start < std::chrono::seconds{5})
    {
        io_context.run_for(std::chrono::milliseconds{10});
    }

    REQUIRE(client_result.has_value());
    return *client_result;
}

} // namespace

LUX_TEST_CASE("ssl_utils", "keeps certificate authorities added before loading the system roots", "[io][net][ssl]")
{
    const auto server_certificate = lux::test::net::create_test_certificate();

    boost::asio::ssl::context client_ssl_context{boost::asio::ssl::context::tlsv12_client};
    client_ssl_context.set_verify_mode(boost::asio::ssl::verify_peer);
    client_ssl_context.add_certificate_authority(boost::asio::buffer(server_certificate.certificate_pem));

    SECTION("Context keeps its own certificate store")
    {
        X509_STORE* const store_before{SSL_CTX_get_cert_store(client_ssl_context.native_handle())};
        lux::net::set_default_ssl_verify_paths(client_ssl_context);

        CHECK(SSL_CTX_get_cert_store(client_ssl_context.native_handle()) == store_before);
    }

    SECTION("Server signed by the CA added earlier is still trusted")
    {
        lux::net::set_default_ssl_verify_paths(client_ssl_context);

        CHECK_FALSE(handshake_with_server(client_ssl_context, server_certificate));
    }
}

LUX_TEST_CASE("ssl_utils", "rejects a server whose certificate authority was never added", "[io][net][ssl]")
{
    SECTION("Handshake fails certificate verification")
    {
        boost::asio::ssl::context client_ssl_context{boost::asio::ssl::context::tlsv12_client};
        client_ssl_context.set_verify_mode(boost::asio::ssl::verify_peer);
        lux::net::set_default_ssl_verify_paths(client_ssl_context);

        CHECK(handshake_with_server(client_ssl_context, lux::test::net::create_test_certificate()));
    }
}
