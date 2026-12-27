#pragma once

#include <string>

namespace sb {

// Atomically writes a new file beside `target_path`, using an exclusively
// created unique temporary file before replacing the destination. Paths are UTF-8.
bool atomic_write_file(const std::string& target_path, const std::string& contents, std::string& error);

// Replaces `target_path` with `temp_path` in one step. Both paths are UTF-8.
// The temporary file must be on the same filesystem as the destination.
bool atomic_replace_file(const std::string& temp_path, const std::string& target_path, std::string& error);

}  // namespace sb
