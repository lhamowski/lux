#include "test_case.hpp"
#include "io/net/test_utils.hpp"

#include <lux/io/net/tcp_acceptor.hpp>
#include <lux/io/net/tcp_socket.hpp>
#include <lux/io/net/base/endpoint.hpp>
#include <lux/io/net/base/address_v4.hpp>
#include <lux/io/time/timer_factory.hpp>

#include <catch2/catch_all.hpp>

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/ssl/stream.hpp>
#include <boost/asio/write.hpp>

#include <vector>
#include <memory>
#include <chrono>
#include <array>
#include <functional>
#include <optional>
#include <string_view>
#include <system_error>
#include <type_traits>

#ifndef _WIN32
#include <sys/resource.h>
#include <unistd.h>
#endif

namespace {

class test_tcp_acceptor_handler : public lux::net::base::tcp_acceptor_handler
{
public:
    void on_accepted(lux::net::base::tcp_inbound_socket_ptr&& socket_ptr) override
    {
        accepted_sockets.push_back(std::move(socket_ptr));
        if (on_accepted_callback)
        {
            on_accepted_callback();
        }
    }

    void on_accept_error(const std::error_code& ec) override
    {
        accept_errors.push_back(ec);
        if (on_accept_error_callback)
        {
            on_accept_error_callback(ec);
        }
    }

    std::vector<lux::net::base::tcp_inbound_socket_ptr> accepted_sockets;
    std::vector<std::error_code> accept_errors;
    std::function<void()> on_accepted_callback;
    std::function<void(const std::error_code&)> on_accept_error_callback;
};

class test_tcp_socket_handler : public lux::net::base::tcp_socket_handler
{
public:
    void on_connected(lux::net::base::tcp_socket& socket) override
    {
        std::ignore = socket;
        connected_calls++;
        if (on_connected_callback)
        {
            on_connected_callback();
        }
    }

    void on_disconnected(lux::net::base::tcp_socket& socket, const std::error_code& ec, bool will_reconnect) override
    {
        std::ignore = socket;
        std::ignore = ec;
        std::ignore = will_reconnect;
        disconnected_calls++;
        if (on_disconnected_callback)
        {
            on_disconnected_callback();
        }
    }

    void on_data_read(lux::net::base::tcp_socket& socket, const std::span<const std::byte>& data) override
    {
        std::ignore = socket;
        data_read_calls.emplace_back(std::vector<std::byte>{data.begin(), data.end()});
    }

    void on_data_sent(lux::net::base::tcp_socket& socket, const std::span<const std::byte>& data) override
    {
        std::ignore = socket;
        std::ignore = data;
    }

    std::size_t connected_calls{0};
    std::size_t disconnected_calls{0};
    std::vector<std::vector<std::byte>> data_read_calls;

    std::function<void()> on_connected_callback;
    std::function<void()> on_disconnected_callback;
};

lux::net::base::tcp_acceptor_config create_default_acceptor_config()
{
    lux::net::base::tcp_acceptor_config config{};
    config.reuse_address = true;
    config.keep_alive = false;
    return config;
}

lux::net::base::tcp_socket_config create_default_socket_config()
{
    lux::net::base::tcp_socket_config config{};
    config.reconnect.enabled = false;
    return config;
}

std::uint16_t get_available_port(boost::asio::io_context& io_context)
{
    boost::asio::ip::tcp::acceptor temp_acceptor{io_context,
                                                 boost::asio::ip::tcp::endpoint{boost::asio::ip::tcp::v4(), 0}};
    const auto port = temp_acceptor.local_endpoint().port();
    temp_acceptor.close();
    return port;
}

void run_until(boost::asio::io_context& io_context,
               const std::function<bool()>& predicate,
               const std::chrono::milliseconds timeout)
{
    io_context.restart();
    const auto start = std::chrono::steady_clock::now();
    while (!predicate() && std::chrono::steady_clock::now() - start < timeout)
    {
        io_context.run_for(std::chrono::milliseconds{10});
    }
}

// Binds a plain socket without SO_REUSEADDR, so it fails while anything else still holds the port
boost::system::error_code bind_exclusively(boost::asio::io_context& io_context, const std::uint16_t port)
{
    boost::asio::ip::tcp::acceptor acceptor{io_context};
    acceptor.open(boost::asio::ip::tcp::v4());

    boost::system::error_code ec{};
    acceptor.bind(lux::test::net::make_localhost_endpoint(port), ec);
    return ec;
}

// Connects a plain TCP client without TLS; the server-side handshake waits for whatever it sends
boost::asio::ip::tcp::socket connect_plain_client(boost::asio::io_context& io_context,
                                                  const lux::net::base::endpoint& endpoint)
{
    boost::asio::ip::tcp::socket socket{io_context};
    socket.connect(lux::test::net::make_localhost_endpoint(endpoint.port()));
    return socket;
}

// Connects a TLS client and starts its handshake; handshake_completed() turns true once it succeeds
class test_tls_client
{
public:
    test_tls_client(boost::asio::io_context& io_context, const lux::net::base::endpoint& endpoint)
        : ssl_context_{lux::test::net::create_ssl_client_context()}, stream_{io_context, ssl_context_}
    {
        stream_.lowest_layer().connect(lux::test::net::make_localhost_endpoint(endpoint.port()));
        stream_.async_handshake(boost::asio::ssl::stream_base::client,
                                [this](const boost::system::error_code& ec) { handshake_completed_ = !ec; });
    }

public:
    bool handshake_completed() const
    {
        return handshake_completed_;
    }

private:
    boost::asio::ssl::context ssl_context_;
    boost::asio::ssl::stream<boost::asio::ip::tcp::socket> stream_;
    bool handshake_completed_{false};
};

} // namespace

