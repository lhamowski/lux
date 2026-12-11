#include "test_case.hpp"

#include <lux/utils/platform.hpp>

#include <catch2/catch_all.hpp>

#include <string>

LUX_TEST_CASE("get_hostname", "returns a non-empty host name without embedded null characters", "[utils][platform]")
{
    const auto hostname{lux::get_hostname()};
    CHECK_FALSE(hostname.empty());
    CHECK(hostname.find('\0') == std::string::npos);
}

LUX_TEST_CASE("get_os", "returns the name of the operating system it was built for", "[utils][platform]")
{
    const auto os = lux::get_os();
    CHECK_FALSE(os.empty());

#ifdef _WIN32
    CHECK(os == "Windows");
#elif __APPLE__
    CHECK(os == "macOS");
#elif __linux__
    CHECK(os == "Linux");
#endif
}
