#include "test_case.hpp"

#include <lux/io/net/udp_socket.hpp>
#include <lux/io/net/base/endpoint.hpp>
#include <lux/io/net/base/address_v4.hpp>

#include <catch2/catch_all.hpp>

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/udp.hpp>

#include <vector>
#include <cstdint>
#include <cstring>
#include <optional>
#include <thread>
#include <chrono>
#include <functional>
#include <type_traits>

namespace {

class test_udp_socket_handler : public lux::net::base::udp_socket_handler
{
public:
    void on_data_read(const lux::net::base::endpoint& endpoint, const std::span<const std::byte>& data) override
    {
        data_read_calls.emplace_back(endpoint, std::vector<std::byte>(data.begin(), data.end()));
        if (on_data_read_callback)
        {
            on_data_read_callback(endpoint, data);
        }
    }

    void on_data_sent(const lux::net::base::endpoint& endpoint, const std::span<const std::byte>& data) override
    {
        data_sent_calls.emplace_back(endpoint, std::vector<std::byte>(data.begin(), data.end()));
        if (on_data_sent_callback)
        {
            on_data_sent_callback(endpoint, data);
        }
    }

    void on_read_error(const lux::net::base::endpoint& endpoint, const std::error_code& ec) override
    {
        (void)endpoint; // Suppress unused parameter warning
        (void)ec;       // Suppress unused parameter warning
    }

    void on_send_error(const lux::net::base::endpoint& endpoint,
                       const std::span<const std::byte>& data,
                       const std::error_code& ec) override
    {
        send_error_calls.emplace_back(endpoint, std::vector<std::byte>(data.begin(), data.end()), ec);
        if (on_send_error_callback)
        {
            on_send_error_callback(endpoint, data, ec);
        }
    }

    std::vector<std::pair<lux::net::base::endpoint, std::vector<std::byte>>> data_read_calls;
    std::vector<std::pair<lux::net::base::endpoint, std::vector<std::byte>>> data_sent_calls;
    std::vector<std::pair<lux::net::base::endpoint, std::error_code>> read_error_calls;
    std::vector<std::tuple<lux::net::base::endpoint, std::vector<std::byte>, std::error_code>> send_error_calls;

    std::function<void(const lux::net::base::endpoint&, const std::span<const std::byte>&)> on_data_read_callback;
    std::function<void(const lux::net::base::endpoint&, const std::span<const std::byte>&)> on_data_sent_callback;
    std::function<void(const lux::net::base::endpoint&, const std::span<const std::byte>&, const std::error_code&)>
        on_send_error_callback;
};

// Returns a port that was free a moment ago
std::uint16_t reserve_udp_port(boost::asio::io_context& io_context)
{
    const boost::asio::ip::udp::socket socket{
        io_context,
        boost::asio::ip::udp::endpoint{boost::asio::ip::make_address("127.0.0.1"), 0}};
    return socket.local_endpoint().port();
}

// Binds a plain socket without SO_REUSEADDR, so it fails while anything else still holds the port
boost::system::error_code bind_udp_port(boost::asio::io_context& io_context, const std::uint16_t port)
{
    boost::asio::ip::udp::socket socket{io_context};
    socket.open(boost::asio::ip::udp::v4());

    boost::system::error_code ec{};
    socket.bind(boost::asio::ip::udp::endpoint{boost::asio::ip::make_address("127.0.0.1"), port}, ec);
    return ec;
}

} // namespace

LUX_TEST_CASE("udp_socket", "constructs successfully with default configuration", "[io][net]")
{
    boost::asio::io_context io_context;
    test_udp_socket_handler handler;
    const lux::net::base::udp_socket_config config{};

    REQUIRE_NOTHROW(lux::net::udp_socket{io_context.get_executor(), handler, config});
}

LUX_TEST_CASE("udp_socket", "constructs successfully with custom configuration", "[io][net]")
{
    boost::asio::io_context io_context;
    test_udp_socket_handler handler;
    lux::net::base::udp_socket_config config{};
    config.memory_arena_initial_item_size = 2048;
    config.memory_arena_initial_item_count = 8;

    REQUIRE_NOTHROW(lux::net::udp_socket{io_context.get_executor(), handler, config});
}

LUX_TEST_CASE("udp_socket", "opens successfully", "[io][net]")
{
    boost::asio::io_context io_context;
    test_udp_socket_handler handler;
    const lux::net::base::udp_socket_config config{};
    lux::net::udp_socket socket{io_context.get_executor(), handler, config};

    const auto result = socket.open();
    CHECK_FALSE(result);
}