LUX_TEST_CASE("tcp_acceptor", "constructs successfully with default configuration", "[io][net][tcp][acceptor]")
{
    boost::asio::io_context io_context;
    test_tcp_acceptor_handler handler;
    const auto config = create_default_acceptor_config();

    std::optional<lux::net::tcp_acceptor> acceptor;
    REQUIRE_NOTHROW(acceptor.emplace(io_context.get_executor(), handler, config));
}

LUX_TEST_CASE("tcp_acceptor", "listens on specified endpoint successfully", "[io][net][tcp][acceptor]")
{
    boost::asio::io_context io_context;
    test_tcp_acceptor_handler handler;
    const auto config = create_default_acceptor_config();
    lux::net::tcp_acceptor acceptor{io_context.get_executor(), handler, config};

    const lux::net::base::endpoint endpoint{lux::net::base::localhost, 0};
    const auto listen_error = acceptor.listen(endpoint);
    CHECK_FALSE(listen_error);

    acceptor.close();
}

LUX_TEST_CASE("tcp_acceptor", "accepts incoming connection successfully", "[io][net][tcp][acceptor]")
{
    boost::asio::io_context io_context;

    test_tcp_acceptor_handler acceptor_handler;
    const auto acceptor_config = create_default_acceptor_config();
    lux::net::tcp_acceptor acceptor{io_context.get_executor(), acceptor_handler, acceptor_config};

    const lux::net::base::endpoint bind_endpoint{lux::net::base::localhost, 0};
    const auto listen_error = acceptor.listen(bind_endpoint);
    REQUIRE_FALSE(listen_error);

    test_tcp_socket_handler socket_handler;
    socket_handler.on_connected_callback = [&]() { io_context.stop(); };
    lux::time::timer_factory timer_factory{io_context.get_executor()};
    const auto socket_config = create_default_socket_config();
    lux::net::tcp_socket client_socket{io_context.get_executor(), socket_handler, socket_config, timer_factory};

    const auto ep = acceptor.local_endpoint();
    REQUIRE(ep.has_value());

    const auto connect_error = client_socket.connect(*ep);
    CHECK_FALSE(connect_error);

    io_context.run_for(std::chrono::milliseconds{100});

    REQUIRE(!acceptor_handler.accepted_sockets.empty());

    const auto& accepted_socket = acceptor_handler.accepted_sockets[0];
    CHECK(accepted_socket != nullptr);
    CHECK(accepted_socket->is_connected());
    CHECK(accepted_socket->local_endpoint().has_value());
    CHECK(accepted_socket->remote_endpoint().has_value());

    acceptor.close();

    // Try to connect again after acceptor is cancelled
    test_tcp_socket_handler second_socket_handler;
    second_socket_handler.on_disconnected_callback = [&]() { io_context.stop(); };
    lux::net::tcp_socket second_client_socket{io_context.get_executor(),
                                              second_socket_handler,
                                              socket_config,
                                              timer_factory};
    const auto second_connect_error = second_client_socket.connect(*ep);
    CHECK_FALSE(second_connect_error);

    io_context.restart();
    io_context.run_for(std::chrono::milliseconds{3000});
    CHECK(second_socket_handler.connected_calls == 0);
    CHECK(second_socket_handler.disconnected_calls == 1);
}

LUX_TEST_CASE("ssl_tcp_acceptor", "constructs successfully with SSL context", "[io][net][tcp][acceptor][ssl]")
{
    boost::asio::io_context io_context;
    test_tcp_acceptor_handler handler;
    const auto config = create_default_acceptor_config();
    auto ssl_context = lux::test::net::create_ssl_server_context();

    std::optional<lux::net::ssl_tcp_acceptor> acceptor;
    REQUIRE_NOTHROW(acceptor.emplace(io_context.get_executor(), handler, config, ssl_context));
}

