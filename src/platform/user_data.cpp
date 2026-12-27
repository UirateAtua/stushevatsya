#include "platform/user_data.h"

#include <cstdlib>

namespace sb {
namespace {

// MSVC rejects getenv under /W4 /WX, so it needs its own lookup.
std::string environment_value(const char* name) {
#ifdef _MSC_VER
    char* value = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&value, &length, name) != 0 || value == nullptr) return std::string();
    const std::string result(value);
    std::free(value);
    return result;
#else
    const char* value = std::getenv(name);
    return value != nullptr ? std::string(value) : std::string();
#endif
}

}  // namespace

bool user_data_directory(std::string& directory, std::string& error) {
    directory.clear();
    error.clear();
#ifdef _WIN32
    const std::string appdata = environment_value("APPDATA");
    if (appdata.empty()) {
        error = "APPDATA is not set";
        return false;
    }
    directory = appdata + "\\SignalBelow\\";
#else
    const std::string xdg = environment_value("XDG_DATA_HOME");
    if (!xdg.empty()) {
        directory = xdg + "/signalbelow/";
        return true;
    }
    const std::string home = environment_value("HOME");
    if (home.empty()) {
        error = "neither XDG_DATA_HOME nor HOME is set";
        return false;
    }
    directory = home + "/.local/share/signalbelow/";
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
