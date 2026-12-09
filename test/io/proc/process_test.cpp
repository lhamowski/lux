#include "test_case.hpp"

#include <lux/io/proc/process.hpp>

#include <boost/asio/io_context.hpp>

#include <catch2/catch_all.hpp>

#include <chrono>
#include <string>
#include <vector>
#include <filesystem>
#include <thread>
#include <type_traits>

namespace {

// Path to the test helper executable (built alongside tests)
#ifdef _WIN32
constexpr const char* test_helper_path = "process-test-helper.exe";
#else
constexpr const char* test_helper_path = "process-test-helper";
#endif

class test_process_handler : public lux::proc::base::process_handler
{
public:
    void on_process_error(const std::string& error_message) override
    {
        errors.emplace_back(error_message);
    }

    void on_process_exit(int code) override
    {
        this->exit_code = code;
        exit_called = true;
        stdout_size_at_exit = stdout_data.size();
    }

    void on_process_stdout(std::string_view out) override
    {
        if (exit_called)
        {
            ++stdout_calls_after_exit;
        }

        stdout_data += out;
    }

    void on_process_stderr(std::string_view err) override
    {
        stderr_data += err;
    }

    bool exit_called{false};
    int exit_code{-1};
    std::size_t stdout_size_at_exit{0};
    std::size_t stdout_calls_after_exit{0};
    std::string stdout_data;
    std::string stderr_data;
    std::vector<std::string> errors;
};

void run_io_context_until(boost::asio::io_context& io_ctx, auto predicate, std::chrono::milliseconds timeout)
{
    const auto start = std::chrono::steady_clock::now();
    while (!predicate())
    {
        io_ctx.poll_one();
        if (std::chrono::steady_clock::now() - start > timeout)
        {
            break;
        }
    }
}

} // namespace

LUX_TEST_CASE("process", "can be move constructed but not move assigned over a live process", "[io][proc]")
{
    SECTION("Assignment would drop the old process without terminating it, so it is deleted")
    {
        static_assert(std::is_move_constructible_v<lux::proc::process>);
        static_assert(!std::is_move_assignable_v<lux::proc::process>);
    }
}

LUX_TEST_CASE("process", "captures stdout from child process", "[io][proc]")
{
    boost::asio::io_context io_ctx;
    test_process_handler handler;

    lux::proc::process proc{io_ctx.get_executor(), handler, test_helper_path};
    CHECK(proc.start({"stdout"}));

    run_io_context_until(io_ctx, [&] { return handler.exit_called; }, std::chrono::seconds{5});

    REQUIRE(handler.exit_called);
    CHECK(handler.exit_code == 0);
    CHECK(handler.stdout_data == "test stdout message");
    CHECK(handler.stderr_data.empty());
}

LUX_TEST_CASE("process", "delivers all stdout written right before the child exits", "[io][proc]")
{
    SECTION("Output still in the pipe when the child exits arrives in full")
    {
        // More than one 8 KB read, and small enough for the child to exit without waiting for us
        constexpr std::size_t output_size{12 * 1024};

        boost::asio::io_context io_ctx{};
        test_process_handler handler{};

        lux::proc::process proc{io_ctx.get_executor(), handler, test_helper_path};
        REQUIRE(proc.start({"flood", std::to_string(output_size)}));
        std::this_thread::sleep_for(std::chrono::milliseconds{500}); // The child exits with output still in the pipe

        run_io_context_until(io_ctx, [&] { return handler.exit_called; }, std::chrono::seconds{10});

        REQUIRE(handler.exit_called);
        CHECK(handler.exit_code == 0);
        CHECK(handler.stdout_data.size() == output_size);
        CHECK(handler.errors.empty());
    }
}

LUX_TEST_CASE("process", "reports exit only after all output has been delivered", "[io][proc]")
{
    SECTION("Exit callback sees the complete output and no output follows it")
    {
        // More than one 8 KB read, and small enough for the child to exit without waiting for us
        constexpr std::size_t output_size{12 * 1024};

        boost::asio::io_context io_ctx{};
        test_process_handler handler{};

        lux::proc::process proc{io_ctx.get_executor(), handler, test_helper_path};
        REQUIRE(proc.start({"flood", std::to_string(output_size)}));
        std::this_thread::sleep_for(std::chrono::milliseconds{500}); // The child exits with output still in the pipe

        run_io_context_until(io_ctx, [&] { return handler.exit_called; }, std::chrono::seconds{10});
        REQUIRE(handler.exit_called);

        io_ctx.restart();
        io_ctx.run_for(std::chrono::milliseconds{200});

        CHECK(handler.stdout_size_at_exit == output_size);
        CHECK(handler.stdout_calls_after_exit == 0);
    }
}

LUX_TEST_CASE("process", "captures stderr from child process", "[io][proc]")
{
    boost::asio::io_context io_ctx;
    test_process_handler handler;

    lux::proc::process proc{io_ctx.get_executor(), handler, test_helper_path};
    CHECK(proc.start({"stderr"}));

    run_io_context_until(io_ctx, [&] { return handler.exit_called; }, std::chrono::seconds{5});

    REQUIRE(handler.exit_called);
    CHECK(handler.exit_code == 0);
    CHECK(handler.stdout_data.empty());
    CHECK(handler.stderr_data == "test stderr message");
}

