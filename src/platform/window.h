#pragma once

namespace sb {

// Returns false if no window or OpenGL context could be created.
bool window_open(int width, int height, const char* title);
bool window_close_requested();
void window_close();

}  // namespace sb
