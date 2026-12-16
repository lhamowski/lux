#include <lux/support/file.hpp>

#include <fstream>
#include <ios>
#include <string>
#include <system_error>

namespace lux {

namespace {

// On Windows path::string() throws for a character that the system's code page lacks
std::string to_utf8(const std::filesystem::path& path)
{
    const std::u8string text{path.u8string()};
    return std::string{reinterpret_cast<const char*>(text.data()), text.size()};
}

} // namespace

lux::status write_file(const std::filesystem::path& path, std::string_view content)
{
    // A bare file name has no parent path and goes to the current directory
    const std::filesystem::path directory{path.parent_path()};
    if (!directory.empty())
    {
        std::error_code error{};
        std::filesystem::create_directories(directory, error);
        if (error)
        {
            return lux::err("Cannot create the directory (path={}, error={})", to_utf8(directory), error.value());
        }
    }

    std::ofstream file{path, std::ios::binary | std::ios::trunc};
    file.write(content.data(), static_cast<std::streamsize>(content.size()));

    // The last write reaches the disk only on close, so check the stream after it
    file.close();
    if (!file)
    {
        return lux::err("Cannot write the file (path={})", to_utf8(path));
    }
    return lux::ok();
}

} // namespace lux