LUX_TEST_CASE("ssl_tcp_acceptor", "listens on endpoint successfully", "[io][net][tcp][acceptor][ssl]")
{
    boost::asio::io_context io_context;
    test_tcp_acceptor_handler handler;
    const auto config = create_default_acceptor_config();
    auto ssl_context = lux::test::net::create_ssl_server_context();
    lux::net::ssl_tcp_acceptor acceptor{io_context.get_executor(), handler, config, ssl_context};

    const auto port = get_available_port(io_context);
    const lux::net::base::endpoint endpoint{lux::net::base::localhost, port};
    const auto listen_error = acceptor.listen(endpoint);
    CHECK_FALSE(listen_error);

    acceptor.close();
}

LUX_TEST_CASE("ssl_tcp_acceptor", "accepts incoming SSL connection successfully", "[io][net][tcp][acceptor][ssl]")
{
    boost::asio::io_context io_context;

    test_tcp_acceptor_handler acceptor_handler;
    const auto acceptor_config = create_default_acceptor_config();
    auto server_ssl_context = lux::test::net::create_ssl_server_context();
    lux::net::ssl_tcp_acceptor acceptor{io_context.get_executor(),
                                        acceptor_handler,
                                        acceptor_config,
                                        server_ssl_context};

    const lux::net::base::endpoint bind_endpoint{lux::net::base::localhost, 0};
    const auto listen_error = acceptor.listen(bind_endpoint);
    REQUIRE_FALSE(listen_error);

    bool client_connected = false;
    bool connection_accepted = false;

    test_tcp_socket_handler socket_handler;
    socket_handler.on_connected_callback = [&]() {
        client_connected = true;
        io_context.stop();
    };

    acceptor_handler.on_accepted_callback = [&]() { connection_accepted = true; };

    lux::time::timer_factory timer_factory{io_context.get_executor()};
    const auto socket_config = create_default_socket_config();
    auto client_ssl_context = lux::test::net::create_ssl_client_context();
    lux::net::ssl_tcp_socket client_socket{io_context.get_executor(),
                                           socket_handler,
                                           socket_config,
                                           timer_factory,
                                           client_ssl_context};

    const auto ep = acceptor.local_endpoint();
    REQUIRE(ep.has_value());

    const auto connect_error = client_socket.connect(*ep);
    CHECK_FALSE(connect_error);

    io_context.run_for(std::chrono::milliseconds{500});

    CHECK(client_connected);
    CHECK(connection_accepted);
    REQUIRE(!acceptor_handler.accepted_sockets.empty());

    const auto& accepted_socket = acceptor_handler.accepted_sockets[0];
    CHECK(accepted_socket != nullptr);
    CHECK(accepted_socket->is_connected());
    CHECK(accepted_socket->local_endpoint().has_value());
    CHECK(accepted_socket->remote_endpoint().has_value());
    CHECK(client_socket.is_connected());

    acceptor.close();

    test_tcp_socket_handler second_socket_handler;
    second_socket_handler.on_disconnected_callback = [&]() { io_context.stop(); };
    lux::net::ssl_tcp_socket second_client_socket{io_context.get_executor(),
                                                  second_socket_handler,
                                                  socket_config,
                                                  timer_factory,
                                                  client_ssl_context};

    const auto second_connect_error = second_client_socket.connect(*ep);
    CHECK_FALSE(second_connect_error);

    io_context.restart();
    io_context.run_for(std::chrono::milliseconds{3000});

    CHECK(second_socket_handler.connected_calls == 0);
    CHECK(second_socket_handler.disconnected_calls == 1);
}

LUX_TEST_CASE("ssl_tcp_acceptor",
              "keeps accepting connections after a client fails the handshake",
              "[io][net][tcp][acceptor][ssl]")
{
    SECTION("Plain HTTP request is reported as an accept error and a later TLS client is accepted")
    {
        boost::asio::io_context io_context{};
        test_tcp_acceptor_handler acceptor_handler{};
        const auto acceptor_config = create_default_acceptor_config();
        auto server_ssl_context = lux::test::net::create_ssl_server_context();
        lux::net::ssl_tcp_acceptor acceptor{io_context.get_executor(),
                                            acceptor_handler,
                                            acceptor_config,
                                            server_ssl_context};

        REQUIRE_FALSE(acceptor.listen(lux::net::base::endpoint{lux::net::base::localhost, 0}));
        const auto endpoint = acceptor.local_endpoint();
        REQUIRE(endpoint.has_value());

        auto plain_client = connect_plain_client(io_context, *endpoint);
        constexpr std::string_view http_request{"GET / HTTP/1.1\r\n\r\n"};
        boost::asio::write(plain_client, boost::asio::buffer(http_request));

        run_until(io_context, [&] { return !acceptor_handler.accept_errors.empty(); }, std::chrono::seconds{2});
        REQUIRE(acceptor_handler.accept_errors.size() == 1);
        CHECK(acceptor_handler.accepted_sockets.empty());

        test_tls_client tls_client{io_context, *endpoint};
        run_until(
            io_context,
            [&] { return tls_client.handshake_completed() && !acceptor_handler.accepted_sockets.empty(); },
            std::chrono::seconds{2});

        CHECK(tls_client.handshake_completed());
        CHECK(acceptor_handler.accepted_sockets.size() == 1);
        CHECK(acceptor_handler.accept_errors.size() == 1);

        acceptor.close();
    }
}

