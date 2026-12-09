#include <lux/io/proc/process.hpp>

#include <lux/support/assert.hpp>

#include <boost/asio/buffer.hpp>
#include <boost/asio/readable_pipe.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/process/v2/process.hpp>
#include <boost/process/v2/stdio.hpp>
#include <boost/system/error_code.hpp>

#if defined(BOOST_PROCESS_V2_WINDOWS)
#include <boost/process/v2/windows/creation_flags.hpp>
#else
#include <boost/process.hpp>
#endif

#include <chrono>
#include <cstddef>
#include <format>
#include <optional>

namespace {

constexpr std::size_t stdout_buffer_size = 8 * 1024; // 8 KB standard output read buffer size
constexpr std::size_t stderr_buffer_size = 1024;     // 1 KB standard error read buffer size

// How long to wait for the pipes to reach EOF after the child exits before reporting the exit anyway
constexpr std::chrono::seconds pipe_drain_timeout{1};
} // namespace

namespace lux::proc {

class process::impl : public std::enable_shared_from_this<impl>
{
public:
    impl(boost::asio::any_io_executor executor, lux::proc::base::process_handler& handler, const std::string& exe_path)
        : executor_{executor},
          handler_{&handler},
          exe_path_{exe_path},
          stdout_pipe_{executor},
          stderr_pipe_{executor},
          drain_timer_{executor}
    {
        stdout_read_buffer_.resize(stdout_buffer_size);
        stderr_read_buffer_.resize(stderr_buffer_size);
    }

    ~impl()
    {
        if (process_.has_value())
        {
            boost::system::error_code ignored_ec;
            process_->terminate(ignored_ec);
        }
    }

public:
    lux::status start(const std::vector<std::string>& args)
    {
        namespace bp = boost::process::v2;

        try
        {
            process_.emplace(executor_,
                             exe_path_,
                             args,
                             bp::process_stdio{.in = {}, .out = stdout_pipe_, .err = stderr_pipe_}
#if defined(BOOST_PROCESS_V2_WINDOWS)
                             ,
                             bp::windows::create_new_process_group
#endif
            );
        }
        catch (const std::exception& ex)
        {
            return lux::err("Failed to start process (exe={}, err={})", exe_path_, ex.what());
        }

        exit_code_.reset();
        stdout_drained_ = false;
        stderr_drained_ = false;
        exit_reported_ = false;

        read_stdout();
        read_stderr();

        process_->async_wait([self = this->shared_from_this()](const auto& ec, int exit_code) {
            self->on_process_exited(ec, exit_code);
        });

        return lux::ok();
    }

    void terminate()
    {
        namespace bp = boost::process::v2;

        if (!process_.has_value())
        {
            return;
        }

        boost::system::error_code ec;
        process_->terminate(ec);

        if (ec && handler_)
        {
            handler_->on_process_error(std::format("Error terminating process (err={})", ec.message()));
        }
    }

    // Terminates the child and closes the pipes without reporting errors, so pending operations
    // complete and release this object
    void shutdown()
    {
        boost::system::error_code ignored_ec{};
        if (process_.has_value())
        {
            process_->terminate(ignored_ec);
        }

        drain_timer_.cancel();
        close_pipes();
    }

    void detach_external_references()
    {
        handler_ = nullptr;
    }

    bool is_running() const
    {
        if (!process_.has_value())
        {
            return false;
        }

        boost::system::error_code ec;
        return process_->running(ec);
    }

private:
    void read_stdout()
    {
        stdout_pipe_.async_read_some(
            boost::asio::buffer(stdout_read_buffer_),
            [self = this->shared_from_this()](const auto& ec, auto size) { self->on_stdout_read(ec, size); });
    }

    void read_stderr()
    {
        stderr_pipe_.async_read_some(
            boost::asio::buffer(stderr_read_buffer_),
            [self = this->shared_from_this()](const auto& ec, auto size) { self->on_stderr_read(ec, size); });
    }

private:
    void on_stdout_read(const boost::system::error_code& ec, std::size_t bytes_transferred)
    {
        if (ec == boost::asio::error::operation_aborted)
        {
            return;
        }

        if (ec)
        {
            // The child closes its end of the pipe when it exits, so EOF means all its output has been read
            if (ec != boost::asio::error::broken_pipe && ec != boost::asio::error::eof && handler_)
            {
                handler_->on_process_error(std::format("Error reading from stdout (err={})", ec.message()));
            }

            stdout_drained_ = true;
            report_exit_when_drained();
            return;
        }

        if (bytes_transferred > 0 && handler_)
        {
            handler_->on_process_stdout(std::string_view{stdout_read_buffer_.data(), bytes_transferred});
        }

        read_stdout();
    }

