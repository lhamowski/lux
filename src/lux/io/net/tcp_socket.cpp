#include <lux/io/net/tcp_socket.hpp>
#include <lux/io/net/detail/utils.hpp>

#include <lux/io/net/base/endpoint.hpp>
#include <lux/io/time/base/timer.hpp>
#include <lux/io/time/retry_executor.hpp>

#include <lux/support/assert.hpp>
#include <lux/support/move.hpp>
#include <lux/support/overload.hpp>
#include <lux/utils/memory_arena.hpp>

#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/ssl/error.hpp>
#include <boost/asio/ssl/stream.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/buffer.hpp>
#include <boost/asio/connect.hpp>
#include <boost/asio/write.hpp>

#include <boost/beast/core/stream_traits.hpp>

#include <concepts>
#include <cstring>
#include <deque>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <tuple>
#include <variant>
#include <vector>

namespace lux::net {

template <typename Derived>
class base_tcp_socket : public std::enable_shared_from_this<base_tcp_socket<Derived>>
{
public:
    enum class state
    {
        disconnected,
        connected,
        disconnecting,
        connecting,
        // SSL close_notify exchange in progress. on_disconnected is reported when it completes or times out; until then
        // the socket ignores further disconnects and completions of earlier operations.
        shutting_down,
    };

    state state_{state::disconnected};

    bool is_disconnected() const
    {
        return state_ == state::disconnected;
    }

    bool is_connected() const
    {
        return state_ == state::connected;
    }

    bool is_disconnecting() const
    {
        return state_ == state::disconnecting;
    }

    bool is_connecting() const
    {
        return state_ == state::connecting;
    }

    bool is_shutting_down() const
    {
        return state_ == state::shutting_down;
    }

public:
    std::error_code connect(const lux::net::base::endpoint& endpoint)
    {
        if (!is_disconnected())
        {
            return std::make_error_code(std::errc::operation_in_progress);
        }

        connect_target_ = endpoint;

        if (const auto ec = derived().initialize_socket(); ec)
        {
            return ec;
        }

        state_ = state::connecting;

        if (reconnect_executor_ && reconnect_executor_->is_retry_exhausted())
        {
            // This means that previous reconnect attempts have failed, but now we are doing a manual connect, so reset
            // the reconnect executor
            reconnect_executor_->reset();
        }

        const auto boost_ep = lux::net::to_boost_endpoint<boost::asio::ip::tcp>(endpoint);
        socket().async_connect(boost_ep, bind_to_stream([](auto& self, const auto& ec) { self.on_connected(ec); }));
        return {};
    }

    std::error_code connect(const lux::net::base::hostname_endpoint& hostname_endpoint)
    {
        if (!is_disconnected())
        {
            return std::make_error_code(std::errc::operation_in_progress);
        }

        connect_target_ = hostname_endpoint;

        if (const auto ec = derived().initialize_socket(); ec)
        {
            return ec;
        }

        state_ = state::connecting;

        if (reconnect_executor_ && reconnect_executor_->is_retry_exhausted())
        {
            // This means that previous reconnect attempts have failed, but now we are doing a manual connect, so reset
            // the reconnect executor
            reconnect_executor_->reset();
        }

        // First, resolve the host and service
        resolver_.async_resolve(
            hostname_endpoint.host(),
            std::to_string(hostname_endpoint.port()),
            boost::asio::ip::resolver_base::numeric_service,
            [self = this->shared_from_this()](const boost::system::error_code& ec,
                                              const boost::asio::ip::tcp::resolver::results_type& results) {
                self->on_resolved(ec, results);
            });

        return {};
    }

    std::error_code disconnect(bool send_pending)
    {
        if (reconnect_executor_)
        {
            // Manual disconnection, cancel any pending reconnect attempts
            reconnect_executor_->cancel();
        }

        if (send_pending)
        {
            return disconnect_gracefully();
        }
        else
        {
            return disconnect_immediately();
        }
    }

    std::error_code send(const std::span<const std::byte>& data)
    {
        if (!is_connected())
        {
            return std::make_error_code(std::errc::not_connected);
        }

        if (data.empty())
        {
            return std::make_error_code(std::errc::invalid_argument);
        }

        auto buffer = memory_arena_->get(data.size());
        std::memcpy(buffer->data(), data.data(), data.size());

        const bool can_send = pending_data_to_send_.empty();
        pending_data_to_send_.emplace_back(lux::move(buffer));

        if (can_send)
        {
            send_next_data();
        }

        return {};
    }

