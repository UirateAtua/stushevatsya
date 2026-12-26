#pragma once

#include <string>

namespace sb {

// Per-user data directory, always ending in a path separator:
//   Windows: %APPDATA%\SignalBelow\ (trailing separator included)
//   Linux:   $XDG_DATA_HOME/signalbelow/, else ~/.local/share/signalbelow/
bool user_data_directory(std::string& directory, std::string& error);

// Full path to the versioned settings file inside the user data directory.
bool settings_file_path(std::string& path, std::string& error);

}  // namespace sb