LUX_TEST_CASE("ssl_tcp_acceptor",
              "completes other handshakes while a client stays silent",
              "[io][net][tcp][acceptor][ssl]")
{
    SECTION("TLS client is accepted while an earlier client has sent nothing")
    {
        boost::asio::io_context io_context{};
        test_tcp_acceptor_handler acceptor_handler{};
        const auto acceptor_config = create_default_acceptor_config();
        auto server_ssl_context = lux::test::net::create_ssl_server_context();
        lux::net::ssl_tcp_acceptor acceptor{io_context.get_executor(),
                                            acceptor_handler,
                                            acceptor_config,
                                            server_ssl_context};

        REQUIRE_FALSE(acceptor.listen(lux::net::base::endpoint{lux::net::base::localhost, 0}));
        const auto endpoint = acceptor.local_endpoint();
        REQUIRE(endpoint.has_value());

        const auto silent_client = connect_plain_client(io_context, *endpoint);
        test_tls_client tls_client{io_context, *endpoint};

        run_until(
            io_context,
            [&] { return tls_client.handshake_completed() && !acceptor_handler.accepted_sockets.empty(); },
            std::chrono::seconds{2});

        CHECK(tls_client.handshake_completed());
        CHECK(acceptor_handler.accepted_sockets.size() == 1);
        CHECK(acceptor_handler.accept_errors.empty()); // The silent client is still within its handshake timeout

        acceptor.close();
    }
}

LUX_TEST_CASE("ssl_tcp_acceptor",
              "reports timed_out for a client that does not finish the handshake",
              "[io][net][tcp][acceptor][ssl]")
{
    SECTION("Silent client is disconnected and reported once ssl_handshake_timeout expires")
    {
        boost::asio::io_context io_context{};
        test_tcp_acceptor_handler acceptor_handler{};
        auto acceptor_config = create_default_acceptor_config();
        acceptor_config.ssl_handshake_timeout = std::chrono::milliseconds{200};
        auto server_ssl_context = lux::test::net::create_ssl_server_context();
        lux::net::ssl_tcp_acceptor acceptor{io_context.get_executor(),
                                            acceptor_handler,
                                            acceptor_config,
                                            server_ssl_context};

        REQUIRE_FALSE(acceptor.listen(lux::net::base::endpoint{lux::net::base::localhost, 0}));
        const auto endpoint = acceptor.local_endpoint();
        REQUIRE(endpoint.has_value());

        auto silent_client = connect_plain_client(io_context, *endpoint);
        std::array<char, 16> read_buffer{};
        std::optional<boost::system::error_code> read_error{};
        silent_client.async_read_some(boost::asio::buffer(read_buffer),
                                      [&](const boost::system::error_code& ec, std::size_t) { read_error = ec; });

        const auto start = std::chrono::steady_clock::now();
        run_until(
            io_context,
            [&] { return !acceptor_handler.accept_errors.empty() && read_error.has_value(); },
            std::chrono::seconds{3});
        const auto elapsed = std::chrono::steady_clock::now() - start;

        REQUIRE(acceptor_handler.accept_errors.size() == 1);
        CHECK(acceptor_handler.accept_errors.front() == std::errc::timed_out);
        CHECK(elapsed >= std::chrono::milliseconds{150});
        CHECK(elapsed < std::chrono::seconds{2});
        CHECK(acceptor_handler.accepted_sockets.empty());

        REQUIRE(read_error.has_value());
        CHECK(*read_error); // The server closed the connection

        acceptor.close();
    }
}

namespace {

class test_inbound_socket_handler : public lux::net::base::tcp_inbound_socket_handler
{
public:
    void on_disconnected(lux::net::base::tcp_inbound_socket& socket, const std::error_code& ec) override
    {
        std::ignore = socket;
        disconnected_calls.emplace_back(ec);
    }

    void on_data_read(lux::net::base::tcp_inbound_socket& socket, const std::span<const std::byte>& data) override
    {
        std::ignore = socket;
        std::ignore = data;
    }

    void on_data_sent(lux::net::base::tcp_inbound_socket& socket, const std::span<const std::byte>& data) override
    {
        std::ignore = socket;
        std::ignore = data;
    }

    std::vector<std::error_code> disconnected_calls;
};

} // namespace

