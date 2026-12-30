#include "test_case.hpp"
#include "io/net/test_utils.hpp"

#include <lux/io/net/tcp_socket.hpp>
#include <lux/io/net/base/endpoint.hpp>
#include <lux/io/net/base/address_v4.hpp>
#include <lux/io/time/timer_factory.hpp>
#include <lux/support/move.hpp>

#include <catch2/catch_all.hpp>

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/post.hpp>
#include <boost/asio/write.hpp>
#include <boost/asio/ssl.hpp>

#include <vector>
#include <array>
#include <cstring>
#include <optional>
#include <thread>
#include <chrono>
#include <functional>
#include <string>
#include <system_error>
#include <type_traits>
#include <utility>

namespace {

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
        disconnected_calls.emplace_back(ec);
        will_reconnect_flags.emplace_back(will_reconnect);

        if (on_disconnected_callback)
        {
            on_disconnected_callback(ec, will_reconnect);
        }
    }

    void on_data_read(lux::net::base::tcp_socket& socket, const std::span<const std::byte>& data) override
    {
        std::ignore = socket;
        data_read_calls.emplace_back(std::vector<std::byte>{data.begin(), data.end()});
        if (on_data_read_callback)
        {
            on_data_read_callback(data);
        }
    }

    void on_data_sent(lux::net::base::tcp_socket& socket, const std::span<const std::byte>& data) override
    {
        std::ignore = socket;
        data_sent_calls.emplace_back(std::vector<std::byte>{data.begin(), data.end()});
        if (on_data_sent_callback)
        {
            on_data_sent_callback(data);
        }
    }

    std::size_t connected_calls{0};
    std::vector<std::error_code> disconnected_calls;
    std::vector<bool> will_reconnect_flags;
    std::vector<std::vector<std::byte>> data_read_calls;
    std::vector<std::vector<std::byte>> data_sent_calls;

    std::function<void()> on_connected_callback;
    std::function<void(const std::error_code&, bool)> on_disconnected_callback;
    std::function<void(const std::span<const std::byte>&)> on_data_read_callback;
    std::function<void(const std::span<const std::byte>&)> on_data_sent_callback;
};

lux::net::base::tcp_socket_config create_default_config()
{
    lux::net::base::tcp_socket_config config{};
    config.reconnect.enabled = false;
    return config;
}

} // namespace

LUX_TEST_CASE("tcp_socket", "constructs successfully with default configuration", "[io][net][tcp]")
{
    boost::asio::io_context io_context;
    test_tcp_socket_handler handler;
    const auto config = create_default_config();
    lux::time::timer_factory timer_factory{io_context.get_executor()};

    std::optional<lux::net::tcp_socket> socket;
    REQUIRE_NOTHROW(socket.emplace(io_context.get_executor(), handler, config, timer_factory));

    CHECK_FALSE(socket->is_connected());
    CHECK_FALSE(socket->local_endpoint().has_value());
    CHECK_FALSE(socket->remote_endpoint().has_value());
}

LUX_TEST_CASE("tcp_socket", "cannot be moved because handler callbacks refer to it", "[io][net][tcp]")
{
    SECTION("Plain and SSL sockets are neither move constructible nor move assignable")
    {
        static_assert(!std::is_move_constructible_v<lux::net::tcp_socket>);
        static_assert(!std::is_move_assignable_v<lux::net::tcp_socket>);
        static_assert(!std::is_move_constructible_v<lux::net::ssl_tcp_socket>);
        static_assert(!std::is_move_assignable_v<lux::net::ssl_tcp_socket>);
    }
}

LUX_TEST_CASE("tcp_socket", "fails to connect to invalid endpoint", "[io][net][tcp]")
{
    boost::asio::io_context io_context;
    test_tcp_socket_handler handler;
    const auto config = create_default_config();
    lux::time::timer_factory timer_factory{io_context.get_executor()};
    lux::net::tcp_socket socket{io_context.get_executor(), handler, config, timer_factory};

    bool disconnected_called = false;
    handler.on_disconnected_callback = [&](const std::error_code& ec, bool) {
        CHECK(ec); // Should have an error
        disconnected_called = true;
        io_context.stop();
    };

    const lux::net::base::endpoint invalid_endpoint{*lux::net::base::make_address_v4("255.255.255.255"), 1};
    const auto result = socket.connect(invalid_endpoint);

    CHECK_FALSE(result); // connect() should return no error (async operation started)

    io_context.run_for(std::chrono::milliseconds{100});
    CHECK(disconnected_called);
}

LUX_TEST_CASE("tcp_socket", "returns error when connecting while already connecting", "[io][net][tcp]")
{
    boost::asio::io_context io_context;
    test_tcp_socket_handler handler;
    const auto config = create_default_config();
    lux::time::timer_factory timer_factory{io_context.get_executor()};
    lux::net::tcp_socket socket{io_context.get_executor(), handler, config, timer_factory};

    const lux::net::base::endpoint endpoint{lux::net::base::localhost, 12345};

    const auto result1 = socket.connect(endpoint);
    CHECK_FALSE(result1); // First connect should succeed

    const auto result2 = socket.connect(endpoint);
    CHECK(result2); // Second connect should fail
    CHECK(result2 == std::make_error_code(std::errc::operation_in_progress));
}

LUX_TEST_CASE("tcp_socket", "succeeds when disconnecting while already disconnected", "[io][net][tcp]")
{
    boost::asio::io_context io_context;
    test_tcp_socket_handler handler;
    const auto config = create_default_config();
    lux::time::timer_factory timer_factory{io_context.get_executor()};
    lux::net::tcp_socket socket{io_context.get_executor(), handler, config, timer_factory};

    const auto result1 = socket.disconnect(false);
    const auto result2 = socket.disconnect(true);

    CHECK_FALSE(result1);
    CHECK_FALSE(result2);
}

LUX_TEST_CASE("tcp_socket", "returns error when sending data while disconnected", "[io][net][tcp]")
{
    boost::asio::io_context io_context;
    test_tcp_socket_handler handler;
    const auto config = create_default_config();
    lux::time::timer_factory timer_factory{io_context.get_executor()};
    lux::net::tcp_socket socket{io_context.get_executor(), handler, config, timer_factory};

    const std::array<std::byte, 3> data{std::byte{'a'}, std::byte{'b'}, std::byte{'c'}};

    const auto result = socket.send(std::span<const std::byte>{data});
    CHECK(result); // Should return error
    CHECK(result == std::make_error_code(std::errc::not_connected));

    io_context.run_for(std::chrono::milliseconds(50));
    CHECK(handler.data_sent_calls.empty());
}

LUX_TEST_CASE("tcp_socket", "connects successfully to localhost server", "[io][net][tcp]")
{
    boost::asio::io_context io_context;
    test_tcp_socket_handler handler;
    const auto config = create_default_config();
    lux::time::timer_factory timer_factory{io_context.get_executor()};
    lux::net::tcp_socket socket{io_context.get_executor(), handler, config, timer_factory};

    // Create a simple TCP server
    boost::asio::ip::tcp::acceptor acceptor{io_context, boost::asio::ip::tcp::endpoint{boost::asio::ip::tcp::v4(), 0}};
    const auto server_port = acceptor.local_endpoint().port();

    bool connected_called = false;
    handler.on_connected_callback = [&]() {
        connected_called = true;
        io_context.stop();
    };

    // Start accepting connections
    boost::asio::ip::tcp::socket server_socket{io_context};
    acceptor.async_accept(server_socket, [](const boost::system::error_code&) {});

    const lux::net::base::endpoint endpoint{lux::net::base::localhost, server_port};
    const auto result = socket.connect(endpoint);
    CHECK_FALSE(result);

    io_context.run_for(std::chrono::milliseconds{100});
    CHECK(connected_called);
    CHECK(socket.is_connected());
    CHECK(socket.local_endpoint().has_value());
    CHECK(socket.remote_endpoint().has_value());

    // Clean up
    socket.disconnect(false);
    acceptor.close();
}