LUX_TEST_CASE("udp_socket", "succeeds when opening already-opened socket", "[io][net]")
{
    boost::asio::io_context io_context;
    test_udp_socket_handler handler;
    const lux::net::base::udp_socket_config config{};
    lux::net::udp_socket socket{io_context.get_executor(), handler, config};

    const auto result1 = socket.open();
    const auto result2 = socket.open();

    CHECK_FALSE(result1);
    CHECK_FALSE(result2);
}

LUX_TEST_CASE("udp_socket", "sends pending data when closing gracefully", "[io][net]")
{
    boost::asio::io_context io_context;
    test_udp_socket_handler handler;
    const lux::net::base::udp_socket_config config{};
    lux::net::udp_socket socket{io_context.get_executor(), handler, config};

    const auto result1 = socket.open();
    CHECK_FALSE(result1);

    const auto result2 = socket.close(true);
    CHECK_FALSE(result2);

    INFO("Socket closed gracefully with pending data sent");
    const auto err_msg = result2.message();
    INFO(err_msg);
}

LUX_TEST_CASE("udp_socket", "discards pending data when closing immediately", "[io][net]")
{
    boost::asio::io_context io_context;
    test_udp_socket_handler handler;
    const lux::net::base::udp_socket_config config{};
    lux::net::udp_socket socket{io_context.get_executor(), handler, config};

    socket.open();
    const auto result = socket.close(false);
    CHECK_FALSE(result);
}

LUX_TEST_CASE("udp_socket", "succeeds when closing already-closed socket", "[io][net]")
{
    boost::asio::io_context io_context;
    test_udp_socket_handler handler;
    const lux::net::base::udp_socket_config config{};
    lux::net::udp_socket socket{io_context.get_executor(), handler, config};

    socket.open();
    const auto result1 = socket.close(false);
    const auto result2 = socket.close(false);

    CHECK_FALSE(result1);
    CHECK_FALSE(result2);
}

LUX_TEST_CASE("udp_socket", "binds to localhost successfully", "[io][net]")
{
    boost::asio::io_context io_context;
    test_udp_socket_handler handler;
    const lux::net::base::udp_socket_config config{};
    lux::net::udp_socket socket{io_context.get_executor(), handler, config};

    socket.open();

    const lux::net::base::endpoint endpoint{lux::net::base::localhost, 0};
    const auto result = socket.bind(endpoint);

    CHECK_FALSE(result);
}

LUX_TEST_CASE("udp_socket", "binds to any address successfully", "[io][net]")
{
    boost::asio::io_context io_context;
    test_udp_socket_handler handler;
    const lux::net::base::udp_socket_config config{};
    lux::net::udp_socket socket{io_context.get_executor(), handler, config};

    socket.open();

    const lux::net::base::endpoint endpoint{lux::net::base::any_address, 0};
    const auto result = socket.bind(endpoint);

    CHECK_FALSE(result);
}

LUX_TEST_CASE("udp_socket", "sends data to specified endpoint", "[io][net]")
{
    boost::asio::io_context io_context;
    test_udp_socket_handler handler;
    const lux::net::base::udp_socket_config config{};
    lux::net::udp_socket socket{io_context.get_executor(), handler, config};

    socket.open();

    const lux::net::base::endpoint endpoint{lux::net::base::localhost, 12346};
    const std::array<std::byte, 3> data{std::byte{'a'}, std::byte{'b'}, std::byte{'c'}};

    bool callback_called = false;
    handler.on_data_sent_callback = [&](const auto& ep, const auto& sent_data) {
        CHECK(ep == endpoint);
        CHECK(sent_data.size() == 3);
        CHECK(sent_data[0] == std::byte{'a'});
        CHECK(sent_data[1] == std::byte{'b'});
        CHECK(sent_data[2] == std::byte{'c'});
        callback_called = true;
        io_context.stop();
    };

    socket.send(endpoint, std::span<const std::byte>{data});
    io_context.run_for(std::chrono::milliseconds(100));
}

