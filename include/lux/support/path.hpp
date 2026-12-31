#pragma once

#include <filesystem>
#include <string>

namespace lux {

/**
 * @brief Returns the directory for the application's data on this computer, without creating it.
 *
 * It lies in LOCALAPPDATA on Windows, as a company network may copy APPDATA between computers, in
 * ~/Library/Application Support on macOS and in XDG_DATA_HOME elsewhere. An empty or relative XDG_DATA_HOME is
 * ignored in favour of ~/.local/share.
 *
 * @throws std::runtime_error if the environment variable with the base directory is not set.
 */
std::filesystem::path app_data_path(const std::string& app_name);

} // namespace lux