LUX_TEST_CASE("tcp_socket", "connects and exchanges data using hostname endpoint", "[io][net][tcp]")
{
    boost::asio::io_context io_context;
    test_tcp_socket_handler handler;
    const auto config = create_default_config();
    lux::time::timer_factory timer_factory{io_context.get_executor()};
    lux::net::tcp_socket socket{io_context.get_executor(), handler, config, timer_factory};

    // Create echo server
    boost::asio::ip::tcp::acceptor acceptor{io_context, boost::asio::ip::tcp::endpoint{boost::asio::ip::tcp::v4(), 0}};
    const auto server_port = acceptor.local_endpoint().port();

    boost::asio::ip::tcp::socket server_socket{io_context};
    std::array<char, 1024> server_buffer{};

    bool connected = false;
    bool data_sent = false;
    bool data_received = false;

    handler.on_connected_callback = [&]() {
        connected = true;

        // Send test data after connection
        const std::array<std::byte, 8> test_data{std::byte{'h'},
                                                 std::byte{'o'},
                                                 std::byte{'s'},
                                                 std::byte{'t'},
                                                 std::byte{'n'},
                                                 std::byte{'a'},
                                                 std::byte{'m'},
                                                 std::byte{'e'}};
        socket.send(std::span<const std::byte>{test_data});
    };

    handler.on_data_sent_callback = [&](const std::span<const std::byte>& sent_data) {
        CHECK(sent_data.size() == 8); // "hostname"
        data_sent = true;
    };

    handler.on_data_read_callback = [&](const std::span<const std::byte>& received_data) {
        CHECK(received_data.size() == 8); // Echo back "hostname"
        CHECK(received_data[0] == std::byte{'h'});
        CHECK(received_data[1] == std::byte{'o'});
        CHECK(received_data[2] == std::byte{'s'});
        CHECK(received_data[3] == std::byte{'t'});
        CHECK(received_data[4] == std::byte{'n'});
        CHECK(received_data[5] == std::byte{'a'});
        CHECK(received_data[6] == std::byte{'m'});
        CHECK(received_data[7] == std::byte{'e'});
        data_received = true;
        io_context.stop();
    };

    // Echo server setup
    acceptor.async_accept(server_socket, [&](const boost::system::error_code& ec) {
        if (!ec)
        {
            server_socket.async_read_some(boost::asio::buffer(server_buffer),
                                          [&](const boost::system::error_code& read_ec, std::size_t bytes_read) {
                                              if (!read_ec && bytes_read > 0)
                                              {
                                                  boost::asio::async_write(
                                                      server_socket,
                                                      boost::asio::buffer(server_buffer.data(), bytes_read),
                                                      [](const boost::system::error_code&, std::size_t) {});
                                              }
                                          });
        }
    });

    // Connect using hostname instead of IP
    const lux::net::base::hostname_endpoint host_ep{"127.0.0.1", server_port}; // Use IP as hostname for testing
    const auto result = socket.connect(host_ep);
    CHECK_FALSE(result);

    io_context.run_for(std::chrono::milliseconds{300});

    CHECK(connected);
    CHECK(data_sent);
    CHECK(data_received);

    // Clean up
    server_socket.close();
    acceptor.close();

    // We don't need to explicitly disconnect the socket here since destructors will handle it
}

LUX_TEST_CASE("tcp_socket", "fails to connect using invalid hostname", "[io][net][tcp]")
{
    boost::asio::io_context io_context;
    test_tcp_socket_handler handler;
    const auto config = create_default_config();
    lux::time::timer_factory timer_factory{io_context.get_executor()};
    lux::net::tcp_socket socket{io_context.get_executor(), handler, config, timer_factory};

    bool disconnected_called = false;
    handler.on_disconnected_callback = [&](const std::error_code& ec, bool) {
        CHECK(ec); // Should have an error (DNS resolution failure)
        disconnected_called = true;
        io_context.stop();
    };

    // Use non-existent hostname
    const lux::net::base::hostname_endpoint invalid_host{"255.255.255.255", 80};
    const auto result = socket.connect(invalid_host);
    CHECK_FALSE(result); // Should not return error immediately (async operation)

    io_context.run_for(std::chrono::milliseconds{300}); // Give more time for DNS resolution failure
    CHECK(disconnected_called);
    CHECK_FALSE(socket.is_connected());
}

LUX_TEST_CASE("tcp_socket", "sends and receives data with echo server", "[io][net][tcp]")
{
    boost::asio::io_context io_context;
    test_tcp_socket_handler handler;
    const auto config = create_default_config();
    lux::time::timer_factory timer_factory{io_context.get_executor()};
    lux::net::tcp_socket socket{io_context.get_executor(), handler, config, timer_factory};

    // Create a simple echo server
    boost::asio::ip::tcp::acceptor acceptor{io_context, boost::asio::ip::tcp::endpoint{boost::asio::ip::tcp::v4(), 0}};
    const auto server_port = acceptor.local_endpoint().port();

    boost::asio::ip::tcp::socket server_socket{io_context};
    std::array<char, 1024> server_buffer{};

    bool data_sent = false;
    bool data_received = false;

    handler.on_connected_callback = [&]() {
        // Send data once connected
        const std::array<std::byte, 5> test_data{std::byte{'h'},
                                                 std::byte{'e'},
                                                 std::byte{'l'},
                                                 std::byte{'l'},
                                                 std::byte{'o'}};

        const auto ec1 = socket.send(std::span<const std::byte>{test_data});
        CHECK_FALSE(ec1); // Should not return an error

        const auto ec2 = socket.send(std::span<const std::byte>{});
        CHECK(ec2); // Sending empty data should return error
    };

    handler.on_data_sent_callback = [&](const std::span<const std::byte>& sent_data) {
        CHECK(sent_data.size() == 5);
        CHECK(sent_data[0] == std::byte{'h'});
        CHECK(sent_data[1] == std::byte{'e'});
        CHECK(sent_data[2] == std::byte{'l'});
        CHECK(sent_data[3] == std::byte{'l'});
        CHECK(sent_data[4] == std::byte{'o'});
        data_sent = true;
    };

    handler.on_data_read_callback = [&](const std::span<const std::byte>& received_data) {
        CHECK(received_data.size() == 5);
        CHECK(received_data[0] == std::byte{'h'});
        CHECK(received_data[1] == std::byte{'e'});
        CHECK(received_data[2] == std::byte{'l'});
        CHECK(received_data[3] == std::byte{'l'});
        CHECK(received_data[4] == std::byte{'o'});
        data_received = true;
        io_context.stop();
    };

    // Echo server logic
    acceptor.async_accept(server_socket, [&](const boost::system::error_code& ec) {
        if (!ec)
        {
            server_socket.async_read_some(boost::asio::buffer(server_buffer),
                                          [&](const boost::system::error_code& read_ec, std::size_t bytes_read) {
                                              if (!read_ec && bytes_read > 0)
                                              {
                                                  // Echo back the data
                                                  boost::asio::async_write(
                                                      server_socket,
                                                      boost::asio::buffer(server_buffer.data(), bytes_read),
                                                      [](const boost::system::error_code&, std::size_t) {});
                                              }
                                          });
        }
    });

    const lux::net::base::endpoint endpoint{lux::net::base::localhost, server_port};
    const auto result = socket.connect(endpoint);
    CHECK_FALSE(result);

    io_context.run_for(std::chrono::milliseconds{200});

    CHECK(data_sent);
    CHECK(data_received);

    // Clean up
    socket.disconnect(false);
    server_socket.close();
    acceptor.close();
}

