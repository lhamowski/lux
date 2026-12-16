#ifdef _WIN32
// _wgetenv may generate warnings about unsafe functions
#define _CRT_SECURE_NO_WARNINGS
#endif

#include "test_case.hpp"

#include <lux/support/path.hpp>

#include <lux/support/finally.hpp>

#include <catch2/catch_all.hpp>

#include <cstdlib>
#include <filesystem>
#include <string>
#include <optional>

namespace {

// Wide on Windows, so that the tests can set characters that the system's code page lacks
using env_string = std::filesystem::path::string_type;

std::optional<env_string> read_env(const env_string& name)
{
#ifdef _WIN32
    const wchar_t* value = _wgetenv(name.c_str());
#else
    const char* value = std::getenv(name.c_str());
#endif
    return value ? std::optional<env_string>{value} : std::nullopt;
}

bool write_env(const env_string& name, const std::optional<env_string>& value)
{
#ifdef _WIN32
    // An empty value removes the variable
    return _wputenv_s(name.c_str(), value.value_or(L"").c_str()) == 0;
#else
    return (value ? ::setenv(name.c_str(), value->c_str(), 1) : ::unsetenv(name.c_str())) == 0;
#endif
}

} // namespace

LUX_TEST_CASE("path", "creates application data directory", "[path][support]")
{
    SECTION("Create app data directory")
    {
        const std::string app_name = "TestApp";

        std::optional<std::filesystem::path> app_data_path;
        REQUIRE_NOTHROW(app_data_path.emplace(lux::app_data_path(app_name)));
        REQUIRE(app_data_path.has_value());

        // Ensure the directory does not exist before creating it
        std::filesystem::remove_all(*app_data_path);
        LUX_FINALLY({ std::filesystem::remove_all(*app_data_path); });

        REQUIRE_NOTHROW(lux::create_app_data_directory(app_name));
        CHECK(std::filesystem::exists(lux::app_data_path(app_name)));
    }
}

#ifdef _WIN32

LUX_TEST_CASE("path", "keeps APPDATA characters that the system code page lacks", "[path][support]")
{
    const auto previous_appdata = read_env(L"APPDATA");
    LUX_FINALLY({ write_env(L"APPDATA", previous_appdata); });

    // No single-byte code page has both a Cyrillic and a Polish letter
    const auto appdata = std::filesystem::temp_directory_path() / L"lux_path_test_ЖŁ";
    std::filesystem::remove_all(appdata);
    LUX_FINALLY({ std::filesystem::remove_all(appdata); });
    REQUIRE(write_env(L"APPDATA", appdata.native()));

    SECTION("Path and created directory lie under the given APPDATA")
    {
        CHECK(lux::app_data_path("TestApp").native() == (appdata / L"TestApp").native());

        REQUIRE_NOTHROW(lux::create_app_data_directory("TestApp"));
        CHECK(std::filesystem::is_directory(appdata / L"TestApp"));
    }
}

#elif !defined(__APPLE__)

LUX_TEST_CASE("path", "uses XDG_DATA_HOME only when it is an absolute path", "[path][support]")
{
    const auto previous_home = read_env("HOME");
    const auto previous_xdg_data_home = read_env("XDG_DATA_HOME");
    LUX_FINALLY({
        write_env("HOME", previous_home);
        write_env("XDG_DATA_HOME", previous_xdg_data_home);
    });
    REQUIRE(write_env("HOME", "/home/test_user"));

    SECTION("Absolute value is the base directory")
    {
        REQUIRE(write_env("XDG_DATA_HOME", "/data"));
        CHECK(lux::app_data_path("TestApp") == std::filesystem::path{"/data/TestApp"});
    }

    SECTION("Unset variable falls back to the home directory")
    {
        REQUIRE(write_env("XDG_DATA_HOME", std::nullopt));
        CHECK(lux::app_data_path("TestApp") == std::filesystem::path{"/home/test_user/.local/share/TestApp"});
    }

    SECTION("Empty value falls back to the home directory")
    {
        REQUIRE(write_env("XDG_DATA_HOME", ""));
        CHECK(lux::app_data_path("TestApp") == std::filesystem::path{"/home/test_user/.local/share/TestApp"});
    }

    SECTION("Relative value falls back to the home directory")
    {
        REQUIRE(write_env("XDG_DATA_HOME", "relative"));
        CHECK(lux::app_data_path("TestApp") == std::filesystem::path{"/home/test_user/.local/share/TestApp"});
    }
}

#endif
