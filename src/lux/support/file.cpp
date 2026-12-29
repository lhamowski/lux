#include <lux/support/file.hpp>

#include <array>
#include <cstddef>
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

lux::result<std::string> read_file(const std::filesystem::path& path)
{
    // Linux and macOS open a directory like a file, and libc++ then reads it as an empty one
    std::error_code error{};
    if (std::filesystem::is_directory(path, error))
    {
        return lux::err("Cannot read a directory as a file (path={})", to_utf8(path));
    }

    std::ifstream file{path, std::ios::binary};
    std::string content{};

    // Up to the end instead of by the size, which is 0 for the files in /proc. read() keeps a failure in the state of
    // the stream, while std::istreambuf_iterator lets the exception of libstdc++ through
    std::array<char, 4096> chunk{};
    while (file)
    {
        file.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
        content.append(chunk.data(), static_cast<std::size_t>(file.gcount()));
    }

    // A file that did not open, or broke off, has not reached its end
    if (!file.eof())
    {
        return lux::err("Cannot read the file (path={})", to_utf8(path));
    }
    return content;
}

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
