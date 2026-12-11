#include "test_case.hpp"

#include <lux/utils/random_bytes.hpp>

#include <catch2/catch_all.hpp>

#include <algorithm>
#include <cstddef>

LUX_TEST_CASE("random_bytes", "returns the requested number of bytes, different on every call", "[utils][random_bytes]")
{
    SECTION("Generates correct number of bytes")
    {
        const std::size_t count = 16;
        auto bytes = lux::random_bytes(count);
        REQUIRE(bytes.size() == count);
    }

    SECTION("Generates different bytes on subsequent calls")
    {
        const std::size_t count = 16;
        auto bytes1 = lux::random_bytes(count);
        auto bytes2 = lux::random_bytes(count);
        REQUIRE(bytes1 != bytes2);
    }

    SECTION("Generates a large buffer that is not all zeros")
    {
        const std::size_t count{1024 * 1024};
        const auto bytes{lux::random_bytes(count)};
        REQUIRE(bytes.size() == count);
        CHECK(std::ranges::any_of(bytes, [](const std::byte b) { return b != std::byte{0}; }));
    }

    SECTION("Generates zero bytes when count is zero")
    {
        const std::size_t count = 0;
        auto bytes = lux::random_bytes(count);
        REQUIRE(bytes.empty());
    }
}