LUX_TEST_CASE("tcp_socket", "queues multiple send operations correctly", "[io][net][tcp]")
{
    boost::asio::io_context io_context;
    test_tcp_socket_handler handler;
    const auto config = create_default_config();
    lux::time::timer_factory timer_factory{io_context.get_executor()};
    lux::net::tcp_socket socket{io_context.get_executor(), handler, config, timer_factory};

    // Create a server that accepts but doesn't read (to test queuing)
    boost::asio::ip::tcp::acceptor acceptor{io_context, boost::asio::ip::tcp::endpoint{boost::asio::ip::tcp::v4(), 0}};
    const auto server_port = acceptor.local_endpoint().port();

    boost::asio::ip::tcp::socket server_socket{io_context};

    int send_count = 0;
    handler.on_connected_callback = [&]() {
        // Send multiple messages
        const std::array<std::byte, 3> data1{std::byte{'1'}, std::byte{'2'}, std::byte{'3'}};
        const std::array<std::byte, 3> data2{std::byte{'4'}, std::byte{'5'}, std::byte{'6'}};
        const std::array<std::byte, 3> data3{std::byte{'7'}, std::byte{'8'}, std::byte{'9'}};

        socket.send(std::span<const std::byte>{data1});
        socket.send(std::span<const std::byte>{data2});
        socket.send(std::span<const std::byte>{data3});
    };

    handler.on_data_sent_callback = [&](const std::span<const std::byte>& sent_data) {
        CHECK(sent_data.size() == 3);
        send_count++;

        if (send_count == 3)
        {
            io_context.stop();
        }
    };

    acceptor.async_accept(server_socket, [](const boost::system::error_code&) {});

    const lux::net::base::endpoint endpoint{lux::net::base::localhost, server_port};
    const auto result = socket.connect(endpoint);
    CHECK_FALSE(result);

    io_context.run_for(std::chrono::milliseconds{200});
    CHECK(send_count == 3);

    // Clean up
    socket.disconnect(false);
    server_socket.close();
    acceptor.close();
}

LUX_TEST_CASE("tcp_socket", "sends pending data when disconnecting gracefully", "[io][net][tcp]")
{
    boost::asio::io_context io_context;
    test_tcp_socket_handler handler;
    const auto config = create_default_config();
    lux::time::timer_factory timer_factory{io_context.get_executor()};
    lux::net::tcp_socket socket{io_context.get_executor(), handler, config, timer_factory};

    // Create a server
    boost::asio::ip::tcp::acceptor acceptor{io_context, boost::asio::ip::tcp::endpoint{boost::asio::ip::tcp::v4(), 0}};
    const auto server_port = acceptor.local_endpoint().port();

    boost::asio::ip::tcp::socket server_socket{io_context};

    bool data_sent = false;
    bool disconnected = false;

    handler.on_connected_callback = [&]() {
        const std::array<std::byte, 4> data{std::byte{'t'}, std::byte{'e'}, std::byte{'s'}, std::byte{'t'}};
        socket.send(std::span<const std::byte>{data});
        socket.disconnect(true); // Graceful disconnect - should send pending data
    };

    handler.on_data_sent_callback = [&](const std::span<const std::byte>&) { data_sent = true; };

    handler.on_disconnected_callback = [&](const std::error_code& ec, bool) {
        CHECK_FALSE(ec); // Graceful disconnect should not have error
        disconnected = true;
        io_context.stop();
    };

    acceptor.async_accept(server_socket, [](const boost::system::error_code&) {});

    const lux::net::base::endpoint endpoint{lux::net::base::localhost, server_port};
    const auto result = socket.connect(endpoint);
    CHECK_FALSE(result);

    io_context.run_for(std::chrono::milliseconds{200});

    CHECK(data_sent);
    CHECK(disconnected);

    // Clean up
    server_socket.close();
    acceptor.close();
}

LUX_TEST_CASE("tcp_socket", "reports timed_out when a graceful disconnect cannot flush to the peer", "[io][net][tcp]")
{
    boost::asio::io_context io_context{};
    test_tcp_socket_handler handler{};
    auto config = create_default_config();
    config.graceful_disconnect_timeout = std::chrono::milliseconds{200};
    lux::time::timer_factory timer_factory{io_context.get_executor()};
    lux::net::tcp_socket socket{io_context.get_executor(), handler, config, timer_factory};

    boost::asio::ip::tcp::acceptor acceptor{io_context, boost::asio::ip::tcp::endpoint{boost::asio::ip::tcp::v4(), 0}};
    boost::asio::ip::tcp::socket server_socket{io_context}; // Accepts the connection and never reads from it
    acceptor.async_accept(server_socket, [](const boost::system::error_code&) {});

    SECTION("Peer that never reads gets the connection closed once the timeout expires")
    {
        REQUIRE_FALSE(
            socket.connect(lux::net::base::endpoint{lux::net::base::localhost, acceptor.local_endpoint().port()}));
        const auto connect_start = std::chrono::steady_clock::now();
        while (!socket.is_connected() && std::chrono::steady_clock::now() - connect_start < std::chrono::seconds{2})
        {
            io_context.run_for(std::chrono::milliseconds{10});
        }
        REQUIRE(socket.is_connected());

        // Far more than the loopback socket buffers hold, so the write can't finish while the server doesn't read
        const std::vector<std::byte> payload(64 * 1024 * 1024, std::byte{'x'});
        REQUIRE_FALSE(socket.send(std::span<const std::byte>{payload}));
        REQUIRE_FALSE(socket.disconnect(true));

        const auto start = std::chrono::steady_clock::now();
        io_context.restart();
        while (handler.disconnected_calls.empty() && std::chrono::steady_clock::now() - start < std::chrono::seconds{3})
        {
            io_context.run_for(std::chrono::milliseconds{10});
        }
        const auto elapsed = std::chrono::steady_clock::now() - start;

        REQUIRE(handler.disconnected_calls.size() == 1);
        CHECK(handler.disconnected_calls.front() == std::make_error_code(std::errc::timed_out));
        CHECK(handler.will_reconnect_flags.front() == false);
        CHECK(elapsed >= std::chrono::milliseconds{150});
        CHECK(handler.data_sent_calls.empty());
    }

    server_socket.close();
    acceptor.close();
}