LUX_TEST_CASE("ssl_tcp_acceptor",
              "applies its SSL shutdown timeout to the connections it accepts",
              "[io][net][tcp][acceptor][ssl]")
{
    boost::asio::io_context io_context{};

    test_tcp_acceptor_handler acceptor_handler{};
    auto acceptor_config = create_default_acceptor_config();
    acceptor_config.ssl_shutdown_timeout = std::chrono::milliseconds{200};
    auto server_ssl_context = lux::test::net::create_ssl_server_context();
    lux::net::ssl_tcp_acceptor acceptor{io_context.get_executor(),
                                        acceptor_handler,
                                        acceptor_config,
                                        server_ssl_context};

    REQUIRE_FALSE(acceptor.listen(lux::net::base::endpoint{lux::net::base::localhost, 0}));
    const auto ep = acceptor.local_endpoint();
    REQUIRE(ep.has_value());

    SECTION("Disconnect from a client that never answers close_notify ends after the configured timeout")
    {
        test_tls_client client{io_context, *ep}; // Completes the handshake, then never reads
        run_until(
            io_context,
            [&] { return client.handshake_completed() && !acceptor_handler.accepted_sockets.empty(); },
            std::chrono::seconds{2});
        REQUIRE(acceptor_handler.accepted_sockets.size() == 1);

        test_inbound_socket_handler socket_handler{};
        auto& accepted_socket = *acceptor_handler.accepted_sockets.front();
        accepted_socket.set_handler(socket_handler);

        const auto start = std::chrono::steady_clock::now();
        REQUIRE_FALSE(accepted_socket.disconnect(false));
        run_until(io_context, [&] { return !socket_handler.disconnected_calls.empty(); }, std::chrono::seconds{3});
        const auto elapsed = std::chrono::steady_clock::now() - start;

        REQUIRE(socket_handler.disconnected_calls.size() == 1);
        CHECK(elapsed >= std::chrono::milliseconds{150});
        CHECK(elapsed < std::chrono::seconds{2}); // Well below the 5 s default
    }

    acceptor.close();
}

LUX_TEST_CASE("tcp_acceptor", "releases its port when the acceptor is destroyed", "[io][net][tcp][acceptor]")
{
    SECTION("Port can be bound again right after destruction without a prior close")
    {
        boost::asio::io_context io_context{};
        test_tcp_acceptor_handler handler{};
        const auto config = create_default_acceptor_config();

        std::optional<lux::net::tcp_acceptor> acceptor{};
        acceptor.emplace(io_context.get_executor(), handler, config);

        REQUIRE_FALSE(acceptor->listen(lux::net::base::endpoint{lux::net::base::localhost, 0}));
        const auto endpoint = acceptor->local_endpoint();
        REQUIRE(endpoint.has_value());
        REQUIRE(bind_exclusively(io_context, endpoint->port())); // The listening acceptor holds the port

        acceptor.reset();
        io_context.poll();

        CHECK_FALSE(bind_exclusively(io_context, endpoint->port()));
        CHECK(handler.accepted_sockets.empty());
        CHECK(handler.accept_errors.empty());
    }
}

LUX_TEST_CASE("ssl_tcp_acceptor", "releases its port when the acceptor is destroyed", "[io][net][tcp][acceptor][ssl]")
{
    SECTION("Port can be bound again right after destruction without a prior close")
    {
        boost::asio::io_context io_context{};
        test_tcp_acceptor_handler handler{};
        const auto config = create_default_acceptor_config();
        auto ssl_context = lux::test::net::create_ssl_server_context();

        std::optional<lux::net::ssl_tcp_acceptor> acceptor{};
        acceptor.emplace(io_context.get_executor(), handler, config, ssl_context);

        REQUIRE_FALSE(acceptor->listen(lux::net::base::endpoint{lux::net::base::localhost, 0}));
        const auto endpoint = acceptor->local_endpoint();
        REQUIRE(endpoint.has_value());
        REQUIRE(bind_exclusively(io_context, endpoint->port())); // The listening acceptor holds the port

        acceptor.reset();
        io_context.poll();

        CHECK_FALSE(bind_exclusively(io_context, endpoint->port()));
        CHECK(handler.accepted_sockets.empty());
        CHECK(handler.accept_errors.empty());
    }
}

LUX_TEST_CASE("tcp_acceptor",
              "can be move constructed but not move assigned over a live acceptor",
              "[io][net][tcp][acceptor]")
{
    SECTION("Assignment would drop the old acceptor without closing it, so it is deleted")
    {
        static_assert(std::is_move_constructible_v<lux::net::tcp_acceptor>);
        static_assert(!std::is_move_assignable_v<lux::net::tcp_acceptor>);
        static_assert(std::is_move_constructible_v<lux::net::ssl_tcp_acceptor>);
        static_assert(!std::is_move_assignable_v<lux::net::ssl_tcp_acceptor>);
    }
}

LUX_TEST_CASE("tcp_acceptor", "destroys a moved-from acceptor without asserting", "[io][net][tcp][acceptor]")
{
    SECTION("Moved-from tcp_acceptor and ssl_tcp_acceptor are destroyed safely")
    {
        boost::asio::io_context io_context{};
        test_tcp_acceptor_handler handler{};
        const auto config = create_default_acceptor_config();
        auto ssl_context = lux::test::net::create_ssl_server_context();

        std::optional<lux::net::tcp_acceptor> acceptor{};
        acceptor.emplace(io_context.get_executor(), handler, config);
        const lux::net::tcp_acceptor moved_acceptor{std::move(*acceptor)};
        CHECK_NOTHROW(acceptor.reset());

        std::optional<lux::net::ssl_tcp_acceptor> ssl_acceptor{};
        ssl_acceptor.emplace(io_context.get_executor(), handler, config, ssl_context);
        const lux::net::ssl_tcp_acceptor moved_ssl_acceptor{std::move(*ssl_acceptor)};
        CHECK_NOTHROW(ssl_acceptor.reset());
    }
}

