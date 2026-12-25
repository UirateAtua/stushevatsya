#include "platform/paths.h"

#include <filesystem>
#include <system_error>

#include "raylib.h"

namespace sb {
namespace {

bool has_data_dirs(const std::string& base) {
    std::error_code ignored;
    return std::filesystem::is_directory(std::filesystem::u8path(base + "assets"), ignored) &&
           std::filesystem::is_directory(std::filesystem::u8path(base + "shaders"), ignored);
}

}  // namespace

bool find_data_root(std::string& root, std::string& error) {
    root.clear();
    error.clear();
    if (has_data_dirs("./")) {
        root = "./";
        return true;
    }
    std::string exe_dir = GetApplicationDirectory();
    if (!exe_dir.empty()) {
        if (exe_dir.back() != '/' && exe_dir.back() != '\\') exe_dir.push_back('/');
        if (has_data_dirs(exe_dir)) {
            root = exe_dir;
            return true;
        }
    }
    error = "could not find assets/ and shaders/ in the working directory or next to the executable";
    return false;
}

}  // namespace sb