    std::optional<lux::net::base::endpoint> local_endpoint() const
    {
        boost::system::error_code ec;
        const auto boost_local_endpoint = socket().local_endpoint(ec);

        if (ec)
        {
            return std::nullopt; // Return empty optional if there's an error
        }

        return lux::net::from_boost_endpoint(boost_local_endpoint);
    }

    std::optional<lux::net::base::endpoint> remote_endpoint() const
    {
        boost::system::error_code ec;
        const auto boost_remote_endpoint = socket().remote_endpoint(ec);

        if (ec)
        {
            return std::nullopt; // Return empty optional if there's an error
        }

        return lux::net::from_boost_endpoint(boost_remote_endpoint);
    }

    /**
     * Clears the handler and parent references.
     * This is used to prevent dangling pointers when the parent is destroyed but the impl is still alive (e.g., in
     * completion handlers).
     */
    void detach_external_references()
    {
        handler_ = nullptr;
        parent_ = nullptr;
    }

protected:
    std::shared_ptr<Derived> shared_from_base()
    {
        // Safe to use static_pointer_cast because of CRTP pattern
        return std::static_pointer_cast<Derived>(this->shared_from_this());
    }

    // Wraps a completion handler, called as handler(derived, args...), for an operation on the current stream. The
    // wrapper keeps that stream alive until the operation completes, and drops the completion if a connect has replaced
    // the stream in the meantime: an operation aborted by a disconnect doesn't always complete with operation_aborted
    // (e.g. on Windows), so its error must not end the new connection.
    template <typename Handler>
    auto bind_to_stream(Handler handler)
    {
        // Constrained, so asio's async_connect doesn't mistake the wrapper for a connect condition
        return [self = shared_from_base(),
                stream = derived().stream_handle(),
                handler = lux::move(handler)]<typename... Args>(const Args&... args)
            requires std::invocable<const Handler&, Derived&, const Args&...>
        {
            if (stream == self->stream_handle())
            {
                handler(*self, args...);
            }
        };
    }

private:
    base_tcp_socket(lux::net::base::tcp_socket& parent,
                    boost::asio::any_io_executor exe,
                    lux::net::base::tcp_socket_handler& handler,
                    const lux::net::base::tcp_socket_config& config,
                    lux::time::base::timer_factory& timer_factory)
        : resolver_{exe},
          disconnect_timer_{exe},
          parent_{&parent},
          handler_{&handler},
          config_{config},
          memory_arena_{lux::make_growable_memory_arena(config_.buffer.initial_send_chunk_count,
                                                        config_.buffer.initial_send_chunk_size)},
          read_buffer_{config_.buffer.read_buffer_size},
          timer_factory_{timer_factory}
    {
        if (config_.reconnect.enabled)
        {
            reconnect_executor_.emplace(timer_factory_, config_.reconnect.reconnect_policy);
            reconnect_executor_->set_retry_action([this] {
                LUX_ASSERT(is_disconnected(), "Cannot reconnect when socket is not disconnected");
                reconnect();
            });
        }
    }

private:
    // Allow Derived to create instances of this base class (CRTP pattern)
    friend Derived;

    Derived& derived()
    {
        return static_cast<Derived&>(*this);
    }

    const Derived& derived() const
    {
        return static_cast<const Derived&>(*this);
    }

    auto& stream()
    {
        return derived().stream();
    }

    const auto& stream() const
    {
        return derived().stream();
    }

    auto& socket()
    {
        return boost::beast::get_lowest_layer(stream());
    }

    const auto& socket() const
    {
        return boost::beast::get_lowest_layer(stream());
    }

private:
    std::error_code close_socket()
    {
        // A resolve still in flight would otherwise open the socket again after the disconnect
        resolver_.cancel();
        disconnect_timer_.cancel();
        pending_data_to_send_.clear();
        return derived().close();
    }

    std::error_code shutdown_receive()
    {
        boost::system::error_code ec;
        socket().shutdown(boost::asio::ip::tcp::socket::shutdown_receive, ec);
        return ec;
    }

