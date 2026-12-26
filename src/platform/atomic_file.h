#pragma once

#include <string>

namespace sb {

// Replaces `target_path` with `temp_path` in one step. Both paths are UTF-8.
// The temporary file must be on the same filesystem as the destination.
bool atomic_replace_file(const std::string& temp_path, const std::string& target_path, std::string& error);

}  // namespace sb