LUX_TEST_CASE("tcp_socket", "discards pending data when disconnecting immediately", "[io][net][tcp]")
{
    boost::asio::io_context io_context;
    test_tcp_socket_handler handler;
    const auto config = create_default_config();
    lux::time::timer_factory timer_factory{io_context.get_executor()};
    lux::net::tcp_socket socket{io_context.get_executor(), handler, config, timer_factory};

    // Create a server
    boost::asio::ip::tcp::acceptor acceptor{io_context, boost::asio::ip::tcp::endpoint{boost::asio::ip::tcp::v4(), 0}};
    const auto server_port = acceptor.local_endpoint().port();

    boost::asio::ip::tcp::socket server_socket{io_context};

    bool data_sent = false;
    bool disconnected = false;

    handler.on_connected_callback = [&]() {
        const std::array<std::byte, 4> data{std::byte{'t'}, std::byte{'e'}, std::byte{'s'}, std::byte{'t'}};
        socket.send(std::span<const std::byte>{data});
        socket.disconnect(false); // Immediate disconnect - may not send pending data
    };

    handler.on_disconnected_callback = [&](const std::error_code& ec, bool) {
        CHECK_FALSE(ec); // Manual disconnect should not have error
        disconnected = true;
        io_context.stop();
    };

    handler.on_data_sent_callback = [&](const std::span<const std::byte>&) { data_sent = true; };

    acceptor.async_accept(server_socket, [](const boost::system::error_code&) {});

    const lux::net::base::endpoint endpoint{lux::net::base::localhost, server_port};
    const auto result = socket.connect(endpoint);
    CHECK_FALSE(result);

    io_context.run_for(std::chrono::milliseconds{100});

    CHECK(disconnected);
    CHECK_FALSE(data_sent); // Data should not have been sent due to immediate disconnect

    // Clean up
    server_socket.close();
    acceptor.close();
}

LUX_TEST_CASE("tcp_socket", "completes full lifecycle of connect, send, receive, disconnect", "[io][net][tcp]")
{
    boost::asio::io_context io_context;
    test_tcp_socket_handler handler;
    const auto config = create_default_config();
    lux::time::timer_factory timer_factory{io_context.get_executor()};
    lux::net::tcp_socket socket{io_context.get_executor(), handler, config, timer_factory};

    // Create echo server
    boost::asio::ip::tcp::acceptor acceptor{io_context, boost::asio::ip::tcp::endpoint{boost::asio::ip::tcp::v4(), 0}};
    const auto server_port = acceptor.local_endpoint().port();

    boost::asio::ip::tcp::socket server_socket{io_context};
    std::array<char, 1024> server_buffer{};

    bool connected = false;
    bool data_sent = false;
    bool data_received = false;
    bool disconnected = false;

    handler.on_connected_callback = [&]() {
        connected = true;
        CHECK(socket.is_connected());
        CHECK(socket.local_endpoint().has_value());
        CHECK(socket.remote_endpoint().has_value());

        const std::array<std::byte, 9> test_data{std::byte{'l'},
                                                 std::byte{'i'},
                                                 std::byte{'f'},
                                                 std::byte{'e'},
                                                 std::byte{'c'},
                                                 std::byte{'y'},
                                                 std::byte{'c'},
                                                 std::byte{'l'},
                                                 std::byte{'e'}};
        socket.send(std::span<const std::byte>{test_data});
    };

    handler.on_data_sent_callback = [&](const std::span<const std::byte>& sent_data) {
        CHECK(sent_data.size() == 9);
        data_sent = true;
    };

    handler.on_data_read_callback = [&](const std::span<const std::byte>& received_data) {
        CHECK(received_data.size() == 9);
        data_received = true;

        // Disconnect after receiving echo
        socket.disconnect(true);
    };

    handler.on_disconnected_callback = [&](const std::error_code& ec, bool) {
        CHECK_FALSE(ec);
        disconnected = true;
        CHECK_FALSE(socket.is_connected());
        io_context.stop();
    };

    // Echo server setup
    acceptor.async_accept(server_socket, [&](const boost::system::error_code& ec) {
        if (!ec)
        {
            server_socket.async_read_some(boost::asio::buffer(server_buffer),
                                          [&](const boost::system::error_code& read_ec, std::size_t bytes_read) {
                                              if (!read_ec && bytes_read > 0)
                                              {
                                                  boost::asio::async_write(
                                                      server_socket,
                                                      boost::asio::buffer(server_buffer.data(), bytes_read),
                                                      [](const boost::system::error_code&, std::size_t) {});
                                              }
                                          });
        }
    });

    const lux::net::base::endpoint endpoint{lux::net::base::localhost, server_port};
    const auto connect_result = socket.connect(endpoint);
    CHECK_FALSE(connect_result);

    io_context.run_for(std::chrono::milliseconds{300});

    CHECK(connected);
    CHECK(data_sent);
    CHECK(data_received);
    CHECK(disconnected);

    // Clean up
    server_socket.close();
    acceptor.close();
}

LUX_TEST_CASE("tcp_socket", "retries connection using exponential backoff policy", "[io][net][tcp]")
{
    boost::asio::io_context io_context;
    test_tcp_socket_handler handler;

    auto config = create_default_config();
    config.reconnect.enabled = true;
    config.reconnect.reconnect_policy.strategy = lux::time::base::retry_policy::backoff_strategy::exponential_backoff;
    config.reconnect.reconnect_policy.max_attempts = 2;
    config.reconnect.reconnect_policy.base_delay = std::chrono::milliseconds{10};
    config.reconnect.reconnect_policy.max_delay = std::chrono::milliseconds{50};

    lux::time::timer_factory timer_factory{io_context.get_executor()};
    lux::net::tcp_socket socket{io_context.get_executor(), handler, config, timer_factory};

    boost::asio::ip::tcp::acceptor acceptor{io_context, boost::asio::ip::tcp::endpoint{boost::asio::ip::tcp::v4(), 0}};
    const auto server_port = acceptor.local_endpoint().port();
    acceptor.close();

    handler.on_disconnected_callback = [&](const std::error_code& ec, bool will_reconnect) {
        CHECK(ec);

        if (handler.disconnected_calls.size() < 3) // 1 initial + 2 reconnect attempts
        {
            CHECK(will_reconnect);
        }
        else
        {
            CHECK_FALSE(will_reconnect);
            io_context.stop();
        }
    };

    const lux::net::base::endpoint endpoint{lux::net::base::localhost, server_port};
    const auto ec = socket.connect(endpoint);
    CHECK_FALSE(ec);

    io_context.run_for(std::chrono::seconds{10});

    CHECK(handler.disconnected_calls.size() == 3);
    REQUIRE(handler.will_reconnect_flags.size() == 3);
    CHECK(handler.will_reconnect_flags[0] == true);  // First reconnect attempt
    CHECK(handler.will_reconnect_flags[1] == true);  // Second reconnect attempt
    CHECK(handler.will_reconnect_flags[2] == false); // No more reconnect attempts
}

LUX_TEST_CASE("tcp_socket", "reconnects successfully when server becomes available", "[io][net][tcp]")
{
    boost::asio::io_context io_context;
    test_tcp_socket_handler handler;

    auto config = create_default_config();
    config.reconnect.enabled = true;
    config.reconnect.reconnect_policy.max_attempts = 5;
    config.reconnect.reconnect_policy.base_delay = std::chrono::milliseconds{50};

    lux::time::timer_factory timer_factory{io_context.get_executor()};
    lux::net::tcp_socket socket{io_context.get_executor(), handler, config, timer_factory};

    boost::asio::ip::tcp::acceptor acceptor{io_context, boost::asio::ip::tcp::endpoint{boost::asio::ip::tcp::v4(), 0}};
    const auto server_port = acceptor.local_endpoint().port();
    acceptor.close();

    std::size_t disconnect_with_error = 0;
    boost::asio::ip::tcp::socket server_socket{io_context};

    handler.on_disconnected_callback = [&](const std::error_code& ec, bool) {
        if (ec)
        {
            ++disconnect_with_error;

            if (disconnect_with_error == 1)
            {
                acceptor.open(boost::asio::ip::tcp::v4());
                acceptor.bind(boost::asio::ip::tcp::endpoint{boost::asio::ip::tcp::v4(), server_port});
                acceptor.listen();
                acceptor.async_accept(server_socket, [](const boost::system::error_code&) {});
            }
        }
    };

    handler.on_connected_callback = [&]() { io_context.stop(); };

    const lux::net::base::endpoint endpoint{lux::net::base::localhost, server_port};
    const auto ec = socket.connect(endpoint);
    CHECK_FALSE(ec);

    io_context.run_for(std::chrono::seconds{10});

    CHECK(handler.connected_calls == 1);
    CHECK(socket.is_connected());

    socket.disconnect(false);
    server_socket.close();
    acceptor.close();
}

