#pragma once

#include <string>

namespace sb {

// Finds the directory that contains both `assets/` and `shaders/`: first the
// working directory, then next to the executable. The result always ends in a
// path separator so callers can append relative paths directly.
bool find_data_root(std::string& root, std::string& error);

}  // namespace sb
