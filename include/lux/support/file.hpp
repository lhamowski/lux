#pragma once

#include <lux/support/result.hpp>

#include <filesystem>
#include <string>
#include <string_view>

namespace lux {

/**
 * @brief Reads a whole file into memory.
 *
 * The content is returned as the file holds it, without line ending conversion.
 *
 * @param path The file to read.
 * @return The content, or an error with the path, encoded in UTF-8, if there is no such file or it cannot be read.
 */
[[nodiscard]] lux::result<std::string> read_file(const std::filesystem::path& path);

/**
 * @brief Writes a whole file, replacing what it held, and creates its directory when it is missing.
 *
 * The content is written as given, without line ending conversion. The file can be left incomplete when writing
 * fails.
 *
 * @param path The file to write.
 * @param content The new content of the file.
 * @return An error with the path, encoded in UTF-8, if the directory or the file cannot be written.
 */
[[nodiscard]] lux::status write_file(const std::filesystem::path& path, std::string_view content);

} // namespace lux
