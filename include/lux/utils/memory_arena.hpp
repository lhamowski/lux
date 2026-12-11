#pragma once

#include <lux/support/assert.hpp>
#include <lux/support/move.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <stack>
#include <utility>
#include <vector>

namespace lux {

template <typename T>
class growable_memory_arena : public std::enable_shared_from_this<growable_memory_arena<T>>
{
private:
    class deleter
    {
    public:
        deleter(std::weak_ptr<growable_memory_arena<T>> arena) : arena_{lux::move(arena)}
        {
        }

        void operator()(T* mem) const noexcept
        {
            std::unique_ptr<T> owned{mem};
            if (const auto arena{arena_.lock()})
            {
                arena->recycle(lux::move(owned));
            }
        }

    private:
        std::weak_ptr<growable_memory_arena<T>> arena_;
    };

public:
    using element_type = std::unique_ptr<T, deleter>;

public:
    growable_memory_arena() = delete;
    growable_memory_arena(const growable_memory_arena&) = delete;
    growable_memory_arena& operator=(const growable_memory_arena&) = delete;
    growable_memory_arena(growable_memory_arena&&) = delete;
    growable_memory_arena& operator=(growable_memory_arena&&) = delete;

    /**
     * @brief Creates an arena.
     * @param init_size Number of items to preallocate.
     * @param reserve_size Capacity reserved for each new item.
     * @param max_pool_size Most items kept for reuse; further returned items are freed.
     * @param max_item_capacity Largest capacity kept for reuse; a returned item above it is freed.
     */
    static auto
        make(std::size_t init_size, std::size_t reserve_size, std::size_t max_pool_size, std::size_t max_item_capacity)
    {
        return std::shared_ptr<growable_memory_arena<T>>(
            new growable_memory_arena<T>(init_size, reserve_size, max_pool_size, max_item_capacity));
    }

    /**
     * @brief Creates an arena that keeps at least default_min_pool_size items, and items up to four times
     * reserve_size (at least default_min_item_capacity bytes), for reuse.
     */
    static auto make(std::size_t init_size, std::size_t reserve_size)
    {
        return make(init_size,
                    reserve_size,
                    std::max(init_size, default_min_pool_size),
                    std::max(reserve_size * 4, default_min_item_capacity));
    }

public:
    static constexpr std::size_t default_min_pool_size{16};
    static constexpr std::size_t default_min_item_capacity{64 * 1024};

public:
    auto get(std::size_t size)
    {
        if (arena_.empty())
        {
            push_new();
        }

        element_type mem{arena_.top().release(), deleter{this->weak_from_this()}};
        arena_.pop();
        mem->resize(size);
        return mem;
    }

    /**
     * @brief Gets the number of items available for reuse.
     */
    std::size_t pooled_count() const noexcept
    {
        return arena_.size();
    }

private:
    growable_memory_arena(std::size_t init_size,
                          std::size_t reserve_size,
                          std::size_t max_pool_size,
                          std::size_t max_item_capacity)
        : reserve_size_{reserve_size}, max_pool_size_{max_pool_size}, max_item_capacity_{max_item_capacity}
    {
        for (std::size_t i{}; i < init_size; ++i)
        {
            push_new();
        }
    }

    void push_new()
    {
        auto val{std::make_unique<T>()};
        val->reserve(reserve_size_);
        arena_.push(lux::move(val));
    }

    // Takes back an item released by its owner. It runs inside a destructor, so it must not throw: an item the
    // pool doesn't keep, or can't store, is freed when val goes out of scope.
    void recycle(std::unique_ptr<T> val) noexcept
    {
        if (arena_.size() >= max_pool_size_ || val->capacity() > max_item_capacity_)
        {
            return;
        }

        try
        {
            arena_.push(lux::move(val));
        }
        catch (const std::bad_alloc&)
        {
            // Out of memory: val still owns the item and frees it, which is the right fallback for a cache
        }
    }

private:
    std::stack<std::unique_ptr<T>> arena_;
    std::size_t reserve_size_{};
    std::size_t max_pool_size_{};
    std::size_t max_item_capacity_{};
};

template <typename T = std::vector<std::byte>>
using growable_memory_arena_ptr = std::shared_ptr<growable_memory_arena<T>>;

template <typename T = std::vector<std::byte>>
auto make_growable_memory_arena(std::size_t init_size, std::size_t reserve_size)
{
    return growable_memory_arena<T>::make(init_size, reserve_size);
}

template <typename T = std::vector<std::byte>>
auto make_growable_memory_arena(std::size_t init_size,
                                std::size_t reserve_size,
                                std::size_t max_pool_size,
                                std::size_t max_item_capacity)
{
    return growable_memory_arena<T>::make(init_size, reserve_size, max_pool_size, max_item_capacity);
}

} // namespace lux