LUX_TEST_CASE("tcp_socket", "stops reconnection attempts after manual disconnect", "[io][net][tcp]")
{
    boost::asio::io_context io_context;
    test_tcp_socket_handler handler;

    auto config = create_default_config();
    config.reconnect.enabled = true;
    config.reconnect.reconnect_policy.max_attempts = std::nullopt;
    config.reconnect.reconnect_policy.base_delay = std::chrono::milliseconds{50};

    lux::time::timer_factory timer_factory{io_context.get_executor()};
    lux::net::tcp_socket socket{io_context.get_executor(), handler, config, timer_factory};

    boost::asio::ip::tcp::acceptor acceptor{io_context, boost::asio::ip::tcp::endpoint{boost::asio::ip::tcp::v4(), 0}};
    const auto server_port = acceptor.local_endpoint().port();
    acceptor.close();

    std::size_t disconnect_with_error = 0;
    handler.on_disconnected_callback = [&](const std::error_code& ec, bool will_reconnect) {
        if (ec)
        {
            CHECK(will_reconnect);
            ++disconnect_with_error;

            if (disconnect_with_error == 1)
            {
                socket.disconnect(false);
                io_context.stop();
            }
        }
    };

    const lux::net::base::endpoint endpoint{lux::net::base::localhost, server_port};
    const auto result = socket.connect(endpoint);
    CHECK_FALSE(result);

    io_context.run_for(std::chrono::seconds{10});

    CHECK(disconnect_with_error == 1);
    CHECK(handler.disconnected_calls.size() == 1);
    REQUIRE(handler.will_reconnect_flags.size() == 1);
    CHECK(handler.will_reconnect_flags[0] == true); // First reconnect attempt but then manual disconnect stops further
                                                    // attempts with no more calls (already disconnected)
}

LUX_TEST_CASE("ssl_tcp_socket", "constructs successfully with SSL context", "[io][net][tcp][ssl]")
{
    boost::asio::io_context io_context;
    test_tcp_socket_handler handler;
    const auto config = create_default_config();
    lux::time::timer_factory timer_factory{io_context.get_executor()};
    auto ssl_ctx = lux::test::net::create_ssl_client_context();

    std::optional<lux::net::ssl_tcp_socket> socket;
    REQUIRE_NOTHROW(socket.emplace(io_context.get_executor(), handler, config, timer_factory, ssl_ctx));

    CHECK_FALSE(socket->is_connected());
    CHECK_FALSE(socket->local_endpoint().has_value());
    CHECK_FALSE(socket->remote_endpoint().has_value());
}

LUX_TEST_CASE("ssl_tcp_socket", "fails to connect to invalid endpoint", "[io][net][tcp][ssl]")
{
    boost::asio::io_context io_context;
    test_tcp_socket_handler handler;
    const auto config = create_default_config();
    lux::time::timer_factory timer_factory{io_context.get_executor()};
    auto ssl_ctx = lux::test::net::create_ssl_client_context();

    lux::net::ssl_tcp_socket socket{io_context.get_executor(), handler, config, timer_factory, ssl_ctx};

    bool disconnected_called = false;
    handler.on_disconnected_callback = [&](const std::error_code& ec, bool) {
        CHECK(ec);
        disconnected_called = true;
        io_context.stop();
    };

    const lux::net::base::endpoint invalid_endpoint{*lux::net::base::make_address_v4("255.255.255.255"), 1};
    const auto result = socket.connect(invalid_endpoint);

    CHECK_FALSE(result);

    io_context.run_for(std::chrono::milliseconds{100});
    CHECK(disconnected_called);
}

LUX_TEST_CASE("ssl_tcp_socket", "returns error when sending data while disconnected", "[io][net][tcp][ssl]")
{
    boost::asio::io_context io_context;
    test_tcp_socket_handler handler;
    const auto config = create_default_config();
    lux::time::timer_factory timer_factory{io_context.get_executor()};
    auto ssl_ctx = lux::test::net::create_ssl_client_context();

    lux::net::ssl_tcp_socket socket{io_context.get_executor(), handler, config, timer_factory, ssl_ctx};

    const std::array<std::byte, 3> data{std::byte{'a'}, std::byte{'b'}, std::byte{'c'}};

    const auto result = socket.send(std::span<const std::byte>{data});
    CHECK(result);
    CHECK(result == std::make_error_code(std::errc::not_connected));

    io_context.run_for(std::chrono::milliseconds(50));
    CHECK(handler.data_sent_calls.empty());
}

LUX_TEST_CASE("ssl_tcp_socket", "succeeds when disconnecting while already disconnected", "[io][net][tcp][ssl]")
{
    boost::asio::io_context io_context;
    test_tcp_socket_handler handler;
    const auto config = create_default_config();
    lux::time::timer_factory timer_factory{io_context.get_executor()};
    auto ssl_ctx = lux::test::net::create_ssl_client_context();

    lux::net::ssl_tcp_socket socket{io_context.get_executor(), handler, config, timer_factory, ssl_ctx};

    const auto result1 = socket.disconnect(false);
    const auto result2 = socket.disconnect(true);

    CHECK_FALSE(result1);
    CHECK_FALSE(result2);
}

LUX_TEST_CASE("ssl_tcp_socket", "returns error when connecting while already connecting", "[io][net][tcp][ssl]")
{
    boost::asio::io_context io_context;
    test_tcp_socket_handler handler;
    const auto config = create_default_config();
    lux::time::timer_factory timer_factory{io_context.get_executor()};
    auto ssl_ctx = lux::test::net::create_ssl_client_context();

    lux::net::ssl_tcp_socket socket{io_context.get_executor(), handler, config, timer_factory, ssl_ctx};

    const lux::net::base::endpoint endpoint{lux::net::base::localhost, 12345};

    const auto result1 = socket.connect(endpoint);
    CHECK_FALSE(result1); // First connect should succeed

    const auto result2 = socket.connect(endpoint);
    CHECK(result2); // Second connect should fail
    CHECK(result2 == std::make_error_code(std::errc::operation_in_progress));
}