    std::error_code disconnect_gracefully()
    {
        switch (state_)
        {
        case state::disconnected:
        case state::shutting_down:
            return {}; // No error, already disconnected or disconnecting
        case state::connected:
            if (pending_data_to_send_.empty())
            {
                return disconnect_immediately(); // No pending data, disconnect immediately
            }

            state_ = state::disconnecting;
            start_disconnect_timer();
            return shutdown_receive(); // Shutdown receive to stop reading data
        case state::disconnecting:
        case state::connecting:
            return disconnect_immediately();
        }

        LUX_UNREACHABLE();
    }

    // A peer that stops reading would otherwise keep the queued data, and the disconnect, pending forever
    void start_disconnect_timer()
    {
        disconnect_timer_.expires_after(config_.graceful_disconnect_timeout);
        disconnect_timer_.async_wait([self = this->shared_from_this()](const boost::system::error_code& ec) {
            if (ec != boost::asio::error::operation_aborted && self->is_disconnecting())
            {
                self->disconnect_immediately(std::make_error_code(std::errc::timed_out));
            }
        });
    }

    std::error_code disconnect_immediately(const std::error_code& ec = {}, bool will_reconnect = false)
    {
        if (is_disconnected() || is_shutting_down())
        {
            return {}; // No error, already disconnected or the disconnect will be reported when the shutdown completes
        }

        const auto close_ec = close_socket();

        if (is_shutting_down())
        {
            // The SSL shutdown is still in progress, so the socket can't be reused yet: report it from
            // complete_shutdown()
            pending_disconnect_.emplace(ec, will_reconnect);
            return close_ec;
        }

        report_disconnect(ec, will_reconnect);
        return close_ec;
    }

    // Called by the derived class once the SSL shutdown has finished and the transport is closed
    void complete_shutdown()
    {
        LUX_ASSERT(is_shutting_down(), "Shutdown must be in progress");
        LUX_ASSERT(pending_disconnect_.has_value(), "A shutdown always has a pending disconnect to report");

        state_ = state::disconnected;

        const auto disconnect = *pending_disconnect_;
        pending_disconnect_.reset();

        // A manual disconnect during the shutdown may have cancelled the reconnect in the meantime
        const bool will_reconnect = disconnect.will_reconnect && can_reconnect();
        report_disconnect(disconnect.ec, will_reconnect);

        if (will_reconnect)
        {
            retry_reconnect();
        }
    }

    void report_disconnect(const std::error_code& ec, const bool will_reconnect)
    {
        if (handler_)
        {
            LUX_ASSERT(parent_, "TCP socket parent must not be null");
            handler_->on_disconnected(*parent_, ec, will_reconnect);
        }
    }

    bool can_reconnect() const
    {
        return reconnect_executor_.has_value() && !reconnect_executor_->is_retry_exhausted();
    }

    void retry_reconnect()
    {
        // The handler may have disconnected or connected manually from on_disconnected
        if (can_reconnect() && is_disconnected())
        {
            reconnect_executor_->retry();
        }
    }

    /**
     * Handles internal disconnection events due to socket errors.
     * This function is called when an error occurs during socket operations (e.g., read/write errors).
     * It performs immediate disconnection and initiates reconnection if configured.
     */
    void handle_disconnect(const std::error_code& ec)
    {
        if (is_shutting_down())
        {
            return; // Errors from operations completing during the SSL shutdown don't start a new disconnect
        }

        const bool will_reconnect = can_reconnect();
        disconnect_immediately(ec, will_reconnect);

        // During an SSL shutdown the disconnect is reported, and the reconnect scheduled, by complete_shutdown()
        if (will_reconnect && !is_shutting_down())
        {
            retry_reconnect();
        }
    }

    void reconnect()
    {
        LUX_ASSERT(config_.reconnect.enabled, "Reconnection is not enabled in the configuration");
        LUX_ASSERT(is_disconnected(), "Cannot reconnect if not disconnected");

        auto reconnect_func = [&](const auto& endpoint) {
            boost::system::error_code ignored_ec;
            socket().close(ignored_ec); // Ensure socket is closed before reconnecting

            if (const auto ec = connect(endpoint); ec)
            {
                // If connection fails immediately, retry using the reconnect executor
                disconnect_immediately(ec, true);
                reconnect_executor_->retry();
            }
        };

        auto overload = lux::overload{lux::move(reconnect_func),
                                      [](const std::monostate&) { LUX_ASSERT(false, "invalid target"); }};

        std::visit(lux::move(overload), connect_target_);
    }