    void on_stderr_read(const boost::system::error_code& ec, std::size_t bytes_transferred)
    {
        if (ec == boost::asio::error::operation_aborted)
        {
            return;
        }

        if (ec)
        {
            // The child closes its end of the pipe when it exits, so EOF means all its output has been read
            if (ec != boost::asio::error::broken_pipe && ec != boost::asio::error::eof && handler_)
            {
                handler_->on_process_error(std::format("Error reading from stderr (err={})", ec.message()));
            }

            stderr_drained_ = true;
            report_exit_when_drained();
            return;
        }

        if (bytes_transferred > 0 && handler_)
        {
            handler_->on_process_stderr(std::string_view{stderr_read_buffer_.data(), bytes_transferred});
        }

        read_stderr();
    }

private:
    void on_process_exited(const boost::system::error_code& ec, const int exit_code)
    {
        if (ec == boost::asio::error::operation_aborted)
        {
            return;
        }

        if (ec)
        {
            close_pipes();
            if (handler_)
            {
                handler_->on_process_error(std::format("Error waiting for process exit (err={})", ec.message()));
            }
            return;
        }

        process_.reset();
        exit_code_ = exit_code;

        // Output written right before the exit may still be in the pipes, so the exit is reported once both are
        // read to the end. A grandchild that inherited the pipes can keep them open, so the wait is bounded.
        drain_timer_.expires_after(pipe_drain_timeout);
        drain_timer_.async_wait([self = this->shared_from_this()](const boost::system::error_code& timer_ec) {
            if (timer_ec == boost::asio::error::operation_aborted)
            {
                return;
            }

            self->stdout_drained_ = true;
            self->stderr_drained_ = true;
            self->report_exit_when_drained();
        });

        report_exit_when_drained();
    }

    void report_exit_when_drained()
    {
        if (!exit_code_.has_value() || !stdout_drained_ || !stderr_drained_ || exit_reported_)
        {
            return;
        }

        exit_reported_ = true;
        drain_timer_.cancel();

        // Closed before the handler runs, so the next start(), even one made from on_process_exit, can open new pipes
        close_pipes();

        if (handler_)
        {
            handler_->on_process_exit(*exit_code_);
        }
    }

    void close_pipes()
    {
        boost::system::error_code ignored_ec{};
        stdout_pipe_.close(ignored_ec);
        stderr_pipe_.close(ignored_ec);
    }

private:
    boost::asio::any_io_executor executor_;
    lux::proc::base::process_handler* handler_{nullptr};
    const std::string exe_path_;

private:
    boost::asio::readable_pipe stdout_pipe_;
    boost::asio::readable_pipe stderr_pipe_;
    mutable std::optional<boost::process::v2::process> process_;

private:
    boost::asio::steady_timer drain_timer_;
    std::optional<int> exit_code_{};
    bool stdout_drained_{false};
    bool stderr_drained_{false};
    bool exit_reported_{false};

private:
    std::vector<char> stdout_read_buffer_;
    std::vector<char> stderr_read_buffer_;
};

process::process(boost::asio::any_io_executor executor,
                 lux::proc::base::process_handler& handler,
                 const std::string& exe_path)
    : impl_{std::make_shared<impl>(executor, handler, exe_path)}
{
}

process::~process()
{
    if (!impl_)
    {
        return; // Moved-from
    }

    impl_->detach_external_references();
    impl_->shutdown();
}

lux::status process::start(const std::vector<std::string>& args)
{
    LUX_ASSERT(impl_, "Process implementation must not be null");
    return impl_->start(args);
}

void process::terminate()
{
    LUX_ASSERT(impl_, "Process implementation must not be null");
    impl_->terminate();
}

bool process::is_running() const
{
    LUX_ASSERT(impl_, "Process implementation must not be null");
    return impl_->is_running();
}

} // namespace lux::proc