#include <lux/utils/random_bytes.hpp>

#include <lux/support/exception.hpp>

#ifdef _WIN32
#include <Windows.h>
#include <bcrypt.h>

#include <climits>
#elif defined(__APPLE__)
#include <stdlib.h>
#else
#include <sys/random.h>

#include <cerrno>
#include <system_error>
#endif

namespace lux {

namespace {

void fill_random(std::byte* data, std::size_t size)
{
#ifdef _WIN32
    constexpr std::size_t max_chunk_size{ULONG_MAX};
    while (size > 0)
    {
        const auto chunk{static_cast<ULONG>(size < max_chunk_size ? size : max_chunk_size)};
        const NTSTATUS status{
            BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(data), chunk, BCRYPT_USE_SYSTEM_PREFERRED_RNG)};
        if (!BCRYPT_SUCCESS(status))
        {
            throw lux::formatted_exception("Failed to generate random bytes (status={:#x})",
                                           static_cast<unsigned long>(status));
        }
        data += chunk;
        size -= chunk;
    }
#elif defined(__APPLE__)
    arc4random_buf(data, size);
#else
    while (size > 0)
    {
        const auto result{::getrandom(data, size, 0)};
        if (result < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            throw lux::formatted_exception("Failed to generate random bytes (error={})",
                                           std::error_code{errno, std::generic_category()}.message());
        }
        data += result;
        size -= static_cast<std::size_t>(result);
    }
#endif
}

} // namespace

std::vector<std::byte> random_bytes(std::size_t count)
{
    std::vector<std::byte> result(count);
    if (count > 0)
    {
        fill_random(result.data(), result.size());
    }
    return result;
}

} // namespace lux
