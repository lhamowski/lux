#include "test_case.hpp"

#include <lux/support/file.hpp>

#include <lux/support/finally.hpp>

#include <catch2/catch_all.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

namespace {

using namespace std::string_view_literals;

std::string read_file(const std::filesystem::path& path)
{
    std::ifstream file{path, std::ios::binary};
    REQUIRE(file.is_open());
    return std::string{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
}

} // namespace

LUX_TEST_CASE("file", "writes the given content as the whole file", "[file][support]")
{
    const auto directory = std::filesystem::temp_directory_path() / "lux_file_test_write";
    std::filesystem::remove_all(directory);
    LUX_FINALLY({ std::filesystem::remove_all(directory); });

    SECTION("New file in a missing directory")
    {
        const auto path = directory / "nested" / "file.txt";
        REQUIRE_FALSE(std::filesystem::exists(directory));

        REQUIRE(lux::write_file(path, "content").has_value());
        CHECK(read_file(path) == "content");
    }

    SECTION("Longer file is replaced")
    {
        const auto path = directory / "file.txt";
        REQUIRE(lux::write_file(path, "a much longer content").has_value());

        REQUIRE(lux::write_file(path, "short").has_value());
        CHECK(read_file(path) == "short");
    }

    SECTION("Empty content leaves an empty file")
    {
        const auto path = directory / "file.txt";
        REQUIRE(lux::write_file(path, "content").has_value());

        REQUIRE(lux::write_file(path, {}).has_value());
        CHECK(read_file(path).empty());
    }

    SECTION("Line endings and null characters stay as given")
    {
        const auto path = directory / "file.bin";
        const auto content = "first\nsecond\r\n\0last"sv;

        REQUIRE(lux::write_file(path, content).has_value());
        CHECK(read_file(path) == content);
    }

    SECTION("Bare file name goes to the current directory")
    {
        const auto previous_directory = std::filesystem::current_path();
        std::filesystem::create_directories(directory);
        std::filesystem::current_path(directory);
        LUX_FINALLY({ std::filesystem::current_path(previous_directory); });

        REQUIRE(lux::write_file("file.txt", "content").has_value());
        CHECK(read_file(directory / "file.txt") == "content");
    }
}

LUX_TEST_CASE("file", "returns error with the path when writing fails", "[file][support]")
{
    const auto directory = std::filesystem::temp_directory_path() / "lux_file_test_error";
    std::filesystem::remove_all(directory);
    LUX_FINALLY({ std::filesystem::remove_all(directory); });

    SECTION("Parent path is a file")
    {
        const auto parent = directory / "parent";
        REQUIRE(lux::write_file(parent, "content").has_value());

        const auto result = lux::write_file(parent / "file.txt", "other");
        REQUIRE_FALSE(result.has_value());
        CHECK_THAT(result.error().str(),
                   Catch::Matchers::StartsWith("Cannot create the directory (path=") &&
                       Catch::Matchers::ContainsSubstring("parent, error="));
        CHECK(read_file(parent) == "content");
    }

    SECTION("Path is a directory named in two scripts")
    {
        // No single-byte code page has both a Cyrillic and a Polish letter
        const auto path = directory / u8"ЖŁ";
        std::filesystem::create_directories(path);

        const auto result = lux::write_file(path, "content");
        REQUIRE_FALSE(result.has_value());
        CHECK_THAT(result.error().str(),
                   Catch::Matchers::StartsWith("Cannot write the file (path=") &&
                       Catch::Matchers::EndsWith("\xD0\x96\xC5\x81)\n"));
    }

#ifdef __linux__
    SECTION("Disk is full")
    {
        // Every write to /dev/full fails, and a short one is buffered until the file is closed
        const auto result = lux::write_file("/dev/full", "content");
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().str() == "Cannot write the file (path=/dev/full)\n");
    }
#endif
}