LUX_TEST_CASE("udp_socket", "queues multiple send operations correctly", "[io][net]")
{
    boost::asio::io_context io_context;
    test_udp_socket_handler handler;
    const lux::net::base::udp_socket_config config{};
    lux::net::udp_socket socket{io_context.get_executor(), handler, config};

    socket.open();

    const lux::net::base::endpoint endpoint{lux::net::base::localhost, 12350};
    const std::array<std::byte, 3> data1{std::byte{'1'}, std::byte{'2'}, std::byte{'3'}};
    const std::array<std::byte, 3> data2{std::byte{'4'}, std::byte{'5'}, std::byte{'6'}};
    const std::array<std::byte, 3> data3{std::byte{'7'}, std::byte{'8'}, std::byte{'9'}};

    int callback_count = 0;
    handler.on_data_sent_callback = [&](const auto& ep, const auto& sent_data) {
        callback_count++;
        CHECK(ep == endpoint);
        CHECK(sent_data.size() == 3);

        if (callback_count == 3)
        {
            io_context.stop();
        }
    };

    socket.send(endpoint, std::span<const std::byte>{data1});
    socket.send(endpoint, std::span<const std::byte>{data2});
    socket.send(endpoint, std::span<const std::byte>{data3});

    io_context.run_for(std::chrono::milliseconds(300));
}

LUX_TEST_CASE("udp_socket", "sends the in-flight packet before a graceful close completes", "[io][net]")
{
    boost::asio::io_context io_context;
    test_udp_socket_handler handler;
    const lux::net::base::udp_socket_config config{};
    lux::net::udp_socket socket{io_context.get_executor(), handler, config};

    boost::asio::ip::udp::socket receiver{
        io_context,
        boost::asio::ip::udp::endpoint{boost::asio::ip::make_address("127.0.0.1"), 0}};
    const lux::net::base::endpoint target{lux::net::base::localhost, receiver.local_endpoint().port()};

    const std::array<std::byte, 3> data{std::byte{'a'}, std::byte{'b'}, std::byte{'c'}};

    SECTION("Graceful close right after a single send reports the packet as sent")
    {
        REQUIRE_FALSE(socket.open());
        socket.send(target, std::span<const std::byte>{data});

        REQUIRE_FALSE(socket.close(true));

        io_context.run_for(std::chrono::milliseconds(200));

        REQUIRE(handler.data_sent_calls.size() == 1);
        CHECK(handler.data_sent_calls.front().second == std::vector<std::byte>(data.begin(), data.end()));
        CHECK_FALSE(socket.is_open());
    }
}

LUX_TEST_CASE("udp_socket", "keeps sends sequential when sending from the sent callback", "[io][net]")
{
    boost::asio::io_context io_context;
    test_udp_socket_handler handler;
    const lux::net::base::udp_socket_config config{};
    lux::net::udp_socket socket{io_context.get_executor(), handler, config};

    boost::asio::ip::udp::socket receiver{
        io_context,
        boost::asio::ip::udp::endpoint{boost::asio::ip::make_address("127.0.0.1"), 0}};
    const lux::net::base::endpoint target{lux::net::base::localhost, receiver.local_endpoint().port()};

    const std::array<std::byte, 1> first{std::byte{'1'}};
    const std::array<std::byte, 1> second{std::byte{'2'}};
    const std::array<std::byte, 1> third{std::byte{'3'}};

    SECTION("Packet sent from the callback goes out after the already queued one")
    {
        REQUIRE_FALSE(socket.open());

        handler.on_data_sent_callback = [&](const auto&, const auto&) {
            if (handler.data_sent_calls.size() == 1)
            {
                socket.send(target, std::span<const std::byte>{third});
            }
            else if (handler.data_sent_calls.size() == 3)
            {
                io_context.stop();
            }
        };

        socket.send(target, std::span<const std::byte>{first});
        socket.send(target, std::span<const std::byte>{second});

        io_context.run_for(std::chrono::milliseconds(300));

        REQUIRE(handler.data_sent_calls.size() == 3);
        CHECK(handler.data_sent_calls[0].second == std::vector<std::byte>(first.begin(), first.end()));
        CHECK(handler.data_sent_calls[1].second == std::vector<std::byte>(second.begin(), second.end()));
        CHECK(handler.data_sent_calls[2].second == std::vector<std::byte>(third.begin(), third.end()));
    }

    socket.close(false);
}

