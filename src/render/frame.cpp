#include "render/frame.h"

#include "raylib.h"
#include "rlgl.h"

namespace sb {
namespace {

// Dark blue-green, the planned fog colour. CI checks screenshots against it.
const Color kClearColor = {26, 38, 36, 255};

}  // namespace

bool render_frame(const char* screenshot_path) {
    BeginDrawing();
    ClearBackground(kClearColor);

    bool saved = true;
    if (screenshot_path != nullptr) {
        // Read the back buffer before EndDrawing swaps it away.
        rlDrawRenderBatchActive();
        Image image = LoadImageFromScreen();
        saved = IsImageValid(image) && ExportImage(image, screenshot_path);
        UnloadImage(image);
    }

    EndDrawing();
    return saved;
}

}  // namespace sb