    void read()
    {
        if (!is_connected())
        {
            return; // Cannot read if not connected
        }

        stream().async_read_some(boost::asio::mutable_buffer(read_buffer_.data(), read_buffer_.size()),
                                 bind_to_stream([](auto& self, const auto& ec, auto size) { self.on_read(ec, size); }));
    }

    void send_next_data()
    {
        if (!is_connected() && !is_disconnecting())
        {
            return;
        }

        LUX_ASSERT(!pending_data_to_send_.empty(), "No data to send");

        auto& data = pending_data_to_send_.front();
        boost::asio::async_write(stream(),
                                 boost::asio::buffer(*data),
                                 bind_to_stream([](auto& self, const auto& ec, auto size) { self.on_sent(ec, size); }));
    }

    void on_resolved(const boost::system::error_code& ec, const boost::asio::ip::tcp::resolver::results_type& results)
    {
        if (ec == boost::asio::error::operation_aborted)
        {
            return; // Resolve was cancelled by a disconnect
        }

        // If in the meantime the socket was disconnected, don't let async_connect reopen it
        if (!is_connecting())
        {
            return;
        }

        if (ec)
        {
            handle_disconnect(ec);
            return;
        }

        boost::asio::async_connect(
            socket(),
            results,
            bind_to_stream(
                [](auto& self, const boost::system::error_code& ec, const boost::asio::ip::tcp::endpoint& ep) {
                    (void)ep; // Ignore the endpoint, we only care about the error code
                    self.on_connected(ec);
                }));
    }

    void on_connected(const boost::system::error_code& ec)
    {
        if (!is_connecting())
        {
            return; // Ignore if not in connecting state
        }

        if (ec == boost::asio::error::operation_aborted)
        {
            return;
        }

        if (ec)
        {
            handle_disconnect(ec);
            return;
        }

        derived().on_connection_established();
    }

    // Marks the connection as usable: right after the TCP connect for a plain socket, after the handshake for SSL
    void complete_connect()
    {
        state_ = state::connected;

        // Only a fully established connection resets the attempts, so a failing TLS handshake counts against them
        if (reconnect_executor_)
        {
            reconnect_executor_->reset();
        }

        if (handler_)
        {
            LUX_ASSERT(parent_, "TCP socket parent must not be null");
            handler_->on_connected(*parent_);
        }

        read();
    }

    void on_read(const boost::system::error_code& ec, std::size_t size)
    {
        if (ec == boost::asio::error::operation_aborted)
        {
            return; // Operation was cancelled
        }

        // If in the meantime the socket was disconnected, ignore the read
        if (!is_connected() && !is_disconnecting())
        {
            return;
        }

        if (ec)
        {
            if (is_disconnecting())
            {
                // shutdown_receive() completes the pending read with EOF on some platforms (e.g. Linux). The queued
                // data still has to be sent, so stop reading and let on_sent() finish the disconnect.
                return;
            }

            handle_disconnect(ec);
            return;
        }

        if (size > 0 && handler_)
        {
            std::span<const std::byte> data{read_buffer_.data(), size};

            LUX_ASSERT(parent_, "TCP socket parent must not be null");
            handler_->on_data_read(*parent_, data);
        }

        read();
    }