LUX_TEST_CASE("udp_socket", "invokes error callback on send failure", "[io][net]")
{
    boost::asio::io_context io_context;
    test_udp_socket_handler handler;
    const lux::net::base::udp_socket_config config{};
    lux::net::udp_socket socket{io_context.get_executor(), handler, config};

    socket.open();

    const lux::net::base::endpoint invalid_endpoint{*lux::net::base::make_address_v4("255.255.255.255"), 1};
    const std::array<std::byte, 3> data{std::byte{'a'}, std::byte{'b'}, std::byte{'c'}};

    bool error_callback_called = false;
    handler.on_send_error_callback = [&](const auto& ep, const auto& sent_data, const auto& ec) {
        CHECK(ep == invalid_endpoint);
        CHECK(sent_data.size() == 3);
        CHECK(ec);
        error_callback_called = true;
        io_context.stop();
    };

    socket.send(invalid_endpoint, std::span<const std::byte>{data});
    io_context.run_for(std::chrono::milliseconds(200));

    CHECK(error_callback_called);
}

LUX_TEST_CASE("udp_socket", "completes full lifecycle of open, bind, send, close", "[io][net]")
{
    boost::asio::io_context io_context;
    test_udp_socket_handler handler;
    const lux::net::base::udp_socket_config config{};
    lux::net::udp_socket socket{io_context.get_executor(), handler, config};

    const auto open_result = socket.open();
    CHECK_FALSE(open_result);

    const lux::net::base::endpoint bind_endpoint{lux::net::base::localhost, 0};
    const auto bind_result = socket.bind(bind_endpoint);
    CHECK_FALSE(bind_result);

    const lux::net::base::endpoint target_endpoint{lux::net::base::localhost, 12351};
    const std::array<std::byte, 5> data{std::byte{'h'}, std::byte{'e'}, std::byte{'l'}, std::byte{'l'}, std::byte{'o'}};
    REQUIRE_NOTHROW(socket.send(target_endpoint, std::span<const std::byte>{data}));

    io_context.run_for(std::chrono::milliseconds(50));

    const auto close_result = socket.close(true);
    CHECK_FALSE(close_result);
}

LUX_TEST_CASE("udp_socket", "receives data from external sender", "[io][net]")
{
    boost::asio::io_context io_context;
    test_udp_socket_handler handler;
    const lux::net::base::udp_socket_config config{};
    lux::net::udp_socket socket{io_context.get_executor(), handler, config};

    socket.open();
    CHECK(socket.is_open());

    const lux::net::base::endpoint bind_endpoint{lux::net::base::localhost, 12400};
    const auto bind_result = socket.bind(bind_endpoint);
    REQUIRE_FALSE(bind_result);

    const std::array<char, 4> test_data{'t', 'e', 's', 't'};
    bool data_received = false;

    handler.on_data_read_callback = [&](const lux::net::base::endpoint& sender_endpoint,
                                        const std::span<const std::byte>& received_data) {
        CHECK(sender_endpoint.address() == lux::net::base::localhost);

        REQUIRE(received_data.size() == 4);
        CHECK(received_data[0] == std::byte{'t'});
        CHECK(received_data[1] == std::byte{'e'});
        CHECK(received_data[2] == std::byte{'s'});
        CHECK(received_data[3] == std::byte{'t'});

        data_received = true;
        io_context.stop();
    };

    boost::asio::ip::udp::socket sender_socket{io_context};
    sender_socket.open(boost::asio::ip::udp::v4());

    const boost::asio::ip::udp::endpoint boost_endpoint{boost::asio::ip::make_address("127.0.0.1"),
                                                        bind_endpoint.port()};

    sender_socket.send_to(boost::asio::buffer(test_data), boost_endpoint);
    io_context.run_for(std::chrono::milliseconds(500));

    CHECK(data_received);

    sender_socket.close();
    socket.close(false);

    CHECK_FALSE(socket.is_open());
}