LUX_TEST_CASE("tcp_acceptor", "stops accepting without errors once the acceptor is closed", "[io][net][tcp][acceptor]")
{
    boost::asio::io_context io_context{};
    test_tcp_acceptor_handler handler{};
    const auto config = create_default_acceptor_config();

    std::optional<lux::net::tcp_acceptor> acceptor{};
    acceptor.emplace(io_context.get_executor(), handler, config);

    REQUIRE_FALSE(acceptor->listen(lux::net::base::endpoint{lux::net::base::localhost, 0}));
    const auto endpoint = acceptor->local_endpoint();
    REQUIRE(endpoint.has_value());

    const auto first_client = connect_plain_client(io_context, *endpoint);

    SECTION("Close from the on_accepted callback leaves no work behind")
    {
        handler.on_accepted_callback = [&] { acceptor->close(); };
        io_context.run_for(std::chrono::milliseconds{500});

        CHECK(io_context.stopped()); // Ran out of work instead of accepting on the closed acceptor forever
        CHECK(handler.accepted_sockets.size() == 1);
        CHECK(handler.accept_errors.empty());
    }

    SECTION("Close with a completed accept still queued leaves no work behind")
    {
        // The first accept completes with the second client already waiting, so the next accept completes at once
        const auto second_client = connect_plain_client(io_context, *endpoint);
        REQUIRE(io_context.run_one_for(std::chrono::seconds{2}) == 1);
        REQUIRE(handler.accepted_sockets.size() == 1);

        acceptor->close();
        io_context.run_for(std::chrono::milliseconds{500});

        CHECK(io_context.stopped());
        CHECK(handler.accepted_sockets.size() == 1);
        CHECK(handler.accept_errors.empty());
    }

    SECTION("Destruction with a completed accept still queued leaves no work behind")
    {
        const auto second_client = connect_plain_client(io_context, *endpoint);
        REQUIRE(io_context.run_one_for(std::chrono::seconds{2}) == 1);
        REQUIRE(handler.accepted_sockets.size() == 1);

        acceptor.reset();
        io_context.run_for(std::chrono::milliseconds{500});

        CHECK(io_context.stopped());
        CHECK(handler.accepted_sockets.size() == 1);
        CHECK(handler.accept_errors.empty());
    }
}

LUX_TEST_CASE("tcp_acceptor",
              "drops connections accepted before a close when it listens again",
              "[io][net][tcp][acceptor]")
{
    SECTION("Accept still queued from before the close is not reported, a new client is")
    {
        boost::asio::io_context io_context{};
        test_tcp_acceptor_handler handler{};
        const auto config = create_default_acceptor_config();
        lux::net::tcp_acceptor acceptor{io_context.get_executor(), handler, config};

        REQUIRE_FALSE(acceptor.listen(lux::net::base::endpoint{lux::net::base::localhost, 0}));
        const auto old_endpoint = acceptor.local_endpoint();
        REQUIRE(old_endpoint.has_value());

        const auto first_client = connect_plain_client(io_context, *old_endpoint);
        const auto second_client = connect_plain_client(io_context, *old_endpoint);
        REQUIRE(io_context.run_one_for(std::chrono::seconds{2}) == 1);
        REQUIRE(handler.accepted_sockets.size() == 1);

        acceptor.close();
        REQUIRE_FALSE(acceptor.listen(lux::net::base::endpoint{lux::net::base::localhost, 0}));
        const auto new_endpoint = acceptor.local_endpoint();
        REQUIRE(new_endpoint.has_value());

        io_context.run_for(std::chrono::milliseconds{100});
        CHECK(handler.accepted_sockets.size() == 1);
        CHECK(handler.accept_errors.empty());

        const auto new_client = connect_plain_client(io_context, *new_endpoint);
        run_until(io_context, [&] { return handler.accepted_sockets.size() >= 2; }, std::chrono::seconds{2});
        CHECK(handler.accepted_sockets.size() == 2);
        CHECK(handler.accept_errors.empty());
    }
}