    void on_sent(const boost::system::error_code& ec, std::size_t size)
    {
        if (ec == boost::asio::error::operation_aborted)
        {
            return; // Operation was cancelled
        }

        if (ec)
        {
            handle_disconnect(ec);
            return;
        }

        // If in the meantime the socket was disconnected, ignore the send
        if (!is_connected() && !is_disconnecting())
        {
            return;
        }

        // The deque may have been cleared by close_socket() during teardown while the state is still
        // 'disconnecting' (e.g. SSL async_shutdown is in progress). Nothing meaningful to do.
        if (pending_data_to_send_.empty())
        {
            return;
        }

        if (handler_)
        {
            LUX_ASSERT(parent_, "TCP socket parent must not be null");
            const auto& last_data_sent = *pending_data_to_send_.front();
            const auto& last_data_view = std::span<const std::byte>(last_data_sent.data(), size);
            handler_->on_data_sent(*parent_, last_data_view);
        }

        pending_data_to_send_.pop_front();
        if (!pending_data_to_send_.empty())
        {
            send_next_data();
        }
        else if (is_disconnecting())
        {
            // If we are disconnecting and there is no more pending data, close the socket immediately
            disconnect_immediately();
        }
    }

private:
    boost::asio::ip::tcp::resolver resolver_;
    boost::asio::steady_timer disconnect_timer_;
    lux::net::base::tcp_socket* parent_{nullptr};
    lux::net::base::tcp_socket_handler* handler_{nullptr};
    const lux::net::base::tcp_socket_config config_;
    std::optional<lux::time::retry_executor> reconnect_executor_;

private:
    std::variant<lux::net::base::endpoint, lux::net::base::hostname_endpoint, std::monostate> connect_target_;
    std::optional<lux::net::base::endpoint> local_endpoint_;
    std::optional<lux::net::base::endpoint> remote_endpoint_;

private:
    using arena_ptr = lux::growable_memory_arena_ptr<>;
    using arena_element = arena_ptr::element_type::element_type;
    arena_ptr memory_arena_;
    std::deque<arena_element> pending_data_to_send_;
    std::vector<std::byte> read_buffer_;

private:
    struct pending_disconnect
    {
        std::error_code ec;
        bool will_reconnect;
    };
    std::optional<pending_disconnect> pending_disconnect_{};

private:
    lux::time::base::timer_factory& timer_factory_;
};

class tcp_socket::impl : public base_tcp_socket<tcp_socket::impl>
{
public:
    impl(lux::net::tcp_socket& parent,
         boost::asio::any_io_executor exe,
         lux::net::base::tcp_socket_handler& handler,
         const lux::net::base::tcp_socket_config& config,
         lux::time::base::timer_factory& timer_factory)
        : base_tcp_socket<tcp_socket::impl>(parent, exe, handler, config, timer_factory), socket_{exe}
    {
    }

public:
    auto& stream()
    {
        return socket_;
    }

    const auto& stream() const
    {
        return socket_;
    }

    // The socket is a member reused by every connection: the impl captured by each operation keeps it alive, and
    // there is no replaced stream whose completions would have to be told apart
    std::shared_ptr<const void> stream_handle() const
    {
        return nullptr;
    }

public:
    std::error_code initialize_socket()
    {
        LUX_ASSERT(!socket_.is_open(), "Socket should not be open when initializing");

        boost::system::error_code ec;
        socket_.open(boost::asio::ip::tcp::v4(), ec);
        if (ec)
        {
            return ec;
        }

        socket_.set_option(boost::asio::socket_base::keep_alive{config_.keep_alive}, ec);
        if (ec)
        {
            boost::system::error_code ignored_ec;
            socket_.close(ignored_ec);
            return ec;
        }

        return {};
    }

