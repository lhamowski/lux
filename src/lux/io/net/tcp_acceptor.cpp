#include <lux/io/net/tcp_acceptor.hpp>
#include <lux/io/net/tcp_inbound_socket.hpp>
#include <lux/io/net/detail/utils.hpp>

#include <lux/support/assert.hpp>
#include <lux/support/move.hpp>

#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/ssl/stream.hpp>
#include <boost/asio/steady_timer.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <system_error>

namespace lux::net {

template <typename Derived>
class base_tcp_acceptor : public std::enable_shared_from_this<base_tcp_acceptor<Derived>>
{
public:
    std::error_code listen(const lux::net::base::endpoint& endpoint)
    {
        boost::system::error_code ec;
        acceptor_.open(boost::asio::ip::tcp::v4(), ec);
        if (ec)
        {
            return ec;
        }

        acceptor_.set_option(boost::asio::socket_base::reuse_address{config_.reuse_address}, ec);
        if (ec)
        {
            close();
            return ec;
        }

#ifndef _WIN32
        // We also set SO_REUSEPORT on unix-like systems.
        // It fixes "Address already in use" errors even when SO_REUSEADDR is set (socket in TIME_WAIT state).
        using reuse_port = boost::asio::detail::socket_option::boolean<SOL_SOCKET, SO_REUSEPORT>;
        acceptor_.set_option(reuse_port{config_.reuse_address}, ec);
        if (ec)
        {
            close();
            return ec;
        }
#endif

        const auto boost_ep = lux::net::to_boost_endpoint<boost::asio::ip::tcp>(endpoint);
        acceptor_.bind(boost_ep, ec);
        if (ec)
        {
            close();
            return ec;
        }

        acceptor_.listen(boost::asio::socket_base::max_listen_connections, ec);
        if (ec)
        {
            close();
            return ec;
        }

        accept();
        return {};
    }

    std::error_code close()
    {
        ++generation_; // Invalidates accepts and handshakes in progress, including those already queued as completed

        boost::system::error_code ec;
        acceptor_.cancel(ec); // first error is ignored

        ec = {};
        acceptor_.close(ec);

        return ec;
    }

    std::optional<lux::net::base::endpoint> local_endpoint() const
    {
        boost::system::error_code ec;
        const auto boost_ep = acceptor_.local_endpoint(ec);
        if (ec)
        {
            return std::nullopt;
        }

        return lux::net::from_boost_endpoint<boost::asio::ip::tcp>(boost_ep);
    }

    /**
     * Clears the handler.
     * This is used to prevent dangling pointers when the parent is destroyed but the impl is still alive (e.g., in
     * completion handlers).
     */
    void detach_external_references()
    {
        handler_ = nullptr;
    }

protected:
    std::shared_ptr<Derived> shared_from_base()
    {
        return std::static_pointer_cast<Derived>(this->shared_from_this());
    }

protected:
    std::uint64_t current_generation() const
    {
        return generation_;
    }

private:
    explicit base_tcp_acceptor(boost::asio::any_io_executor exe,
                               lux::net::base::tcp_acceptor_handler& handler,
                               const lux::net::base::tcp_acceptor_config& config)
        : handler_{&handler}, config_{config}, acceptor_{exe}
    {
    }

private:
    friend Derived;

    Derived& derived()
    {
        return static_cast<Derived&>(*this);
    }

private:
    void accept()
    {
        acceptor_.async_accept(
            [self = this->shared_from_this(), generation = generation_](const boost::system::error_code& ec,
                                                                        boost::asio::ip::tcp::socket socket) {
                self->on_accepted(ec, lux::move(socket), generation);
            });
    }

