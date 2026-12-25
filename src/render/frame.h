#pragma once

namespace sb {

// Draws one frame. If `screenshot_path` is not null, also saves that frame as a PNG.
// Returns false only if a requested screenshot could not be written.
bool render_frame(const char* screenshot_path);

}  // namespace sb