LUX_TEST_CASE("process", "captures both stdout and stderr from child process", "[io][proc]")
{
    boost::asio::io_context io_ctx;
    test_process_handler handler;

    lux::proc::process proc{io_ctx.get_executor(), handler, test_helper_path};
    CHECK(proc.start({"both"}));

    run_io_context_until(io_ctx, [&] { return handler.exit_called; }, std::chrono::seconds{5});

    REQUIRE(handler.exit_called);
    CHECK(handler.exit_code == 0);
    CHECK(handler.stdout_data == "stdout line");
    CHECK(handler.stderr_data == "stderr line");
}

LUX_TEST_CASE("process", "returns custom exit code from child process", "[io][proc]")
{
    boost::asio::io_context io_ctx;
    test_process_handler handler;

    lux::proc::process proc{io_ctx.get_executor(), handler, test_helper_path};
    CHECK(proc.start({"exit_code", "42"}));

    run_io_context_until(io_ctx, [&] { return handler.exit_called; }, std::chrono::seconds{5});

    REQUIRE(handler.exit_called);
    CHECK(handler.exit_code == 42);
}

LUX_TEST_CASE("process", "returns zero exit code for successful process", "[io][proc]")
{
    boost::asio::io_context io_ctx;
    test_process_handler handler;

    lux::proc::process proc{io_ctx.get_executor(), handler, test_helper_path};
    CHECK(proc.start({"exit_code", "0"}));

    run_io_context_until(io_ctx, [&] { return handler.exit_called; }, std::chrono::seconds{5});

    REQUIRE(handler.exit_called);
    CHECK(handler.exit_code == 0);
}

LUX_TEST_CASE("process", "reports running state correctly", "[io][proc]")
{
    boost::asio::io_context io_ctx;
    test_process_handler handler;

    lux::proc::process proc{io_ctx.get_executor(), handler, test_helper_path};

    CHECK_FALSE(proc.is_running());

    CHECK(proc.start({"sleep", "1"}));

    // Process should be running initially
    io_ctx.poll();
    CHECK(proc.is_running());

    // Terminate and wait for exit
    proc.terminate();
    run_io_context_until(io_ctx, [&] { return handler.exit_called; }, std::chrono::seconds{5});

    CHECK_FALSE(proc.is_running());
}

LUX_TEST_CASE("process", "terminates running child process", "[io][proc]")
{
    boost::asio::io_context io_ctx;
    test_process_handler handler;

    lux::proc::process proc{io_ctx.get_executor(), handler, test_helper_path};
    CHECK(proc.start({"sleep", "10"}));

    io_ctx.poll();
    REQUIRE(proc.is_running());

    proc.terminate();
    run_io_context_until(io_ctx, [&] { return handler.exit_called; }, std::chrono::seconds{5});

    REQUIRE(handler.exit_called);
    CHECK(handler.exit_code != 0); // Terminated process should not have exit code 0
    CHECK_FALSE(proc.is_running());
}

LUX_TEST_CASE("process", "stops child and handler callbacks when process is destroyed", "[io][proc]")
{
    SECTION("Destroying a running process terminates the child and releases pending operations")
    {
        boost::asio::io_context io_ctx{};
        test_process_handler handler{};

        {
            lux::proc::process proc{io_ctx.get_executor(), handler, test_helper_path};
            REQUIRE(proc.start({"sleep", "10"}));

            io_ctx.poll();
            REQUIRE(proc.is_running());
        }

        // The child would sleep for 10 seconds, so running out of work sooner means it was terminated
        io_ctx.run_for(std::chrono::seconds{5});

        CHECK(io_ctx.stopped());
        CHECK_FALSE(handler.exit_called);
        CHECK(handler.errors.empty());
    }
}

LUX_TEST_CASE("process", "starts again on the same object after the previous run exits", "[io][proc]")
{
    boost::asio::io_context io_ctx{};
    test_process_handler handler{};

    lux::proc::process proc{io_ctx.get_executor(), handler, test_helper_path};

    SECTION("Second start after a normal exit captures the new output")
    {
        REQUIRE(proc.start({"stdout"}));
        run_io_context_until(io_ctx, [&] { return handler.exit_called; }, std::chrono::seconds{5});
        REQUIRE(handler.exit_called);
        REQUIRE(handler.stdout_data == "test stdout message");

        handler = test_process_handler{};

        const auto restarted = proc.start({"stdout"});
        REQUIRE(restarted);
        run_io_context_until(io_ctx, [&] { return handler.exit_called; }, std::chrono::seconds{5});

        REQUIRE(handler.exit_called);
        CHECK(handler.exit_code == 0);
        CHECK(handler.stdout_data == "test stdout message");
        CHECK(handler.errors.empty());
    }
}
