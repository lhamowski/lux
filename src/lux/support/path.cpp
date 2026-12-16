#ifdef _WIN32
// _wgetenv may generate warnings about unsafe functions
#define _CRT_SECURE_NO_WARNINGS
#endif

#include <lux/support/path.hpp>

#include <cstdlib>
#include <stdexcept>

namespace lux {

#if !defined(_WIN32) && !defined(__APPLE__)
namespace {

// The XDG Base Directory Specification has an empty variable count as unset and a relative path be ignored
std::filesystem::path xdg_base_path(const char* variable, const std::filesystem::path& default_in_home)
{
    if (const char* value = std::getenv(variable))
    {
        const std::filesystem::path base_path{value};
        if (base_path.is_absolute())
        {
            return base_path;
        }
    }

    if (const char* home = std::getenv("HOME"))
    {
        return std::filesystem::path(home) / default_in_home;
    }
    throw std::runtime_error("HOME environment variable is not set.");
}

} // namespace
#endif

std::filesystem::path app_data_path(const std::string& app_name)
{
#ifdef _WIN32
    // Read the wide value: std::getenv loses the characters that the system's code page lacks
    if (const wchar_t* appdata = _wgetenv(L"APPDATA"))
    {
        return std::filesystem::path(appdata) / app_name;
    }
    else
    {
        throw std::runtime_error("APPDATA environment variable is not set.");
    }
#elif __APPLE__
    // On macOS, use the Library/Application Support directory
    if (const char* home = std::getenv("HOME"))
    {
        return std::filesystem::path(home) / "Library" / "Application Support" / app_name;
    }
    else
    {
        throw std::runtime_error("HOME environment variable is not set.");
    }
#else
    return xdg_base_path("XDG_DATA_HOME", ".local/share") / app_name;
#endif
}

void create_app_data_directory(const std::string& app_name)
{
    const auto app_data_dir = app_data_path(app_name);
    if (!std::filesystem::exists(app_data_dir))
    {
        std::filesystem::create_directories(app_data_dir);
    }
}
} // namespace lux
