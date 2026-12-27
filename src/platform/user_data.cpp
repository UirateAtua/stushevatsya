#include "platform/user_data.h"

#include <cstdlib>

namespace sb {

bool user_data_directory(std::string& directory, std::string& error) {
    directory.clear();
    error.clear();
#ifdef _WIN32
    const char* appdata = std::getenv("APPDATA");
    if (appdata == nullptr || appdata[0] == '\0') {
        error = "APPDATA is not set";
        return false;
    }
    directory = std::string(appdata) + "\\SignalBelow\\";
#else
    const char* xdg = std::getenv("XDG_DATA_HOME");
    if (xdg != nullptr && xdg[0] != '\0') {
        directory = std::string(xdg) + "/signalbelow/";
        return true;
    }
    const char* home = std::getenv("HOME");
    if (home == nullptr || home[0] == '\0') {
        error = "neither XDG_DATA_HOME nor HOME is set";
        return false;
    }
    directory = std::string(home) + "/.local/share/signalbelow/";
#endif
    return true;
}

bool settings_file_path(std::string& path, std::string& error) {
    std::string directory;
    if (!user_data_directory(directory, error)) return false;
    path = directory + "settings.json";
    return true;
}

bool save_game_file_path(std::string& path, std::string& error) {
    std::string directory;
    if (!user_data_directory(directory, error)) return false;
    path = directory + "save.json";
    return true;
}

}  // namespace sb
