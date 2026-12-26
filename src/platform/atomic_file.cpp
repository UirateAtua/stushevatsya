#include "platform/atomic_file.h"

#include <filesystem>
#include <system_error>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace sb {
#ifdef _WIN32
namespace {

std::wstring widen_utf8(const std::string& text) {
    if (text.empty()) return std::wstring();
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0) return std::wstring();
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), length);
    return wide;
}

}  // namespace
#endif

bool atomic_replace_file(const std::string& temp_path, const std::string& target_path, std::string& error) {
    error.clear();
#ifdef _WIN32
    const std::wstring source = widen_utf8(temp_path);
    const std::wstring target = widen_utf8(target_path);
    if (source.empty() || target.empty()) {
        error = "could not convert settings path to UTF-16";
        return false;
    }
    if (!MoveFileExW(source.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        error = "could not atomically replace " + target_path;
        return false;
    }
    return true;
#else
    std::error_code ec;
    std::filesystem::rename(std::filesystem::u8path(temp_path), std::filesystem::u8path(target_path), ec);
    if (ec) {
        error = "could not atomically replace " + target_path;
        return false;
    }
    return true;
#endif
}

}  // namespace sb
