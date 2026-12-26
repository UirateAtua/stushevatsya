#pragma once

namespace sb {

// Opens a fixed-size window with an OpenGL 3.3 context. Returns false on failure.
bool window_open(int width, int height, const char* title);
bool window_close_requested();
void window_close();

// Display settings applied while the window is open.
void window_set_vsync(bool enabled);
void window_set_fullscreen(bool fullscreen);
void window_get_size(int& width, int& height);

}  // namespace sb