LUX_TEST_CASE("ssl_tcp_socket",
              "completes handshake successfully without certificate verification",
              "[io][net][tcp][ssl]")
{
    boost::asio::io_context io_context;
    test_tcp_socket_handler handler;
    const auto config = create_default_config();
    lux::time::timer_factory timer_factory{io_context.get_executor()};

    auto client_ssl_ctx = lux::test::net::create_ssl_client_context();
    auto server_ssl_ctx = lux::test::net::create_ssl_server_context();

    lux::net::ssl_tcp_socket client_socket{io_context.get_executor(), handler, config, timer_factory, client_ssl_ctx};

    // Create SSL server
    boost::asio::ip::tcp::acceptor acceptor{io_context, boost::asio::ip::tcp::endpoint{boost::asio::ip::tcp::v4(), 0}};
    const auto server_port = acceptor.local_endpoint().port();

    boost::asio::ip::tcp::socket tcp_socket{io_context};
    std::optional<boost::asio::ssl::stream<boost::asio::ip::tcp::socket>> ssl_server_stream;

    bool client_connected = false;
    bool handshake_failed = false;
    bool handshake_completed = false;

    handler.on_connected_callback = [&]() {
        client_connected = true;
        io_context.stop();
    };
    handler.on_disconnected_callback = [&](const std::error_code& ec, bool) {
        if (ec && !client_connected)
        {
            handshake_failed = true;
        }
    };

    // SSL server accepts connection and performs handshake
    acceptor.async_accept(tcp_socket, [&](const boost::system::error_code& ec) {
        if (!ec)
        {
            ssl_server_stream.emplace(std::move(tcp_socket), server_ssl_ctx);
            ssl_server_stream->async_handshake(boost::asio::ssl::stream_base::server,
                                               [&](const boost::system::error_code& handshake_ec) {
                                                   if (handshake_ec)
                                                   {
                                                       handshake_failed = true;
                                                   }
                                                   else
                                                   {
                                                       handshake_completed = true;
                                                   }
                                               });
        }
    });

    const lux::net::base::endpoint endpoint{lux::net::base::localhost, server_port};
    const auto result = client_socket.connect(endpoint);
    CHECK_FALSE(result);

    io_context.run_for(std::chrono::milliseconds{200});

    CHECK(client_connected);
    CHECK_FALSE(handshake_failed);
    CHECK(handshake_completed);
    CHECK(client_socket.is_connected());

    client_socket.disconnect(false);
    if (ssl_server_stream)
    {
        boost::system::error_code ignored_ec;
        ssl_server_stream->lowest_layer().close(ignored_ec);
    }
    acceptor.close();
}

LUX_TEST_CASE("tcp_socket", "keeps socket closed when hostname resolve completes after disconnect", "[io][net][tcp]")
{
    boost::asio::io_context io_context;
    test_tcp_socket_handler handler;
    const auto config = create_default_config();
    lux::time::timer_factory timer_factory{io_context.get_executor()};
    lux::net::tcp_socket socket{io_context.get_executor(), handler, config, timer_factory};

    boost::asio::ip::tcp::acceptor acceptor{io_context, boost::asio::ip::tcp::endpoint{boost::asio::ip::tcp::v4(), 0}};
    const auto server_port = acceptor.local_endpoint().port();

    boost::asio::ip::tcp::socket server_socket{io_context};
    acceptor.async_accept(server_socket, [](const boost::system::error_code&) {});

    SECTION("Reconnecting after disconnect during resolve connects once")
    {
        const lux::net::base::hostname_endpoint host_ep{"127.0.0.1", server_port};
        REQUIRE_FALSE(socket.connect(host_ep));
        REQUIRE_FALSE(socket.disconnect(false));

        // Let the resolve finish; it must not reopen the socket behind the disconnect
        io_context.run_for(std::chrono::milliseconds{200});
        CHECK(handler.connected_calls == 0);

        handler.on_connected_callback = [&]() { io_context.stop(); };

        const lux::net::base::endpoint endpoint{lux::net::base::localhost, server_port};
        CHECK_FALSE(socket.connect(endpoint));

        io_context.restart();
        io_context.run_for(std::chrono::milliseconds{200});

        CHECK(handler.connected_calls == 1);
        CHECK(socket.is_connected());
    }

    socket.disconnect(false);
    acceptor.close();
}

LUX_TEST_CASE("tcp_socket", "delivers whole queued payload to peer when disconnecting gracefully", "[io][net][tcp]")
{
    boost::asio::io_context io_context;
    test_tcp_socket_handler handler;
    const auto config = create_default_config();
    lux::time::timer_factory timer_factory{io_context.get_executor()};
    lux::net::tcp_socket socket{io_context.get_executor(), handler, config, timer_factory};

    boost::asio::ip::tcp::acceptor acceptor{io_context, boost::asio::ip::tcp::endpoint{boost::asio::ip::tcp::v4(), 0}};
    const auto server_port = acceptor.local_endpoint().port();

    boost::asio::ip::tcp::socket server_socket{io_context};
    std::array<char, 64 * 1024> server_buffer{};
    std::size_t server_bytes_received{0};
    bool server_got_eof{false};

    // Too large to fit into the socket buffers, so the write is still pending when the receive side is shut down
    const std::vector<std::byte> payload(8 * 1024 * 1024, std::byte{'x'});

    std::function<void()> server_read = [&]() {
        server_socket.async_read_some(boost::asio::buffer(server_buffer),
                                      [&](const boost::system::error_code& ec, std::size_t size) {
                                          server_bytes_received += size;
                                          if (ec)
                                          {
                                              server_got_eof = ec == boost::asio::error::eof;
                                              return;
                                          }
                                          server_read();
                                      });
    };

    acceptor.async_accept(server_socket, [&](const boost::system::error_code& ec) {
        if (!ec)
        {
            server_read();
        }
    });

    bool disconnected{false};
    handler.on_connected_callback = [&]() {
        // Posted, so the socket has started its read before the receive side is shut down
        boost::asio::post(io_context, [&]() {
            REQUIRE_FALSE(socket.send(std::span<const std::byte>{payload}));
            REQUIRE_FALSE(socket.disconnect(true));
        });
    };
    handler.on_disconnected_callback = [&](const std::error_code& ec, bool) {
        CHECK_FALSE(ec);
        disconnected = true;
    };

    SECTION("Peer receives every byte followed by EOF")
    {
        const lux::net::base::endpoint endpoint{lux::net::base::localhost, server_port};
        REQUIRE_FALSE(socket.connect(endpoint));

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
        while (!(disconnected && server_got_eof) && std::chrono::steady_clock::now() < deadline)
        {
            io_context.run_one_for(std::chrono::milliseconds{10});
        }

        CHECK(disconnected);
        CHECK(server_got_eof);
        CHECK(server_bytes_received == payload.size());
        CHECK(handler.data_sent_calls.size() == 1);
    }

    server_socket.close();
    acceptor.close();
}

namespace {

// Accepts one TLS connection; when answer_close_notify is set, replies to the client's close_notify with its own
class test_ssl_server
{
public:
    test_ssl_server(boost::asio::io_context& io_context,
                    const bool answer_close_notify,
                    const lux::test::net::test_certificate& certificate = lux::test::net::create_test_certificate())
        : ssl_context_{lux::test::net::create_ssl_server_context(certificate)},
          acceptor_{io_context, boost::asio::ip::tcp::endpoint{boost::asio::ip::make_address("127.0.0.1"), 0}},
          socket_{io_context},
          answer_close_notify_{answer_close_notify}
    {
        acceptor_.async_accept(socket_, [this](const boost::system::error_code& ec) {
            if (ec)
            {
                return;
            }

            stream_.emplace(lux::move(socket_), ssl_context_);
            stream_->async_handshake(boost::asio::ssl::stream_base::server,
                                     [this](const boost::system::error_code& handshake_ec) {
                                         if (!handshake_ec && answer_close_notify_)
                                         {
                                             wait_for_close_notify();
                                         }
                                     });
        });
    }

    ~test_ssl_server()
    {
        boost::system::error_code ignored_ec{};
        if (stream_)
        {
            stream_->lowest_layer().close(ignored_ec);
        }
        acceptor_.close(ignored_ec);
    }

public:
    std::uint16_t port() const
    {
        return acceptor_.local_endpoint().port();
    }