LUX_TEST_CASE("ssl_tcp_acceptor",
              "stops accepting without errors once the acceptor is closed",
              "[io][net][tcp][acceptor][ssl]")
{
    SECTION("Close with a completed accept still queued leaves no work behind")
    {
        boost::asio::io_context io_context{};
        test_tcp_acceptor_handler handler{};
        const auto config = create_default_acceptor_config();
        auto ssl_context = lux::test::net::create_ssl_server_context();
        lux::net::ssl_tcp_acceptor acceptor{io_context.get_executor(), handler, config, ssl_context};

        REQUIRE_FALSE(acceptor.listen(lux::net::base::endpoint{lux::net::base::localhost, 0}));
        const auto endpoint = acceptor.local_endpoint();
        REQUIRE(endpoint.has_value());

        auto first_client = connect_plain_client(io_context, *endpoint);
        auto second_client = connect_plain_client(io_context, *endpoint);
        REQUIRE(io_context.run_one_for(std::chrono::seconds{2}) == 1);

        acceptor.close();
        first_client.close(); // Ends the pending handshake, which would otherwise wait for its timeout
        second_client.close();
        io_context.run_for(std::chrono::milliseconds{500});

        CHECK(io_context.stopped());
        CHECK(handler.accepted_sockets.empty());
        CHECK(handler.accept_errors.empty());
    }
}

LUX_TEST_CASE("ssl_tcp_acceptor",
              "drops handshakes started before a close when it listens again",
              "[io][net][tcp][acceptor][ssl]")
{
    SECTION("Client still in the handshake is disconnected and not reported to the new session")
    {
        boost::asio::io_context io_context{};
        test_tcp_acceptor_handler handler{};
        const auto config = create_default_acceptor_config();
        auto ssl_context = lux::test::net::create_ssl_server_context();
        lux::net::ssl_tcp_acceptor acceptor{io_context.get_executor(), handler, config, ssl_context};

        REQUIRE_FALSE(acceptor.listen(lux::net::base::endpoint{lux::net::base::localhost, 0}));
        const auto endpoint = acceptor.local_endpoint();
        REQUIRE(endpoint.has_value());

        auto client_ssl_context = lux::test::net::create_ssl_client_context();
        boost::asio::ssl::stream<boost::asio::ip::tcp::socket> client{connect_plain_client(io_context, *endpoint),
                                                                      client_ssl_context};
        REQUIRE(io_context.run_one_for(std::chrono::seconds{2}) == 1); // Accepts and starts the server handshake

        acceptor.close();
        REQUIRE_FALSE(acceptor.listen(lux::net::base::endpoint{lux::net::base::localhost, 0}));

        std::optional<boost::system::error_code> client_result{};
        client.async_handshake(boost::asio::ssl::stream_base::client,
                               [&](const boost::system::error_code& ec) { client_result = ec; });
        run_until(io_context, [&] { return client_result.has_value(); }, std::chrono::seconds{2});
        REQUIRE(client_result.has_value());
        CHECK(*client_result); // The close disconnected the client
        io_context.run_for(std::chrono::milliseconds{100});

        CHECK(handler.accepted_sockets.empty());
        CHECK(handler.accept_errors.empty());
    }
}

LUX_TEST_CASE("ssl_tcp_acceptor",
              "disconnects the oldest pending handshake above the configured limit",
              "[io][net][tcp][acceptor][ssl]")
{
    boost::asio::io_context io_context{};
    test_tcp_acceptor_handler handler{};
    auto config = create_default_acceptor_config();
    config.max_pending_ssl_handshakes = 2;
    auto ssl_context = lux::test::net::create_ssl_server_context();
    lux::net::ssl_tcp_acceptor acceptor{io_context.get_executor(), handler, config, ssl_context};

    REQUIRE_FALSE(acceptor.listen(lux::net::base::endpoint{lux::net::base::localhost, 0}));
    const auto endpoint = acceptor.local_endpoint();
    REQUIRE(endpoint.has_value());

    auto first_client = connect_plain_client(io_context, *endpoint);
    auto second_client = connect_plain_client(io_context, *endpoint);

    std::array<char, 16> first_buffer{};
    std::array<char, 16> second_buffer{};
    bool first_disconnected{false};
    bool second_disconnected{false};
    first_client.async_read_some(boost::asio::buffer(first_buffer),
                                 [&](const boost::system::error_code&, std::size_t) { first_disconnected = true; });
    second_client.async_read_some(boost::asio::buffer(second_buffer),
                                  [&](const boost::system::error_code&, std::size_t) { second_disconnected = true; });

    io_context.run_for(std::chrono::milliseconds{100});
    REQUIRE_FALSE(first_disconnected); // Both silent clients fit in the limit
    REQUIRE_FALSE(second_disconnected);
    REQUIRE(handler.accept_errors.empty());

    SECTION("Third silent client disconnects only the first one")
    {
        const auto third_client = connect_plain_client(io_context, *endpoint);
        io_context.run_for(std::chrono::milliseconds{200});

        CHECK(first_disconnected);
        CHECK_FALSE(second_disconnected);
        REQUIRE(handler.accept_errors.size() == 1);
        CHECK(handler.accept_errors.front() == std::errc::connection_aborted);
    }

    SECTION("TLS client completes its handshake while silent clients fill the limit")
    {
        const test_tls_client tls_client{io_context, *endpoint};
        run_until(
            io_context,
            [&] { return tls_client.handshake_completed() && !handler.accepted_sockets.empty(); },
            std::chrono::seconds{2});

        CHECK(tls_client.handshake_completed());
        CHECK(handler.accepted_sockets.size() == 1);
        CHECK(first_disconnected);
        CHECK_FALSE(second_disconnected);

        // The completed handshake no longer counts, so one more silent client fits in the limit
        const auto third_client = connect_plain_client(io_context, *endpoint);
        io_context.run_for(std::chrono::milliseconds{200});
        CHECK_FALSE(second_disconnected);
        CHECK(handler.accept_errors.size() == 1);
    }
}