    void on_accepted(const boost::system::error_code& ec,
                     boost::asio::ip::tcp::socket&& socket,
                     const std::uint64_t generation)
    {
        if (generation != generation_)
        {
            return; // Completion of an accept started before the acceptor was closed; the connection is dropped
        }

        if (ec)
        {
            if (ec == boost::asio::error::operation_aborted)
            {
                return;
            }

            if (handler_)
            {
                handler_->on_accept_error(ec);
            }
        }
        else
        {
            derived().on_socket_accepted(lux::move(socket));
        }

        // Continue accepting new connections, even after an error, unless the handler closed the acceptor. Accepting on
        // a closed acceptor fails at once, so it would repeat forever.
        if (generation == generation_)
        {
            accept();
        }
    }

protected:
    lux::net::base::tcp_inbound_socket_config make_socket_config() const
    {
        return lux::net::base::tcp_inbound_socket_config{
            .buffer = config_.socket_buffer,
            .graceful_disconnect_timeout = config_.graceful_disconnect_timeout,
            .ssl_shutdown_timeout = config_.ssl_shutdown_timeout,
        };
    }

protected:
    lux::net::base::tcp_acceptor_handler* handler_{nullptr};
    lux::net::base::tcp_acceptor_config config_{};

private:
    boost::asio::ip::tcp::acceptor acceptor_;
    std::uint64_t generation_{0}; // Bumped on close to discard completions of operations from before the close
};

class tcp_acceptor::impl : public base_tcp_acceptor<tcp_acceptor::impl>
{
public:
    impl(boost::asio::any_io_executor exe,
         lux::net::base::tcp_acceptor_handler& handler,
         const lux::net::base::tcp_acceptor_config& config)
        : base_tcp_acceptor<tcp_acceptor::impl>(exe, handler, config)
    {
    }

public:
    void on_socket_accepted(boost::asio::ip::tcp::socket&& socket)
    {
        if (handler_)
        {
            handler_->on_accepted(
                std::make_unique<lux::net::tcp_inbound_socket>(lux::move(socket), make_socket_config()));
        }
    }
};

tcp_acceptor::tcp_acceptor(boost::asio::any_io_executor exe,
                           lux::net::base::tcp_acceptor_handler& handler,
                           const lux::net::base::tcp_acceptor_config& config)
    : impl_{std::make_shared<impl>(exe, handler, config)}
{
}

tcp_acceptor::~tcp_acceptor()
{
    if (!impl_)
    {
        return; // Moved-from acceptor
    }

    // The pending accept keeps the impl alive, so the acceptor must be closed here to release the port
    impl_->detach_external_references();
    impl_->close();
}

std::error_code tcp_acceptor::listen(const lux::net::base::endpoint& endpoint)
{
    LUX_ASSERT(impl_, "TCP acceptor implementation must not be null");
    return impl_->listen(endpoint);
}

std::error_code tcp_acceptor::close()
{
    LUX_ASSERT(impl_, "TCP acceptor implementation must not be null");
    return impl_->close();
}

std::optional<lux::net::base::endpoint> tcp_acceptor::local_endpoint() const
{
    LUX_ASSERT(impl_, "TCP acceptor implementation must not be null");
    return impl_->local_endpoint();
}

class ssl_tcp_acceptor::impl : public base_tcp_acceptor<ssl_tcp_acceptor::impl>
{
public:
    impl(boost::asio::any_io_executor exe,
         lux::net::base::tcp_acceptor_handler& handler,
         const lux::net::base::tcp_acceptor_config& config,
         lux::net::base::ssl_context& ssl_context)
        : base_tcp_acceptor<ssl_tcp_acceptor::impl>(exe, handler, config), ssl_context_{ssl_context}
    {
    }

public:
    void on_socket_accepted(boost::asio::ip::tcp::socket&& socket)
    {
        // on_accepted is reported only after the SSL handshake completes. Handshakes run concurrently, so a slow or
        // failing client never holds up the accept loop.
        start_handshake(lux::move(socket));
    }

private:
    // State of one accepted connection until its SSL handshake completes
    struct pending_handshake
    {
        pending_handshake(boost::asio::ip::tcp::socket&& socket, lux::net::base::ssl_context& ssl_context)
            : stream{lux::move(socket), ssl_context}, timer{stream.get_executor()}
        {
        }

        boost::asio::ssl::stream<boost::asio::ip::tcp::socket> stream;
        boost::asio::steady_timer timer;
        bool timed_out{false};
    };

private:
    void start_handshake(boost::asio::ip::tcp::socket&& socket)
    {
        const auto pending = std::make_shared<pending_handshake>(lux::move(socket), ssl_context_);

        // The timer holds only a weak reference, so it does not keep the pending handshake alive
        pending->timer.expires_after(config_.ssl_handshake_timeout);
        pending->timer.async_wait(
            [weak_pending = std::weak_ptr<pending_handshake>{pending}](const boost::system::error_code& ec) {
                if (ec == boost::asio::error::operation_aborted)
                {
                    return;
                }

                const auto locked_pending = weak_pending.lock();
                if (!locked_pending)
                {
                    return;
                }

                // Closing the socket completes the pending handshake with an error
                locked_pending->timed_out = true;
                boost::system::error_code ignored_ec{};
                locked_pending->stream.lowest_layer().close(ignored_ec);
            });

        pending->stream.async_handshake(
            boost::asio::ssl::stream_base::server,
            [self = shared_from_base(), pending, generation = current_generation()](
                const boost::system::error_code& ec) { self->on_handshake_completed(ec, *pending, generation); });
    }

    void on_handshake_completed(const boost::system::error_code& ec,
                                pending_handshake& pending,
                                const std::uint64_t generation)
    {
        pending.timer.cancel();

        if (generation != current_generation())
        {
            // The acceptor was closed during the handshake; dropping the stream closes the connection
            return;
        }

        // A timeout that fired while a successful handshake was queued has already closed the socket
        if (ec || pending.timed_out)
        {
            if (handler_)
            {
                handler_->on_accept_error(pending.timed_out ? std::make_error_code(std::errc::timed_out)
                                                            : std::error_code{ec});
            }

            return;
        }

        if (handler_)
        {
            handler_->on_accepted(
                std::make_unique<lux::net::ssl_tcp_inbound_socket>(lux::move(pending.stream), make_socket_config()));
        }
    }

private:
    lux::net::base::ssl_context& ssl_context_;
};

ssl_tcp_acceptor::ssl_tcp_acceptor(boost::asio::any_io_executor exe,
                                   lux::net::base::tcp_acceptor_handler& handler,
                                   const lux::net::base::tcp_acceptor_config& config,
                                   lux::net::base::ssl_context& ssl_context)
    : impl_{std::make_shared<impl>(exe, handler, config, ssl_context)}
{
}

ssl_tcp_acceptor::~ssl_tcp_acceptor()
{
    if (!impl_)
    {
        return; // Moved-from acceptor
    }

    // The pending accept keeps the impl alive, so the acceptor must be closed here to release the port
    impl_->detach_external_references();
    impl_->close();
}

std::error_code ssl_tcp_acceptor::listen(const lux::net::base::endpoint& endpoint)
{
    LUX_ASSERT(impl_, "SSL TCP acceptor implementation must not be null");
    return impl_->listen(endpoint);
}

std::error_code ssl_tcp_acceptor::close()
{
    LUX_ASSERT(impl_, "SSL TCP acceptor implementation must not be null");
    return impl_->close();
}

std::optional<lux::net::base::endpoint> ssl_tcp_acceptor::local_endpoint() const
{
    LUX_ASSERT(impl_, "SSL TCP acceptor implementation must not be null");
    return impl_->local_endpoint();
}

} // namespace lux::net
