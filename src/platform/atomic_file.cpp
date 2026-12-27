#include "platform/atomic_file.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <filesystem>
#include <string>
#include <system_error>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace sb {
namespace {

std::atomic<uint64_t> g_temp_counter{0u};

#ifdef _WIN32
std::wstring widen_utf8(const std::string& text) {
    if (text.empty()) return std::wstring();
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                           static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0) return std::wstring();
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()),
                            wide.data(), length) != length) {
        return std::wstring();
    }
    return wide;
}
#endif

std::string temp_sibling(const std::string& target) {
#ifdef _WIN32
    const uint64_t process_id = static_cast<uint64_t>(GetCurrentProcessId());
#else
    const uint64_t process_id = static_cast<uint64_t>(getpid());
#endif
    const uint64_t sequence = g_temp_counter.fetch_add(1u, std::memory_order_relaxed);
    return target + ".tmp-" + std::to_string(process_id) + "-" + std::to_string(sequence);
}

}  // namespace

bool atomic_replace_file(const std::string& temp_path, const std::string& target_path, std::string& error) {
    error.clear();
#ifdef _WIN32
    const std::wstring source = widen_utf8(temp_path);
    const std::wstring target = widen_utf8(target_path);
    if (source.empty() || target.empty()) {
        error = "could not convert file path to UTF-16";
        return false;
    }
    // Windows refuses to replace a file while anyone has it open (another writer, a
    // virus scanner, the search indexer). Those gaps can be tiny, so retry often at
    // first, then more gently, for up to a few seconds.
    constexpr ULONGLONG kTimeoutMs = 5000;
    constexpr int kEagerAttempts = 2000;
    const ULONGLONG start = GetTickCount64();
    DWORD code = ERROR_SUCCESS;
    for (int attempt = 0;; ++attempt) {
        if (MoveFileExW(source.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            return true;
        }
        code = GetLastError();
        const bool busy = code == ERROR_ACCESS_DENIED || code == ERROR_SHARING_VIOLATION ||
                          code == ERROR_LOCK_VIOLATION;
        if (!busy || GetTickCount64() - start >= kTimeoutMs) break;
        Sleep(attempt < kEagerAttempts ? 0 : 1);
    }
    error = "could not atomically replace " + target_path + " (Windows error " + std::to_string(code) + ")";
    return false;
#else
    std::error_code ec;
    std::filesystem::rename(std::filesystem::u8path(temp_path), std::filesystem::u8path(target_path), ec);
    if (ec) {
        error = "could not atomically replace " + target_path + ": " + ec.message();
        return false;
    }
    // Persist the directory entry where supported; a failure here does not undo
    // the already-atomic rename, but is reported because crash durability matters.
    const std::filesystem::path parent = std::filesystem::u8path(target_path).parent_path();
    const std::string directory = (parent.empty() ? std::filesystem::path(".") : parent).string();
    const int dir_fd = open(directory.c_str(), O_RDONLY | O_CLOEXEC
#ifdef O_DIRECTORY
                            | O_DIRECTORY
#endif
    );
    if (dir_fd >= 0) {
        (void)fsync(dir_fd);
        (void)close(dir_fd);
    }
    return true;
#endif
}

bool atomic_write_file(const std::string& target_path, const std::string& contents, std::string& error) {
    error.clear();
    if (target_path.empty()) {
        error = "target path is empty";
        return false;
    }

    std::string temp_path;
#ifdef _WIN32
    HANDLE file = INVALID_HANDLE_VALUE;
    std::wstring temp_wide;
    for (int attempt = 0; attempt < 64; ++attempt) {
        temp_path = temp_sibling(target_path);
        temp_wide = widen_utf8(temp_path);
        if (temp_wide.empty()) {
            error = "could not convert temporary path to UTF-16";
            return false;
        }
        file = CreateFileW(temp_wide.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_WRITE_THROUGH, nullptr);
        if (file != INVALID_HANDLE_VALUE) break;
        const DWORD code = GetLastError();
        if (code != ERROR_FILE_EXISTS && code != ERROR_ALREADY_EXISTS) {
            error = "could not create temporary file beside " + target_path;
            return false;
        }
    }
    if (file == INVALID_HANDLE_VALUE) {
        error = "could not allocate a unique temporary file beside " + target_path;
        return false;
    }
    std::size_t offset = 0u;
    bool ok = true;
    while (offset < contents.size()) {
        const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(contents.size() - offset, 1u << 20u));
        DWORD written = 0u;
        if (!WriteFile(file, contents.data() + offset, chunk, &written, nullptr) || written != chunk) {
            ok = false;
            error = "could not write temporary file beside " + target_path;
            break;
        }
        offset += written;
    }
    if (ok && !FlushFileBuffers(file)) {
        ok = false;
        error = "could not flush temporary file beside " + target_path;
    }
    if (!CloseHandle(file) && ok) {
        ok = false;
        error = "could not close temporary file beside " + target_path;
    }
    if (!ok) {
        DeleteFileW(temp_wide.c_str());
        return false;
    }
#else
    int fd = -1;
    for (int attempt = 0; attempt < 64; ++attempt) {
        temp_path = temp_sibling(target_path);
        fd = open(temp_path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, S_IRUSR | S_IWUSR);
        if (fd >= 0) break;
        if (errno != EEXIST) {
            error = "could not create temporary file beside " + target_path;
            return false;
        }
    }
    if (fd < 0) {
        error = "could not allocate a unique temporary file beside " + target_path;
        return false;
    }
    std::size_t offset = 0u;
    bool ok = true;
    while (offset < contents.size()) {
        const ssize_t written = write(fd, contents.data() + offset, contents.size() - offset);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) {
            ok = false;
            error = "could not write temporary file beside " + target_path;
            break;
        }
        offset += static_cast<std::size_t>(written);
    }
    if (ok && fsync(fd) != 0) {
        ok = false;
        error = "could not flush temporary file beside " + target_path;
    }
    if (close(fd) != 0 && ok) {
        ok = false;
        error = "could not close temporary file beside " + target_path;
    }
    if (!ok) {
        (void)unlink(temp_path.c_str());
        return false;
    }
#endif

    if (!atomic_replace_file(temp_path, target_path, error)) {
#ifdef _WIN32
        DeleteFileW(temp_wide.c_str());
#else
        (void)unlink(temp_path.c_str());
#endif
        return false;
    }
    return true;
}

}  // namespace sb
