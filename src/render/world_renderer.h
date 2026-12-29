#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "assets/gpu_scene.h"
#include "assets/map.h"
#include "core/camera.h"
#include "game/enemy.h"
#include "game/game.h"
#include "raylib.h"
#include "rlgl.h"
#include "ui/draw.h"
#include "ui/menu.h"

namespace sb {

struct World;
// Tunables for the PSX look and the optional CRT post pass.
struct RenderSettings {
    float fov_y_degrees = 70.0f;
    float vertex_snap_amount = 1.0f;
    float vertex_snap_coarseness = 1.0f;
    float affine_amount = 0.0f;
    float brightness = 1.0f;
    float gamma = 1.0f;
    float quantize_amount = 1.0f;
    float vignette_amount = 0.0f;
    float crt_amount = 0.30f;
    float scare_flicker = 0.0f;
    bool post_enabled = true;
    bool four_three_mode = false;
    float flashlight_color[3] = {1.0f, 0.95f, 0.82f};
    float flashlight_intensity = 2.6f;
    float flashlight_range = 8.0f;  // must stay below the map's fog end
    float flashlight_inner_cos = 0.975f;
    float flashlight_outer_cos = 0.92f;
};



// Per-frame counters. Draw calls include scene meshes, the post pass and the
// final blit; triangles are world geometry only.
struct FrameStats {
    int draw_calls = 0;
    int triangles = 0;
    int chunks_drawn = 0;
    int chunks_culled = 0;
};

struct WorldRenderer {
    int window_w = 0;
    int window_h = 0;
    int scale = 1;
    int internal_w = 0;
    int internal_h = 0;
    int offset_x = 0;
    int offset_y = 0;
    bool four_three_mode = false;
    int target_height = 216;

    Shader world_shader{};
    Shader post_shader{};
    Shader blit_shader{};

    int loc_internal_size = -1;
    int loc_snap_amount = -1;
    int loc_snap_coarseness = -1;
    int loc_camera_pos = -1;
    int loc_flashlight_dir = -1;
    int loc_flashlight_color = -1;
    int loc_flashlight_intensity = -1;
    int loc_flashlight_on = -1;
    int loc_flashlight_range = -1;
    int loc_flashlight_inner = -1;
    int loc_flashlight_outer = -1;
    int loc_fog_color = -1;
    int loc_fog_start = -1;
    int loc_fog_end = -1;
    int loc_affine_amount = -1;
    int loc_tint = -1;

    int post_loc_resolution = -1;
    int post_loc_brightness = -1;
    int post_loc_gamma = -1;
    int post_loc_quantize = -1;
    int post_loc_vignette = -1;
    int post_loc_crt_amount = -1;
    int post_loc_scare_flicker = -1;

    RenderTexture2D scene_target{};
    RenderTexture2D post_target{};
    Mesh quad{};
    bool quad_uploaded = false;
    Mesh soup_mesh{};   // one dynamic draw call for the creature and bottles
    bool soup_uploaded = false;
};

// `shaders_root` is the directory holding world.vert, world.frag, etc.
bool renderer_init(WorldRenderer& renderer, int window_w, int window_h, const std::string& shaders_root,
                   std::string& error);
void renderer_shutdown(WorldRenderer& renderer);

// Recomputes the internal resolution for the window and 4:3 mode, recreating
// render targets only when their pixel size changes.
bool renderer_resize(WorldRenderer& renderer, int window_w, int window_h, bool four_three_mode, int target_height,
                     std::string& error);

// Optional debug overlay data. `door_positions` is one interpolated position
// per GpuDoor/scene door, in map order.
struct DebugRenderState {
    bool show_colliders = false;
    bool show_draft_walls = false;
    const World* world = nullptr;
    float interpolation_alpha = 1.0f;
    Vec3 player_pos{};  // interpolated feet position
    float player_half_extent = 0.3f;
    float player_height = 1.75f;
    EnemyRenderState enemy{};
    EnemyRenderState additional_enemies[7]{};
    std::size_t additional_enemy_count = 0;
    bool show_enemy_sensors = false;
    float animation_time = 0.0f;
    bool enemy_lunge = false;
    std::vector<ProjectileRenderState> projectiles{};  // interpolated in-flight bottles
};

// UI state for one frame. Menu draws into the internal target after post;
// overlay draws at window resolution after the integer blit.
struct UiFrame {
    const MenuState* menu = nullptr;
    const Settings* settings = nullptr;
    HudInfo hud{};
    OverlayInfo overlay{};
    FailedInfo failed{};
    NoteInfo note{};
    PlanInfo plan{};
};

// Draws one complete frame. If `screenshot_path` is not null the finished
// window image is saved as a PNG before the buffers swap. Returns false and
// fills `error` if rendering or saving the screenshot failed.
bool renderer_draw(WorldRenderer& renderer, const GpuScene& scene, const RuntimeMap& map, const FrameCamera& camera,
                   const RenderSettings& settings, const Vec3* door_positions,
                   const std::vector<uint8_t>* pickup_taken, const DebugRenderState& debug, const UiFrame& ui,
                   const char* screenshot_path, FrameStats& stats, std::string& error);

}  // namespace sb