    std::error_code close()
    {
        if (is_connected() || is_disconnecting())
        {
            boost::system::error_code ignored_ec;
            socket_.shutdown(boost::asio::ip::tcp::socket::shutdown_both, ignored_ec);
        }

        state_ = state::disconnected;

        boost::system::error_code ec{};
        socket_.close(ec);
        return ec;
    }

public:
    void on_connection_established()
    {
        complete_connect();
    }

private:
    boost::asio::ip::tcp::socket socket_;
};

tcp_socket::tcp_socket(boost::asio::any_io_executor exe,
                       lux::net::base::tcp_socket_handler& handler,
                       const lux::net::base::tcp_socket_config& config,
                       lux::time::base::timer_factory& timer_factory)
    : impl_{std::make_shared<impl>(*this, exe, handler, config, timer_factory)}
{
}

tcp_socket::~tcp_socket()
{
    LUX_ASSERT(impl_, "TCP socket implementation must not be null");
    impl_->detach_external_references();
    disconnect(false);
}

std::error_code tcp_socket::connect(const lux::net::base::endpoint& endpoint)
{
    LUX_ASSERT(impl_, "TCP socket implementation must not be null");
    return impl_->connect(endpoint);
}

std::error_code tcp_socket::connect(const lux::net::base::hostname_endpoint& hostname_endpoint)
{
    LUX_ASSERT(impl_, "TCP socket implementation must not be null");
    return impl_->connect(hostname_endpoint);
}

std::error_code tcp_socket::disconnect(bool send_pending)
{
    LUX_ASSERT(impl_, "TCP socket implementation must not be null");
    return impl_->disconnect(send_pending);
}

std::error_code tcp_socket::send(const std::span<const std::byte>& data)
{
    LUX_ASSERT(impl_, "TCP socket implementation must not be null");
    return impl_->send(data);
}

bool tcp_socket::is_connected() const
{
    LUX_ASSERT(impl_, "TCP socket implementation must not be null");
    return impl_->is_connected();
}

std::optional<lux::net::base::endpoint> tcp_socket::local_endpoint() const
{
    LUX_ASSERT(impl_, "TCP socket implementation must not be null");
    return impl_->local_endpoint();
}

std::optional<lux::net::base::endpoint> tcp_socket::remote_endpoint() const
{
    LUX_ASSERT(impl_, "TCP socket implementation must not be null");
    return impl_->remote_endpoint();
}

class ssl_tcp_socket::impl : public base_tcp_socket<ssl_tcp_socket::impl>
{
public:
    impl(lux::net::base::tcp_socket& parent,
         boost::asio::any_io_executor exe,
         lux::net::base::tcp_socket_handler& handler,
         const lux::net::base::tcp_socket_config& config,
         lux::time::base::timer_factory& timer_factory,
         lux::net::base::ssl_context& ssl_context)
        : base_tcp_socket<ssl_tcp_socket::impl>(parent, exe, handler, config, timer_factory),
          exe_{exe},
          ssl_context_{ssl_context},
          shutdown_timer_{exe}
    {
        stream_ = std::make_shared<stream_type>(exe_, ssl_context_);
    }

public:
    auto& stream()
    {
        LUX_ASSERT(stream_, "SSL stream is not initialized");
        return *stream_;
    }

    const auto& stream() const
    {
        LUX_ASSERT(stream_, "SSL stream is not initialized");
        return *stream_;
    }

    // Each connection gets a new stream. An aborted operation still refers to its stream when it completes, possibly
    // after connect() has replaced it, so bind_to_stream() keeps the stream alive and drops such completions.
    std::shared_ptr<const void> stream_handle() const
    {
        return stream_;
    }

public:
    std::error_code initialize_socket()
    {
        // SSL streams cannot be reused after a shutdown. Recreate the stream for each connection
        // attempt so that ssl_context_ is only ever accessed synchronously from connect(), never
        // inside an async callback that may outlive the context owner.
        // https://github.com/boostorg/beast/issues/821
        stream_ = std::make_shared<stream_type>(exe_, ssl_context_);

        boost::system::error_code ec;
        socket().open(boost::asio::ip::tcp::v4(), ec);
        if (ec)
        {
            return ec;
        }

        socket().set_option(boost::asio::socket_base::keep_alive{config_.keep_alive}, ec);
        if (ec)
        {
            boost::system::error_code ignored_ec;
            socket().close(ignored_ec);
            return ec;
        }

        if (std::holds_alternative<lux::net::base::hostname_endpoint>(connect_target_))
        {
            const auto& hostname_endpoint = std::get<lux::net::base::hostname_endpoint>(connect_target_);
            const auto host = std::string(hostname_endpoint.host());

            // Set SNI Hostname (many hosts need this to handshake successfully)
            if (!SSL_set_tlsext_host_name(stream_->native_handle(), host.c_str()))
            {
                boost::system::error_code ssl_ec{static_cast<int>(::ERR_get_error()),
                                                 boost::asio::error::get_ssl_category()};
                return ssl_ec;
            }
        }

        return {};
    }