    // The server name (SNI) that the client sent in the handshake, or none
    std::optional<std::string> requested_server_name()
    {
        REQUIRE(stream_.has_value());
        const char* const name{SSL_get_servername(stream_->native_handle(), TLSEXT_NAMETYPE_host_name)};
        return name != nullptr ? std::optional<std::string>{name} : std::nullopt;
    }

private:
    void wait_for_close_notify()
    {
        stream_->async_read_some(boost::asio::buffer(read_buffer_),
                                 [this](const boost::system::error_code& ec, std::size_t) {
                                     if (!ec)
                                     {
                                         wait_for_close_notify();
                                         return;
                                     }

                                     // The client's close_notify ends the read, so answer it
                                     stream_->async_shutdown([](const boost::system::error_code&) {});
                                 });
    }

private:
    boost::asio::ssl::context ssl_context_;
    boost::asio::ip::tcp::acceptor acceptor_;
    boost::asio::ip::tcp::socket socket_;
    std::optional<boost::asio::ssl::stream<boost::asio::ip::tcp::socket>> stream_{};
    const bool answer_close_notify_;
    std::array<char, 256> read_buffer_{};
};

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

// Connects to a local server that presents the certificate, which the client trusts, and returns the error that the
// socket reports, or none once it is connected. Without a host it connects to the server's address.
std::error_code connect_to_trusted_server(const lux::test::net::test_certificate& certificate,
                                          const std::optional<std::string>& host)
{
    boost::asio::io_context io_context{};
    test_tcp_socket_handler handler{};
    const auto config = create_default_config();
    lux::time::timer_factory timer_factory{io_context.get_executor()};

    auto client_ssl_ctx = lux::test::net::create_ssl_client_context();
    client_ssl_ctx.set_verify_mode(boost::asio::ssl::verify_peer);
    client_ssl_ctx.add_certificate_authority(boost::asio::buffer(certificate.certificate_pem));

    test_ssl_server server{io_context, false, certificate};
    lux::net::ssl_tcp_socket client_socket{io_context.get_executor(), handler, config, timer_factory, client_ssl_ctx};

    const auto connect_error = host ? client_socket.connect(lux::net::base::hostname_endpoint{*host, server.port()})
                                    : client_socket.connect(
                                          lux::net::base::endpoint{lux::net::base::localhost, server.port()});
    REQUIRE_FALSE(connect_error);

    run_until(
        io_context,
        [&] { return handler.connected_calls > 0 || !handler.disconnected_calls.empty(); },
        std::chrono::seconds{5});
    REQUIRE(handler.connected_calls + handler.disconnected_calls.size() == 1);

    return handler.disconnected_calls.empty() ? std::error_code{} : handler.disconnected_calls.front();
}

// Connects to a local server by the host and returns the server name that the client sent in the handshake, or none
std::optional<std::string> server_name_sent_for(const std::string& host)
{
    boost::asio::io_context io_context{};
    test_tcp_socket_handler handler{};
    const auto config = create_default_config();
    lux::time::timer_factory timer_factory{io_context.get_executor()};
    auto client_ssl_ctx = lux::test::net::create_ssl_client_context();

    test_ssl_server server{io_context, false};
    lux::net::ssl_tcp_socket client_socket{io_context.get_executor(), handler, config, timer_factory, client_ssl_ctx};
    REQUIRE_FALSE(client_socket.connect(lux::net::base::hostname_endpoint{host, server.port()}));

    run_until(io_context, [&] { return handler.connected_calls > 0; }, std::chrono::seconds{5});
    REQUIRE(handler.connected_calls == 1);

    return server.requested_server_name();
}

bool is_certificate_verification_error(const std::error_code& ec)
{
    return ec.category() == boost::asio::error::get_ssl_category() &&
           ERR_GET_REASON(ec.value()) == SSL_R_CERTIFICATE_VERIFY_FAILED;
}

} // namespace

LUX_TEST_CASE("ssl_tcp_socket", "requires the server's certificate to be for the host", "[io][net][tcp][ssl]")
{
    using lux::test::net::create_test_certificate;

    SECTION("Certificate for the host is accepted")
    {
        CHECK_FALSE(connect_to_trusted_server(create_test_certificate("DNS:localhost"), "localhost"));
    }

    SECTION("Trusted certificate for another host is rejected")
    {
        const auto error = connect_to_trusted_server(create_test_certificate("DNS:other.example.com"), "localhost");
        CHECK(is_certificate_verification_error(error));
    }

    SECTION("Certificate that names the host only in its common name is rejected")
    {
        CHECK(is_certificate_verification_error(connect_to_trusted_server(create_test_certificate(), "localhost")));
    }

    SECTION("Host given as an IP address is checked against the addresses in the certificate")
    {
        CHECK_FALSE(connect_to_trusted_server(create_test_certificate("IP:127.0.0.1"), "127.0.0.1"));

        const auto error = connect_to_trusted_server(create_test_certificate("IP:127.0.0.2"), "127.0.0.1");
        CHECK(is_certificate_verification_error(error));
    }
}

LUX_TEST_CASE("ssl_tcp_socket", "accepts any trusted certificate when connecting to an endpoint", "[io][net][tcp][ssl]")
{
    SECTION("Endpoint has no host name to check the certificate against")
    {
        const auto certificate = lux::test::net::create_test_certificate("DNS:other.example.com");
        CHECK_FALSE(connect_to_trusted_server(certificate, std::nullopt));
    }
}

LUX_TEST_CASE("ssl_tcp_socket", "sends the server name only when the host is a name", "[io][net][tcp][ssl]")
{
    SECTION("Host name is sent")
    {
        CHECK(server_name_sent_for("localhost") == "localhost");
    }

    SECTION("IP address is not sent")
    {
        CHECK_FALSE(server_name_sent_for("127.0.0.1").has_value());
    }
}

LUX_TEST_CASE("ssl_tcp_socket", "reports disconnect only after SSL shutdown completes", "[io][net][tcp][ssl]")
{
    SECTION("Disconnect is reported when the peer answers close_notify, so connect from on_disconnected succeeds")
    {
        boost::asio::io_context io_context{};
        test_tcp_socket_handler handler{};
        const auto config = create_default_config();
        lux::time::timer_factory timer_factory{io_context.get_executor()};
        auto client_ssl_ctx = lux::test::net::create_ssl_client_context();

        test_ssl_server server{io_context, true};
        lux::net::ssl_tcp_socket client_socket{io_context.get_executor(),
                                               handler,
                                               config,
                                               timer_factory,
                                               client_ssl_ctx};
        const lux::net::base::endpoint endpoint{lux::net::base::localhost, server.port()};

        REQUIRE_FALSE(client_socket.connect(endpoint));
        run_until(io_context, [&] { return client_socket.is_connected(); }, std::chrono::seconds{2});
        REQUIRE(client_socket.is_connected());

        std::optional<std::error_code> connect_result{};
        handler.on_disconnected_callback = [&](const std::error_code&, bool) {
            connect_result = client_socket.connect(endpoint);
        };

        REQUIRE_FALSE(client_socket.disconnect(false));
        CHECK_FALSE(client_socket.is_connected());
        CHECK(handler.disconnected_calls.empty()); // The close_notify exchange is still in progress

        run_until(io_context, [&] { return !handler.disconnected_calls.empty(); }, std::chrono::seconds{2});

        REQUIRE(handler.disconnected_calls.size() == 1);
        CHECK_FALSE(handler.disconnected_calls.front());
        REQUIRE(connect_result.has_value());
        CHECK_FALSE(*connect_result);
    }
}