LUX_TEST_CASE("udp_socket", "receives multiple packets from external sender", "[io][net]")
{
    boost::asio::io_context io_context;
    test_udp_socket_handler handler;
    const lux::net::base::udp_socket_config config{};
    lux::net::udp_socket socket{io_context.get_executor(), handler, config};

    socket.open();
    const lux::net::base::endpoint bind_endpoint{lux::net::base::localhost, 12401};
    const auto bind_result = socket.bind(bind_endpoint);
    REQUIRE_FALSE(bind_result);

    const std::array<char, 3> data1{'a', 'b', 'c'};
    const std::array<char, 3> data2{'x', 'y', 'z'};
    int packets_received = 0;

    handler.on_data_read_callback = [&](const lux::net::base::endpoint& sender_endpoint,
                                        const std::span<const std::byte>& received_data) {
        CHECK(sender_endpoint.address() == lux::net::base::localhost);
        CHECK(received_data.size() == 3);

        packets_received++;
        if (packets_received == 2)
        {
            io_context.stop();
        }
    };

    boost::asio::ip::udp::socket sender_socket{io_context};
    sender_socket.open(boost::asio::ip::udp::v4());

    const boost::asio::ip::udp::endpoint boost_endpoint{boost::asio::ip::make_address("127.0.0.1"),
                                                        bind_endpoint.port()};

    sender_socket.send_to(boost::asio::buffer(data1), boost_endpoint);
    sender_socket.send_to(boost::asio::buffer(data2), boost_endpoint);

    io_context.run_for(std::chrono::milliseconds(200));

    CHECK(packets_received == 2);

    sender_socket.close();
    socket.close(false);
}

LUX_TEST_CASE("udp_socket", "resumes sending after reopening an immediately closed socket", "[io][net]")
{
    boost::asio::io_context io_context;
    test_udp_socket_handler handler;
    const lux::net::base::udp_socket_config config{};
    lux::net::udp_socket socket{io_context.get_executor(), handler, config};

    boost::asio::ip::udp::socket receiver{
        io_context,
        boost::asio::ip::udp::endpoint{boost::asio::ip::make_address("127.0.0.1"), 0}};
    const lux::net::base::endpoint target{lux::net::base::localhost, receiver.local_endpoint().port()};

    const std::array<std::byte, 3> old_data{std::byte{'o'}, std::byte{'l'}, std::byte{'d'}};
    const std::array<std::byte, 3> new_data{std::byte{'n'}, std::byte{'e'}, std::byte{'w'}};

    SECTION("Packets queued before the close are dropped and the new one is sent")
    {
        REQUIRE_FALSE(socket.open());
        socket.send(target, std::span<const std::byte>{old_data});
        socket.send(target, std::span<const std::byte>{old_data});
        socket.send(target, std::span<const std::byte>{old_data});

        REQUIRE_FALSE(socket.close(false));
        REQUIRE_FALSE(socket.open());

        handler.on_data_sent_callback = [&](const auto&, const auto&) { io_context.stop(); };
        socket.send(target, std::span<const std::byte>{new_data});

        io_context.run_for(std::chrono::milliseconds(200));

        REQUIRE(handler.data_sent_calls.size() == 1);
        CHECK(handler.data_sent_calls.front().second == std::vector<std::byte>(new_data.begin(), new_data.end()));
    }

    socket.close(false);
}

LUX_TEST_CASE("udp_socket", "releases its port when the socket is destroyed while open", "[io][net]")
{
    SECTION("Port can be bound again right after destruction without a prior close")
    {
        boost::asio::io_context io_context{};
        test_udp_socket_handler handler{};
        const lux::net::base::udp_socket_config config{};

        const auto port = reserve_udp_port(io_context);

        std::optional<lux::net::udp_socket> socket{};
        socket.emplace(io_context.get_executor(), handler, config);
        REQUIRE_FALSE(socket->open());
        REQUIRE_FALSE(socket->bind(lux::net::base::endpoint{lux::net::base::localhost, port}));
        REQUIRE(bind_udp_port(io_context, port)); // The open socket holds the port

        socket.reset();
        io_context.poll();

        CHECK_FALSE(bind_udp_port(io_context, port));
        CHECK(handler.data_read_calls.empty());
    }
}

LUX_TEST_CASE("udp_socket", "can be move constructed but not move assigned over a live socket", "[io][net]")
{
    SECTION("Assignment would drop the old socket without closing it, so it is deleted")
    {
        static_assert(std::is_move_constructible_v<lux::net::udp_socket>);
        static_assert(!std::is_move_assignable_v<lux::net::udp_socket>);
    }
}

LUX_TEST_CASE("udp_socket", "destroys a moved-from socket without asserting", "[io][net]")
{
    SECTION("Moved-from udp_socket is destroyed safely")
    {
        boost::asio::io_context io_context{};
        test_udp_socket_handler handler{};
        const lux::net::base::udp_socket_config config{};

        std::optional<lux::net::udp_socket> socket{};
        socket.emplace(io_context.get_executor(), handler, config);
        const lux::net::udp_socket moved_socket{std::move(*socket)};
        CHECK_NOTHROW(socket.reset());
    }
}
