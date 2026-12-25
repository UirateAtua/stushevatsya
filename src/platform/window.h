#pragma once

namespace sb {

// Opens a fixed-size window with an OpenGL 3.3 context. Returns false on failure.
bool window_open(int width, int height, const char* title);
bool window_close_requested();
void window_close();

}  // namespace sb