LUX_TEST_CASE("ssl_tcp_socket", "reports disconnect when peer never answers close_notify", "[io][net][tcp][ssl]")
{
    SECTION("Shutdown timeout closes the connection and reports the disconnect")
    {
        boost::asio::io_context io_context{};
        test_tcp_socket_handler handler{};
        auto config = create_default_config();
        config.ssl_shutdown_timeout = std::chrono::milliseconds{200};
        lux::time::timer_factory timer_factory{io_context.get_executor()};
        auto client_ssl_ctx = lux::test::net::create_ssl_client_context();

        test_ssl_server server{io_context, false};
        lux::net::ssl_tcp_socket client_socket{io_context.get_executor(),
                                               handler,
                                               config,
                                               timer_factory,
                                               client_ssl_ctx};
        const lux::net::base::endpoint endpoint{lux::net::base::localhost, server.port()};

        REQUIRE_FALSE(client_socket.connect(endpoint));
        run_until(io_context, [&] { return client_socket.is_connected(); }, std::chrono::seconds{2});
        REQUIRE(client_socket.is_connected());

        REQUIRE_FALSE(client_socket.disconnect(false));
        CHECK(handler.disconnected_calls.empty());

        const auto start = std::chrono::steady_clock::now();
        run_until(io_context, [&] { return !handler.disconnected_calls.empty(); }, std::chrono::seconds{3});
        const auto elapsed = std::chrono::steady_clock::now() - start;

        REQUIRE(handler.disconnected_calls.size() == 1);
        CHECK(elapsed >= std::chrono::milliseconds{150});
        CHECK(elapsed < std::chrono::seconds{2});
        CHECK_FALSE(client_socket.connect(endpoint)); // Disconnected, so it can connect again
    }
}

namespace {

// Accepts TCP connections without TLS and closes each one at once, so every TLS handshake fails
class closing_tcp_server
{
public:
    explicit closing_tcp_server(boost::asio::io_context& io_context)
        : acceptor_{io_context, boost::asio::ip::tcp::endpoint{boost::asio::ip::make_address("127.0.0.1"), 0}}
    {
        accept();
    }

public:
    std::uint16_t port() const
    {
        return acceptor_.local_endpoint().port();
    }

    std::size_t accepted_count() const
    {
        return accepted_count_;
    }

private:
    void accept()
    {
        acceptor_.async_accept([this](const boost::system::error_code& ec, boost::asio::ip::tcp::socket socket) {
            if (ec)
            {
                return;
            }

            ++accepted_count_;
            boost::system::error_code ignored_ec{};
            socket.close(ignored_ec);
            accept();
        });
    }

private:
    boost::asio::ip::tcp::acceptor acceptor_;
    std::size_t accepted_count_{0};
};

} // namespace

LUX_TEST_CASE("ssl_tcp_socket",
              "stops reconnecting after max_attempts when the TLS handshake fails",
              "[io][net][tcp][ssl]")
{
    SECTION("Each attempt connects over TCP but fails the handshake, so only max_attempts reconnects follow")
    {
        boost::asio::io_context io_context{};
        test_tcp_socket_handler handler{};
        auto config = create_default_config();
        config.reconnect.enabled = true;
        config.reconnect.reconnect_policy.strategy =
            lux::time::base::retry_policy::backoff_strategy::exponential_backoff;
        config.reconnect.reconnect_policy.max_attempts = 2;
        config.reconnect.reconnect_policy.base_delay = std::chrono::milliseconds{10};
        config.reconnect.reconnect_policy.max_delay = std::chrono::milliseconds{50};
        lux::time::timer_factory timer_factory{io_context.get_executor()};
        auto client_ssl_ctx = lux::test::net::create_ssl_client_context();

        closing_tcp_server server{io_context};
        lux::net::ssl_tcp_socket client_socket{io_context.get_executor(),
                                               handler,
                                               config,
                                               timer_factory,
                                               client_ssl_ctx};

        REQUIRE_FALSE(client_socket.connect(lux::net::base::endpoint{lux::net::base::localhost, server.port()}));

        // Bounded by the accept count, so a socket that never stops reconnecting doesn't hang the test
        run_until(
            io_context,
            [&] {
                const bool gave_up{!handler.will_reconnect_flags.empty() && !handler.will_reconnect_flags.back()};
                return gave_up || server.accepted_count() >= 6;
            },
            std::chrono::seconds{5});

        CHECK(server.accepted_count() == 3); // The first connect and 2 reconnects
        CHECK(handler.connected_calls == 0);
        CHECK(handler.will_reconnect_flags == std::vector<bool>{true, true, false});
    }
}

namespace {

// Accepts TCP connections and keeps them open without ever answering, so every TLS handshake stays in progress
class silent_tcp_server
{
public:
    explicit silent_tcp_server(boost::asio::io_context& io_context)
        : acceptor_{io_context, boost::asio::ip::tcp::endpoint{boost::asio::ip::make_address("127.0.0.1"), 0}}
    {
        accept();
    }

    ~silent_tcp_server()
    {
        boost::system::error_code ignored_ec{};
        for (auto& socket : sockets_)
        {
            socket.close(ignored_ec);
        }
        acceptor_.close(ignored_ec);
    }

public:
    std::uint16_t port() const
    {
        return acceptor_.local_endpoint().port();
    }

    std::size_t accepted_count() const
    {
        return sockets_.size();
    }

private:
    void accept()
    {
        acceptor_.async_accept([this](const boost::system::error_code& ec, boost::asio::ip::tcp::socket socket) {
            if (ec)
            {
                return;
            }

            sockets_.emplace_back(lux::move(socket));
            accept();
        });
    }

private:
    boost::asio::ip::tcp::acceptor acceptor_;
    std::vector<boost::asio::ip::tcp::socket> sockets_{};
};

} // namespace

LUX_TEST_CASE("ssl_tcp_socket",
              "connects again from on_disconnected after a disconnect during handshake",
              "[io][net][tcp][ssl]")
{
    SECTION("The aborted handshake neither touches the new stream nor ends the new connection attempt")
    {
        boost::asio::io_context io_context{};
        test_tcp_socket_handler handler{};
        const auto config = create_default_config();
        lux::time::timer_factory timer_factory{io_context.get_executor()};
        auto client_ssl_ctx = lux::test::net::create_ssl_client_context();

        silent_tcp_server server{io_context};
        lux::net::ssl_tcp_socket client_socket{io_context.get_executor(),
                                               handler,
                                               config,
                                               timer_factory,
                                               client_ssl_ctx};
        const lux::net::base::endpoint endpoint{lux::net::base::localhost, server.port()};

        REQUIRE_FALSE(client_socket.connect(endpoint));
        run_until(io_context, [&] { return server.accepted_count() == 1; }, std::chrono::seconds{2});
        REQUIRE(server.accepted_count() == 1);
        io_context.run_for(std::chrono::milliseconds{50}); // Lets the TCP connect complete and the handshake start

        std::optional<std::error_code> reconnect_result{};
        handler.on_disconnected_callback = [&](const std::error_code&, bool) {
            if (!reconnect_result)
            {
                reconnect_result = client_socket.connect(endpoint);
            }
        };

        REQUIRE_FALSE(client_socket.disconnect(false));
        REQUIRE(reconnect_result.has_value());
        CHECK_FALSE(*reconnect_result);

        run_until(io_context, [&] { return server.accepted_count() == 2; }, std::chrono::seconds{2});
        io_context.run_for(std::chrono::milliseconds{100});

        CHECK(server.accepted_count() == 2);
        CHECK(handler.disconnected_calls.size() == 1);
        CHECK(handler.connected_calls == 0);

        client_socket.disconnect(false);
    }
}
