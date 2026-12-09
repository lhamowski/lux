#pragma once

#include <lux/support/assert.hpp>
#include <lux/support/move.hpp>

#include <boost/asio/any_io_executor.hpp>
#include <boost/asio/error.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/system/error_code.hpp>

#include <chrono>
#include <cstdint>
#include <memory>
#include <tuple>

namespace lux::net {

// The SSL close_notify exchange shared by the outbound and inbound SSL sockets. It is bounded by a timeout, so a peer
// that never answers close_notify can't hold the shutdown, and the disconnect reported after it, forever.
class ssl_shutdown
{
public:
    ssl_shutdown(boost::asio::any_io_executor exe, const std::chrono::milliseconds timeout)
        : timer_{exe}, timeout_{timeout}
    {
    }

public:
    bool in_progress() const
    {
        return in_progress_;
    }

    // Sends close_notify on stream and waits for the peer's. Once that completes or times out, closes the transport and
    // calls on_finished(). owner must own this object and stream: the pending operations keep it alive until then.
    template <typename Stream, typename Owner, typename OnFinished>
    void start(Stream& stream, std::shared_ptr<Owner> owner, OnFinished on_finished)
    {
        LUX_ASSERT(!in_progress_, "SSL shutdown is already in progress");
        in_progress_ = true;
        const auto generation = ++generation_;

        // Cancel the pending read first, otherwise it would compete with async_shutdown for the peer's close_notify
        boost::system::error_code ignored_ec{};
        stream.lowest_layer().cancel(ignored_ec);

        timer_.expires_after(timeout_);
        timer_.async_wait([this, &stream, owner, generation](const boost::system::error_code& ec) {
            // A timeout that fired as the shutdown finished must not touch a stream the owner may have replaced since
            if (ec == boost::asio::error::operation_aborted || !in_progress_ || generation != generation_)
            {
                return;
            }

            // Closing the transport completes the pending async_shutdown with an error
            boost::system::error_code close_ec{};
            stream.lowest_layer().close(close_ec);
        });

        stream.async_shutdown(
            [this, &stream, owner, on_finished = lux::move(on_finished)](const boost::system::error_code& ec) mutable {
                // A peer closing the transport without close_notify completes the shutdown with `stream_truncated`,
                // and a timeout with `operation_aborted`. Either way the connection is over, so the error is not
                // reported.
                std::ignore = ec;

                in_progress_ = false;
                timer_.cancel();

                // Close the transport before on_finished(): the owner may connect again from there, which recreates
                // the stream
                boost::system::error_code close_ec{};
                stream.lowest_layer().close(close_ec);

                on_finished();
            });
    }

private:
    boost::asio::steady_timer timer_;
    const std::chrono::milliseconds timeout_;
    bool in_progress_{false};
    std::uint64_t generation_{0};
};

} // namespace lux::net