LUX_TEST_CASE("ssl_tcp_acceptor",
              "disconnects clients still in the handshake when it is closed",
              "[io][net][tcp][acceptor][ssl]")
{
    SECTION("Silent client doesn't keep the io_context running until ssl_handshake_timeout")
    {
        boost::asio::io_context io_context{};
        test_tcp_acceptor_handler handler{};
        const auto config = create_default_acceptor_config();
        auto ssl_context = lux::test::net::create_ssl_server_context();
        lux::net::ssl_tcp_acceptor acceptor{io_context.get_executor(), handler, config, ssl_context};

        REQUIRE_FALSE(acceptor.listen(lux::net::base::endpoint{lux::net::base::localhost, 0}));
        const auto endpoint = acceptor.local_endpoint();
        REQUIRE(endpoint.has_value());

        const auto silent_client = connect_plain_client(io_context, *endpoint);
        REQUIRE(io_context.run_one_for(std::chrono::seconds{2}) == 1); // Accepts and starts the handshake

        acceptor.close();
        io_context.run_for(std::chrono::milliseconds{500});

        CHECK(io_context.stopped());
        CHECK(handler.accepted_sockets.empty());
        CHECK(handler.accept_errors.empty());
    }
}

#ifndef _WIN32

namespace {

// Makes every attempt to open a file descriptor fail with EMFILE until it is destroyed
class file_descriptor_exhaustion
{
public:
    file_descriptor_exhaustion()
    {
        REQUIRE(::getrlimit(RLIMIT_NOFILE, &original_limit_) == 0);

        // The kernel hands out the lowest free descriptor, so a limit equal to it leaves none to open
        const int lowest_free{::dup(STDERR_FILENO)};
        REQUIRE(lowest_free >= 0);
        ::close(lowest_free);

        rlimit exhausted_limit{original_limit_};
        exhausted_limit.rlim_cur = static_cast<rlim_t>(lowest_free);
        REQUIRE(::setrlimit(RLIMIT_NOFILE, &exhausted_limit) == 0);
    }

    ~file_descriptor_exhaustion()
    {
        ::setrlimit(RLIMIT_NOFILE, &original_limit_);
    }

    file_descriptor_exhaustion(const file_descriptor_exhaustion&) = delete;
    file_descriptor_exhaustion& operator=(const file_descriptor_exhaustion&) = delete;

private:
    rlimit original_limit_{};
};

} // namespace

LUX_TEST_CASE("tcp_acceptor", "waits before accepting again when file descriptors run out", "[io][net][tcp][acceptor]")
{
    boost::asio::io_context io_context{};
    test_tcp_acceptor_handler handler{};
    const auto config = create_default_acceptor_config();
    lux::net::tcp_acceptor acceptor{io_context.get_executor(), handler, config};

    REQUIRE_FALSE(acceptor.listen(lux::net::base::endpoint{lux::net::base::localhost, 0}));
    const auto endpoint = acceptor.local_endpoint();
    REQUIRE(endpoint.has_value());

    const auto client = connect_plain_client(io_context, *endpoint);

    SECTION("Error is reported a few times, and the client is accepted once descriptors are free")
    {
        {
            const file_descriptor_exhaustion exhaustion{};
            io_context.run_for(std::chrono::milliseconds{350});
        }

        REQUIRE_FALSE(handler.accept_errors.empty());
        CHECK(handler.accept_errors.front() == std::errc::too_many_files_open);
        CHECK(handler.accept_errors.size() <= 4); // One right away, then one per 100 ms
        CHECK(handler.accepted_sockets.empty());

        run_until(io_context, [&] { return !handler.accepted_sockets.empty(); }, std::chrono::seconds{2});
        CHECK(handler.accepted_sockets.size() == 1);
    }

    SECTION("Close while waiting leaves no work behind")
    {
        {
            const file_descriptor_exhaustion exhaustion{};
            REQUIRE(io_context.run_one_for(std::chrono::seconds{2}) == 1);
        }
        REQUIRE(handler.accept_errors.size() == 1);

        acceptor.close();
        io_context.poll();

        CHECK(io_context.stopped()); // The wait was cancelled rather than left to expire
        CHECK(handler.accept_errors.size() == 1);
        CHECK(handler.accepted_sockets.empty());
    }
}

#endif
