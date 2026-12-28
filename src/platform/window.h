#pragma once

namespace sb {

// Opens a fixed-size window with an OpenGL 3.3 context. A fullscreen startup
// lets raylib create the fullscreen window directly instead of windowed first.
bool window_open(int width, int height, const char* title, bool fullscreen);
void window_set_title(const char* title);
bool window_close_requested();
void window_close();

// Display settings applied while the window is open.
void window_set_vsync(bool enabled);
void window_set_fullscreen(bool fullscreen);
void window_set_frame_limit(int frames_per_second);  // 0 removes the limit
void window_set_windowed_size(int width, int height);  // ignored while fullscreen
void window_get_size(int& width, int& height);

}  // namespace sb
