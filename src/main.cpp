#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "assets/gpu_scene.h"
#include "assets/map.h"
#include "core/fixed_step.h"
#include "core/launch_options.h"
#include "game/game.h"
#include "game/input.h"
#include "game/smoke.h"
#include "platform/input.h"
#include "platform/paths.h"
#include "platform/window.h"
#include "raylib.h"
#include "render/world_renderer.h"
#include "rlgl.h"

namespace {

constexpr int kWindowWidth = 1280;
constexpr int kWindowHeight = 720;

struct RunStats {
    int frames = 0;
    double frame_ms_sum = 0.0;
    double frame_ms_max = 0.0;
    int draw_calls_max = 0;
    int triangles_max = 0;
    double load_ms = 0.0;
    int collider_count = 0;
    int errors = 0;
    std::string gl_renderer = "unavailable";
};

std::string query_gl_renderer() {
    using GetStringFn = const unsigned char* (*)(unsigned int);
    void* raw = rlGetProcAddress("glGetString");
    GetStringFn get_string = nullptr;
    static_assert(sizeof(get_string) == sizeof(raw), "unexpected function pointer size");
    std::memcpy(&get_string, &raw, sizeof(get_string));
    if (get_string == nullptr) return "unavailable";
    const unsigned char* name = get_string(0x1F01u);  // GL_RENDERER
    return name != nullptr ? std::string(reinterpret_cast<const char*>(name)) : "unavailable";
}

std::string json_escape(const std::string& text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (const unsigned char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20u) {
                    char buffer[8];
                    std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned int>(c));
                    out += buffer;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    return out;
}

void print_stats(const RunStats& stats) {
    const double average = stats.frames > 0 ? stats.frame_ms_sum / static_cast<double>(stats.frames) : 0.0;
    std::printf(
        "{\"frame_ms_avg\": %.3f, \"frame_ms_max\": %.3f, \"draw_calls\": %d, \"triangles\": %d, "
        "\"load_ms\": %.3f, \"collider_count\": %d, \"errors\": %d, \"frames\": %d, \"gl_renderer\": \"%s\"}\n",
        average, stats.frame_ms_max, stats.draw_calls_max, stats.triangles_max, stats.load_ms, stats.collider_count,
        stats.errors, stats.frames, json_escape(stats.gl_renderer).c_str());
    std::fflush(stdout);
}

int report_error(RunStats& stats, const std::string& message) {
    ++stats.errors;
    std::fprintf(stderr, "error: %s\n", message.c_str());
    return 1;
}

bool resolve_map_path(const sb::LaunchOptions& options, std::string& map_path, std::string& error) {
    if (!options.map_path.empty()) {
        map_path = options.map_path;
        return true;
    }
    std::string data_root;
    if (!sb::find_data_root(data_root, error)) return false;
    map_path = data_root + "assets/maps/relay/map.json";
    return true;
}

int run_headless(const sb::LaunchOptions& options, RunStats& stats) {
    using Clock = std::chrono::steady_clock;
    const auto load_start = Clock::now();
    std::string error;
    std::string map_path;
    if (!resolve_map_path(options, map_path, error)) return report_error(stats, error);

    const sb::GameConfig config;
    if (options.smoke_test_ticks > 0) {
        int collider_count = 0;
        const bool ok = sb::smoke_test_run(map_path, options.smoke_test_ticks, options.seed, config, collider_count,
                                           error);
        stats.collider_count = collider_count;
        stats.load_ms = std::chrono::duration<double, std::milli>(Clock::now() - load_start).count();
        if (!ok) return report_error(stats, error);
        return 0;
    }

    sb::RuntimeMap map;
    if (!sb::load_runtime_map(map_path, map, error)) return report_error(stats, map_path + ": " + error);
    sb::GameState game;
    if (!sb::game_start(game, map, options.seed, config, error)) return report_error(stats, error);
    stats.collider_count = static_cast<int>(game.map.colliders.size());
    stats.load_ms = std::chrono::duration<double, std::milli>(Clock::now() - load_start).count();

    const sb::PlayerInput idle;
    for (int tick = 0; tick < options.exit_after; ++tick) {
        sb::game_tick(game, idle, config);
    }
    return 0;
}

int run_window(const sb::LaunchOptions& options, RunStats& stats) {
    using Clock = std::chrono::steady_clock;
    const auto load_start = Clock::now();

    std::string error;
    std::string data_root;
    if (!sb::find_data_root(data_root, error)) return report_error(stats, error);
    const std::string assets_root = data_root + "assets/";
    const std::string shaders_root = data_root + "shaders/gl330/";
    const std::string map_path =
        options.map_path.empty() ? assets_root + "maps/relay/map.json" : options.map_path;

    sb::RuntimeMap loaded_map;
    if (!sb::load_runtime_map(map_path, loaded_map, error)) return report_error(stats, map_path + ": " + error);

    const sb::GameConfig config;
    sb::GameState game;
    if (!sb::game_start(game, loaded_map, options.seed, config, error)) return report_error(stats, error);
    stats.collider_count = static_cast<int>(game.map.colliders.size());

    const sb::MapView* view = nullptr;
    if (!options.view_name.empty()) {
        view = sb::find_view(game.map, options.view_name);
        if (view == nullptr) return report_error(stats, "unknown view: " + options.view_name);
    }

    const std::string title = game.map.title.empty() ? game.map.name : game.map.title;
    if (!sb::window_open(kWindowWidth, kWindowHeight, title.c_str())) {
        return report_error(stats, "could not open a window with an OpenGL 3.3 context");
    }
    stats.gl_renderer = query_gl_renderer();

    sb::GpuScene scene;
    if (!sb::gpu_scene_load(game.map, assets_root, scene, error)) {
        sb::window_close();
        return report_error(stats, error);
    }
    sb::WorldRenderer renderer;
    if (!sb::renderer_init(renderer, kWindowWidth, kWindowHeight, shaders_root, error)) {
        sb::gpu_scene_unload(scene);
        sb::window_close();
        return report_error(stats, error);
    }
    stats.load_ms = std::chrono::duration<double, std::milli>(Clock::now() - load_start).count();

    const sb::RenderSettings settings;
    sb::FixedClock clock;
    sb::fixed_clock_reset(clock);
    sb::ButtonLatch latch;
    std::vector<sb::Vec3> door_positions(scene.doors.size());
    bool show_colliders = false;
    bool mouse_captured = false;
    if (view == nullptr) {
        sb::capture_mouse(true);
        mouse_captured = true;
    }

    int exit_code = 0;
    bool screenshot_taken = false;
    bool first_frame = true;

    for (int frame = 1; !sb::window_close_requested(); ++frame) {
        double frame_dt = static_cast<double>(GetFrameTime());
        if (first_frame) frame_dt = 0.0;
        float alpha = 0.0f;

        if (view == nullptr) {
            sb::PlayerInput frame_input = sb::poll_player_input();
            if (first_frame) {
                // DisableCursor can produce one large delta as the pointer is warped.
                frame_input.look_dx = 0.0f;
                frame_input.look_dy = 0.0f;
            }
            sb::game_apply_look(game, frame_input.look_dx, frame_input.look_dy, config);
            sb::latch_buttons(latch, frame_input);
            const int ticks = sb::fixed_step_advance(clock, frame_dt);
            for (int tick = 0; tick < ticks; ++tick) {
                sb::PlayerInput tick_input = frame_input;
                sb::consume_buttons(latch, tick_input);
                sb::game_tick(game, tick_input, config);
            }
            alpha = sb::fixed_step_alpha(clock);
        }

        const sb::DebugKeys debug_keys = sb::poll_debug_keys();
        if (debug_keys.toggle_colliders) show_colliders = !show_colliders;

        sb::FrameCamera camera;
        if (view != nullptr) {
            camera.pos = sb::Vec3{view->pos[0], view->pos[1], view->pos[2]};
            camera.yaw_degrees = view->yaw;
            camera.pitch_degrees = view->pitch;
            camera.flashlight = view->flashlight;
        } else {
            camera = sb::game_camera(game, config, alpha);
        }

        sb::game_door_render_positions(game, alpha, door_positions.data());
        sb::DebugRenderState debug;
        if (show_colliders) {
            debug.show_colliders = true;
            debug.world = &game.world;
            debug.player_pos = sb::game_player_render_position(game, alpha);
            debug.player_half_extent = config.player.half_extent;
            debug.player_height = config.player.height;
        }

        const bool capture = sb::should_capture(options, frame);
        const char* screenshot_path = capture ? options.screenshot_path.c_str() : nullptr;
        sb::FrameStats frame_stats;
        const auto frame_start = Clock::now();
        const bool drew = sb::renderer_draw(renderer, scene, game.map, camera, settings, door_positions.data(), debug,
                                            screenshot_path, frame_stats, error);
        const auto frame_end = Clock::now();
        if (!drew) {
            exit_code = report_error(stats, error);
            break;
        }
        screenshot_taken = screenshot_taken || capture;
        const double frame_ms = std::chrono::duration<double, std::milli>(frame_end - frame_start).count();
        ++stats.frames;
        stats.frame_ms_sum += frame_ms;
        stats.frame_ms_max = std::max(stats.frame_ms_max, frame_ms);
        stats.draw_calls_max = std::max(stats.draw_calls_max, frame_stats.draw_calls);
        stats.triangles_max = std::max(stats.triangles_max, frame_stats.triangles);
        first_frame = false;

        if (sb::should_exit(options, frame)) break;
    }

    if (exit_code == 0 && !options.screenshot_path.empty() && !screenshot_taken) {
        exit_code = report_error(stats, "window closed before the screenshot frame");
    }
    if (mouse_captured) sb::capture_mouse(false);
    sb::renderer_shutdown(renderer);
    sb::gpu_scene_unload(scene);
    sb::window_close();
    return exit_code;
}

int run(const sb::LaunchOptions& options, RunStats& stats) {
    if (options.headless || options.smoke_test_ticks > 0) return run_headless(options, stats);
    return run_window(options, stats);
}

}  // namespace

int main(int argc, char** argv) {
    sb::LaunchOptions options;
    std::string error;
    if (!sb::parse_launch_options(argc, argv, options, error)) {
        std::fprintf(stderr, "error: %s\n%s", error.c_str(), sb::launch_usage());
        return 2;
    }
    if (options.help) {
        std::fputs(sb::launch_usage(), stdout);
        return 0;
    }

    RunStats stats;
    const int exit_code = run(options, stats);
    if (options.stats) print_stats(stats);
    return exit_code;
}