    std::error_code close()
    {
        if (!is_connected() && !is_disconnecting())
        {
            // No completed handshake, so there is no TLS session to shut down. Closing the transport also cancels a
            // handshake in progress.
            state_ = state::disconnected;

            boost::system::error_code ec{};
            stream_->lowest_layer().close(ec);
            return ec;
        }

        state_ = state::shutting_down;

        // Cancel the pending read first, otherwise it would compete with async_shutdown for the peer's close_notify
        boost::system::error_code ignored_ec{};
        stream_->lowest_layer().cancel(ignored_ec);

        // A peer that never answers close_notify must not hold the shutdown (and on_disconnected) forever
        shutdown_timer_.expires_after(config_.ssl_shutdown_timeout);
        shutdown_timer_.async_wait([self = shared_from_base()](const boost::system::error_code& ec) {
            if (ec != boost::asio::error::operation_aborted)
            {
                self->on_shutdown_timeout();
            }
        });

        // Perform the SSL shutdown
        stream_->async_shutdown(bind_to_stream([](auto& self, const auto& ec) { self.on_shutdowned(ec); }));
        return {};
    }

public:
    void on_connection_established()
    {
        handshake();
    }

private:
    void handshake()
    {
        stream_->async_handshake(boost::asio::ssl::stream_base::client,
                                 bind_to_stream([](auto& self, const auto& ec) { self.on_handshake_completed(ec); }));
    }

private:
    void on_handshake_completed(const boost::system::error_code& ec)
    {
        if (!is_connecting())
        {
            return; // Disconnected while the handshake was in progress
        }

        if (ec)
        {
            handle_disconnect(ec);
            return;
        }

        // We want to mark the socket as connected only after the handshake is complete, even though the underlying TCP
        // connection is already established. This ensures that any data sent or received is properly
        // encrypted/decrypted.
        complete_connect();
    }

    void on_shutdown_timeout()
    {
        if (!is_shutting_down())
        {
            return;
        }

        // Closing the transport completes the pending async_shutdown with an error
        boost::system::error_code ignored_ec;
        stream_->lowest_layer().close(ignored_ec);
    }

    void on_shutdowned(const boost::system::error_code& ec)
    {
        // Non-compliant servers don't participate in the SSL/TLS shutdown process and close the underlying transport
        // layer, which completes the shutdown with `stream_truncated`; a timeout completes it with
        // `operation_aborted`. Either way the connection is over, so the error is not reported.
        std::ignore = ec;

        shutdown_timer_.cancel();

        // Close the transport before reporting: the handler may connect again from on_disconnected, which recreates
        // the stream
        boost::system::error_code ignored_ec;
        stream_->lowest_layer().close(ignored_ec);

        complete_shutdown();
    }

private:
    boost::asio::any_io_executor exe_;
    boost::asio::ssl::context& ssl_context_;

private:
    using stream_type = boost::asio::ssl::stream<boost::asio::ip::tcp::socket>;
    std::shared_ptr<stream_type> stream_;
    boost::asio::steady_timer shutdown_timer_;
};

ssl_tcp_socket::ssl_tcp_socket(boost::asio::any_io_executor exe,
                               lux::net::base::tcp_socket_handler& handler,
                               const lux::net::base::tcp_socket_config& config,
                               lux::time::base::timer_factory& timer_factory,
                               lux::net::base::ssl_context& ssl_context)
    : impl_{std::make_shared<impl>(*this, exe, handler, config, timer_factory, ssl_context)}
{
}

ssl_tcp_socket::~ssl_tcp_socket()
{
    LUX_ASSERT(impl_, "TCP socket implementation must not be null");
    impl_->detach_external_references();
    disconnect(false);
}

std::error_code ssl_tcp_socket::connect(const lux::net::base::endpoint& endpoint)
{
    LUX_ASSERT(impl_, "TCP socket implementation must not be null");
    return impl_->connect(endpoint);
}

std::error_code ssl_tcp_socket::connect(const lux::net::base::hostname_endpoint& hostname_endpoint)
{
    LUX_ASSERT(impl_, "TCP socket implementation must not be null");
    return impl_->connect(hostname_endpoint);
}

std::error_code ssl_tcp_socket::disconnect(bool send_pending)
{
    LUX_ASSERT(impl_, "TCP socket implementation must not be null");
    return impl_->disconnect(send_pending);
}

std::error_code ssl_tcp_socket::send(const std::span<const std::byte>& data)
{
    LUX_ASSERT(impl_, "TCP socket implementation must not be null");
    return impl_->send(data);
}

bool ssl_tcp_socket::is_connected() const
{
    LUX_ASSERT(impl_, "TCP socket implementation must not be null");
    return impl_->is_connected();
}

std::optional<lux::net::base::endpoint> ssl_tcp_socket::local_endpoint() const
{
    LUX_ASSERT(impl_, "TCP socket implementation must not be null");
    return impl_->local_endpoint();
}

std::optional<lux::net::base::endpoint> ssl_tcp_socket::remote_endpoint() const
{
    LUX_ASSERT(impl_, "TCP socket implementation must not be null");
    return impl_->remote_endpoint();
}

} // namespace lux::net