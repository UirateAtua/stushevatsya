#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "assets/gpu_scene.h"
#include "assets/map.h"
#include "audio/audio.h"
#include "core/fixed_step.h"
#include "core/launch_options.h"
#include "game/game.h"
#include "game/input.h"
#include "game/settings.h"
#include "game/save_game.h"
#include "game/smoke.h"
#include "platform/input.h"
#include "platform/paths.h"
#include "platform/user_data.h"
#include "platform/window.h"
#include "raylib.h"
#include "render/world_renderer.h"
#include "rlgl.h"
#include "ui/draw.h"
#include "ui/menu.h"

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

void warn_message(const std::string& message) {
    std::fprintf(stderr, "warning: %s\n", message.c_str());
}

bool resolve_map_path(const sb::LaunchOptions& options, std::string& map_path, std::string& error) {
    if (!options.map_path.empty()) {
        map_path = options.map_path;
        return true;
    }
    std::string data_root;
    if (!sb::find_data_root(data_root, error)) return false;
    map_path = data_root + "assets/maps/prologue/map.json";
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

sb::GameConfig game_config_from_settings(const sb::Settings& settings) {
    sb::GameConfig config;
    config.look_degrees_per_pixel = settings.mouse_sensitivity;
    config.invert_y = settings.invert_y;
    config.head_bob = settings.head_bob;
    return config;
}

sb::RenderSettings render_settings_for_preset(const sb::Settings& settings, int preset) {
    sb::RenderSettings render;
    render.fov_y_degrees = settings.fov_degrees;
    render.brightness = settings.brightness;
    render.crt_amount = settings.crt_amount;
    render.gamma = settings.gamma;
    render.vignette_amount = settings.vignette;
    render.vertex_snap_amount = settings.vertex_snap_amount;
    render.four_three_mode = settings.four_three_mode;
    switch (preset) {
        case 1:  // clean: no vertex snap
            render.vertex_snap_amount = 0.0f;
            break;
        case 2:  // affine warp test
            render.affine_amount = 0.75f;
            break;
        case 3:  // raw: skip post effects
            render.post_enabled = false;
            break;
        default:
            break;
    }
    return render;
}

// Builds the inventory screen from the game state; all names come from data.
std::vector<sb::InventoryEntry> inventory_entries(const sb::GameState& game) {
    const auto text = [&](const char* key) {
        const std::string* value = sb::map_string(game.map, key);
        return value != nullptr ? *value : std::string(key);
    };
    std::vector<sb::InventoryEntry> entries;
    for (const std::string& id : game.inventory) {
        const char* label = sb::game_item_label(game, id);
        std::string name = label != nullptr ? label : id;
        std::string detail = text("item_key_detail");
        for (const sb::MapPickup& pickup : game.map.pickups) {
            if (pickup.id != id) continue;
            if (pickup.kind == "flashlight") {
                name = text("item_flashlight");
                detail = text("item_flashlight_detail");
            }
            break;
        }
        entries.push_back({std::move(name), std::move(detail), 1, sb::InventoryAction::None});
    }
    if (game.batteries > 0) {
        entries.push_back({text("item_battery"), text("item_battery_detail"), game.batteries,
                           sb::InventoryAction::UseBattery});
    }
    if (game.throwables > 0) {
        entries.push_back({text("item_throwable"), text("item_throwable_detail"), game.throwables,
                           sb::InventoryAction::Throw});
    }
    return entries;
}

int run_window(const sb::LaunchOptions& options, RunStats& stats) {
    using Clock = std::chrono::steady_clock;
    const auto load_start = Clock::now();

    std::string error;
    std::string data_root;
    if (!sb::find_data_root(data_root, error)) return report_error(stats, error);
    const std::string assets_root = data_root + "assets/";
    const std::string shaders_root = data_root + "shaders/gl330/";
    std::string map_path;
    if (!resolve_map_path(options, map_path, error)) return report_error(stats, error);

    // Settings persist in the per-user data directory. A missing file uses
    // defaults silently; a corrupt/unknown file warns and also uses defaults.
    std::string settings_path;
    std::string settings_error;
    const bool have_settings_path = sb::settings_file_path(settings_path, settings_error);
    sb::Settings user_settings = sb::settings_defaults();
    if (have_settings_path) {
        std::string load_error;
        sb::settings_load(settings_path, user_settings, load_error);
        if (!load_error.empty()) {
            warn_message("settings: " + load_error + "; using defaults");
        }
    } else {
        warn_message("settings: " + settings_error + "; using defaults in memory");
    }
    const auto save_settings = [&]() {
        if (!have_settings_path) return;
        std::string save_error;
        if (!sb::settings_save(settings_path, user_settings, save_error)) {
            warn_message("could not save settings: " + save_error);
        }
    };

    std::string save_path;
    std::string save_path_error;
    const bool have_save_path = sb::save_game_file_path(save_path, save_path_error);
    if (!have_save_path) warn_message("save games unavailable: " + save_path_error);
    sb::RuntimeMap loaded_map;
    if (!sb::load_runtime_map(map_path, loaded_map, error)) return report_error(stats, map_path + ": " + error);

    sb::GameConfig config = game_config_from_settings(user_settings);
    sb::GameState game;
    if (!sb::game_start(game, loaded_map, options.seed, config, error)) return report_error(stats, error);
    stats.collider_count = static_cast<int>(game.map.colliders.size());

    // Continue may point to a different floor than the default start map.
    // Read the safe map identifier first, then validate the full save there.
    bool save_available = false;
    if (have_save_path && sb::game_save_file_exists(save_path)) {
        std::string saved_map_name;
        std::string validation_error;
        sb::RuntimeMap saved_map;
        sb::GameState save_preview;
        if (sb::game_save_file_map_name(save_path, saved_map_name, validation_error) &&
            sb::load_runtime_map(assets_root + "maps/" + saved_map_name + "/map.json", saved_map, validation_error)) {
            save_available = sb::game_load_file(save_path, saved_map, config, save_preview, validation_error);
        }
        if (!save_available) warn_message("save slot ignored: " + validation_error);
    }

    const sb::MapView* view = nullptr;
    if (!options.view_name.empty()) {
        view = sb::find_view(game.map, options.view_name);
        if (view == nullptr) return report_error(stats, "unknown view: " + options.view_name);
    }

    std::string title = game.map.title.empty() ? game.map.name : game.map.title;
    if (!sb::window_open(kWindowWidth, kWindowHeight, title.c_str(), user_settings.fullscreen)) {
        return report_error(stats, "could not open a window with an OpenGL 3.3 context");
    }
    sb::window_set_vsync(user_settings.vsync);
    const auto apply_display = [&]() {
        sb::window_set_vsync(user_settings.vsync);
        sb::window_set_fullscreen(user_settings.fullscreen);
        const int height = static_cast<int>(user_settings.window_height);
        sb::window_set_windowed_size(height * 16 / 9, height);
        sb::window_set_frame_limit(static_cast<int>(user_settings.frame_limit));
    };
    apply_display();
    stats.gl_renderer = query_gl_renderer();

    int window_w = 0;
    int window_h = 0;
    sb::window_get_size(window_w, window_h);
    if (window_w <= 0 || window_h <= 0) {
        window_w = kWindowWidth;
        window_h = kWindowHeight;
    }

    sb::GpuScene scene;
    if (!sb::gpu_scene_load(game.map, assets_root, scene, error)) {
        sb::window_close();
        return report_error(stats, error);
    }
    sb::WorldRenderer renderer;
    if (!sb::renderer_init(renderer, window_w, window_h, shaders_root, error)) {
        sb::gpu_scene_unload(scene);
        sb::window_close();
        return report_error(stats, error);
    }
    if (!sb::renderer_resize(renderer, window_w, window_h, user_settings.four_three_mode,
                             static_cast<int>(user_settings.render_height), error)) {
        sb::renderer_shutdown(renderer);
        sb::gpu_scene_unload(scene);
        sb::window_close();
        return report_error(stats, error);
    }

    sb::AudioEngine audio;
    std::string audio_warning;
    if (!sb::audio_init(audio, assets_root, game.map, options.noaudio, audio_warning, error)) {
        sb::renderer_shutdown(renderer);
        sb::gpu_scene_unload(scene);
        sb::window_close();
        return report_error(stats, std::string("audio: ") + error);
    }
    if (!audio_warning.empty()) warn_message("audio: " + audio_warning);
    stats.load_ms = std::chrono::duration<double, std::milli>(Clock::now() - load_start).count();

    sb::MenuState menu;
    if (view != nullptr) {
        if (view->ui == sb::ViewUi::Menu) sb::menu_open(menu, false, save_available);
    } else {
        // The title menu exposes Continue only when a save slot exists.
        sb::menu_open(menu, true, save_available);
    }
    bool overlay_visible = view != nullptr && view->ui == sb::ViewUi::Overlay;
    int preset_index = 0;

    sb::FixedClock clock;
    sb::fixed_clock_reset(clock);
    sb::ButtonLatch latch;
    sb::SoundEventQueue ui_sounds;
    uint32_t caption_cursor = game.sounds.written;
    float caption_time = 0.0f;
    std::string active_caption;
    std::string active_caption_direction;
    std::vector<sb::Vec3> door_positions(scene.doors.size());
    bool show_colliders = false;
    bool show_draft_walls = false;
    bool mouse_captured = false;
    bool suppress_look = true;
    bool crouch_latched = false;
    bool crouch_was_down = false;
    sb::InventoryAction pending_action = sb::InventoryAction::None;
    bool pending_close_note = false;  // Esc while reading routes a close through the tick
    if (view == nullptr && menu.page == sb::MenuPage::Closed) {
        sb::capture_mouse(true);
        mouse_captured = true;
    }

    const auto push_ui_click = [&]() {
        sb::SoundEvent event;
        event.cue = sb::SoundCue::UiClick;
        event.spatial = false;
        event.volume = 0.7f;
        sb::sound_push(ui_sounds, event);
    };

    const auto reload_assets = [&]() {
        sb::RuntimeMap new_map;
        std::string reload_error;
        if (!sb::load_runtime_map(map_path, new_map, reload_error)) {
            warn_message("reload failed: " + map_path + ": " + reload_error);
            return;
        }
        if (!options.view_name.empty() && sb::find_view(new_map, options.view_name) == nullptr) {
            warn_message("reload failed: view " + options.view_name + " is missing from the map");
            return;
        }
        sb::GpuScene new_scene;
        if (!sb::gpu_scene_load(new_map, assets_root, new_scene, reload_error)) {
            warn_message("reload failed: " + reload_error);
            return;
        }
        if (!sb::audio_refresh(audio, assets_root, new_map, reload_error)) {
            sb::gpu_scene_unload(new_scene);
            warn_message("reload failed: " + reload_error);
            return;
        }
        const sb::GameConfig reload_config = game_config_from_settings(user_settings);
        if (!sb::game_reload(game, new_map, reload_config, reload_error)) {
            sb::gpu_scene_unload(new_scene);
            std::string ignored;
            sb::audio_refresh(audio, assets_root, game.map, ignored);
            warn_message("reload failed: " + reload_error);
            return;
        }
        sb::gpu_scene_unload(scene);
        scene = std::move(new_scene);
        door_positions.assign(scene.doors.size(), sb::Vec3{});
        if (!options.view_name.empty()) view = sb::find_view(game.map, options.view_name);
        stats.collider_count = static_cast<int>(game.map.colliders.size());
        sb::fixed_clock_reset(clock);
        latch = sb::ButtonLatch{};
    };

    const auto transition_level = [&](const std::string& destination, std::string& transition_error) {
        const std::string destination_path = assets_root + "maps/" + destination + "/map.json";
        sb::RuntimeMap destination_map;
        if (!sb::load_runtime_map(destination_path, destination_map, transition_error)) {
            transition_error = destination_path + ": " + transition_error;
            return false;
        }
        sb::GpuScene destination_scene;
        if (!sb::gpu_scene_load(destination_map, assets_root, destination_scene, transition_error)) return false;
        sb::GameState destination_game;
        if (!sb::game_enter_level(game, destination_map, config, destination_game, transition_error)) {
            sb::gpu_scene_unload(destination_scene);
            return false;
        }
        if (!sb::audio_refresh(audio, assets_root, destination_map, transition_error)) {
            sb::gpu_scene_unload(destination_scene);
            std::string ignored;
            sb::audio_refresh(audio, assets_root, game.map, ignored);
            return false;
        }

        sb::gpu_scene_unload(scene);
        scene = std::move(destination_scene);
        game = std::move(destination_game);
        map_path = destination_path;
        title = game.map.title.empty() ? game.map.name : game.map.title;
        sb::window_set_title(title.c_str());
        door_positions.assign(scene.doors.size(), sb::Vec3{});
        stats.collider_count = static_cast<int>(game.map.colliders.size());
        audio.next_game_sequence = game.sounds.written;
        caption_cursor = game.sounds.written;
        caption_time = 0.0f;
        active_caption.clear();
        active_caption_direction.clear();
        sb::fixed_clock_reset(clock);
        latch = sb::ButtonLatch{};
        crouch_latched = false;
        crouch_was_down = false;
        pending_action = sb::InventoryAction::None;
        pending_close_note = false;
        suppress_look = true;
        return true;
    };

    int exit_code = 0;
    bool screenshot_taken = false;
    bool first_frame = true;
    bool quit_requested = false;
    sb::FrameStats last_frame_stats;

    for (int frame = 1; !sb::window_close_requested() && !quit_requested; ++frame) {
        double frame_dt = static_cast<double>(GetFrameTime());
        if (first_frame) frame_dt = 0.0;
        config = game_config_from_settings(user_settings);

        const sb::DebugKeys debug_keys = sb::poll_debug_keys();
        if (debug_keys.toggle_overlay) overlay_visible = !overlay_visible;
        if (debug_keys.toggle_colliders) show_colliders = !show_colliders;
        if (debug_keys.toggle_draft_walls) show_draft_walls = !show_draft_walls;
        if (debug_keys.cycle_post) preset_index = (preset_index + 1) % sb::kPostPresetCount;
        if (debug_keys.toggle_noclip && view == nullptr && menu.page == sb::MenuPage::Closed &&
            !game.failed && !game.plan.open) {
            sb::game_set_noclip(game, !game.noclip);
        }
        const bool reload_requested =
            debug_keys.reload_assets && (view != nullptr || menu.page == sb::MenuPage::Closed);

        if (view == nullptr) {
            const bool open_inventory = menu.page == sb::MenuPage::Closed && !game.failed &&
                                         !game.plan.open && sb::inventory_key_pressed(user_settings);
            if (open_inventory) {
                sb::menu_open_inventory(menu, inventory_entries(game));
                if (mouse_captured) {
                    sb::capture_mouse(false);
                    mouse_captured = false;
                }
            } else if (menu.page == sb::MenuPage::Inventory && sb::inventory_key_pressed(user_settings)) {
                sb::menu_close(menu);
                sb::capture_mouse(true);
                mouse_captured = true;
                suppress_look = true;
            } else if (debug_keys.pause && menu.page == sb::MenuPage::Closed && !game.failed &&
                       game.reading_note < 0 && !game.plan.open) {
                sb::menu_open(menu, false, save_available);
                if (mouse_captured) {
                    sb::capture_mouse(false);
                    mouse_captured = false;
                }
            } else if (debug_keys.pause && game.reading_note >= 0) {
                // Esc closes an open note instead of opening the pause menu;
                // it is routed through the tick's interact path.
                pending_close_note = true;
            } else if (menu.page != sb::MenuPage::Closed) {
                const sb::MenuInput menu_input =
                    sb::poll_menu_input(static_cast<float>(std::min(frame_dt, 0.1)));
                const sb::MenuResult result = sb::menu_handle(menu, menu_input, user_settings);
                if (result.click) push_ui_click();
                if (result.changed) {
                    save_settings();
                    apply_display();
                }
                if (result.action != sb::InventoryAction::None) pending_action = result.action;
                if (result.save_game) {
                    std::string save_error;
                    if (!have_save_path || !sb::game_save_file(save_path, game, save_error)) {
                        if (save_error.empty()) save_error = save_path_error;
                        warn_message("could not save game: " + save_error);
                        const std::string* text = sb::map_string(game.map, "menu_save_failed");
                        menu.status_text = text != nullptr ? *text : "SAVE FAILED";
                    } else {
                        save_available = true;
                        sb::menu_set_save_available(menu, true);
                        const std::string* text = sb::map_string(game.map, "menu_saved");
                        menu.status_text = text != nullptr ? *text : "GAME SAVED";
                    }
                }
                bool loaded_game = false;
                if (result.load_game) {
                    std::string load_error;
                    std::string saved_map_name;
                    sb::RuntimeMap saved_map;
                    sb::GpuScene saved_scene;
                    sb::GameState restored;
                    bool loaded = have_save_path &&
                        sb::game_save_file_map_name(save_path, saved_map_name, load_error) &&
                        sb::load_runtime_map(assets_root + "maps/" + saved_map_name + "/map.json",
                                             saved_map, load_error) &&
                        sb::gpu_scene_load(saved_map, assets_root, saved_scene, load_error) &&
                        sb::game_load_file(save_path, saved_map, config, restored, load_error);
                    if (loaded && !sb::audio_refresh(audio, assets_root, saved_map, load_error)) loaded = false;
                    if (!loaded) {
                        sb::gpu_scene_unload(saved_scene);
                        if (load_error.empty()) load_error = save_path_error;
                        warn_message("could not load game: " + load_error);
                        save_available = false;
                        sb::menu_set_save_available(menu, false);
                        const std::string* text = sb::map_string(game.map, "menu_load_failed");
                        menu.status_text = text != nullptr ? *text : "LOAD FAILED";
                        std::string ignored;
                        sb::audio_refresh(audio, assets_root, game.map, ignored);
                    } else {
                        sb::gpu_scene_unload(scene);
                        scene = std::move(saved_scene);
                        game = std::move(restored);
                        map_path = assets_root + "maps/" + saved_map_name + "/map.json";
                        title = game.map.title.empty() ? game.map.name : game.map.title;
                        sb::window_set_title(title.c_str());
                        door_positions.assign(scene.doors.size(), sb::Vec3{});
                        stats.collider_count = static_cast<int>(game.map.colliders.size());
                        audio.next_game_sequence = game.sounds.written;
        caption_cursor = game.sounds.written;
        caption_time = 0.0f;
        active_caption.clear();
        active_caption_direction.clear();
                        sb::menu_set_save_available(menu, true);
                        sb::menu_close(menu);
                        sb::fixed_clock_reset(clock);
                        latch = sb::ButtonLatch{};
                        loaded_game = true;
                    }
                }
                if (result.resumed || loaded_game) {
                    if (!mouse_captured) {
                        sb::capture_mouse(true);
                        mouse_captured = true;
                    }
                    suppress_look = true;
                }
                if (result.quit) quit_requested = true;
            }
        }
        if (quit_requested) break;

        if (reload_requested) reload_assets();

        if (view == nullptr) {
            if (menu.page == sb::MenuPage::Closed) {
                sb::PlayerInput frame_input = sb::poll_player_input(user_settings);
                if (suppress_look) {
                    frame_input.look_dx = 0.0f;
                    frame_input.look_dy = 0.0f;
                    suppress_look = false;
                }
                if (!game.plan.open && !frame_input.plan) {
                    sb::game_apply_look(game, frame_input.look_dx, frame_input.look_dy, config);
                }
                if (user_settings.crouch_toggle) {
                    if (frame_input.crouch && !crouch_was_down) crouch_latched = !crouch_latched;
                    crouch_was_down = frame_input.crouch;
                    frame_input.crouch = crouch_latched;
                }
                frame_input.use_battery |= pending_action == sb::InventoryAction::UseBattery;
                frame_input.throw_item |= pending_action == sb::InventoryAction::Throw;
                frame_input.interact |= pending_close_note;
                pending_action = sb::InventoryAction::None;
                pending_close_note = false;
                sb::latch_buttons(latch, frame_input);
                const int ticks = sb::fixed_step_advance(clock, frame_dt);
                for (int tick = 0; tick < ticks; ++tick) {
                    sb::PlayerInput tick_input = frame_input;
                    sb::consume_buttons(latch, tick_input);
                    sb::game_tick(game, tick_input, config);
                    if (!game.requested_level.empty()) break;
                }
                if (!game.requested_level.empty()) {
                    const std::string destination = game.requested_level;
                    std::string transition_error;
                    if (!transition_level(destination, transition_error)) {
                        game.player.pos = game.player.prev_pos;
                        game.player.prev_pos = game.player.pos;
                        game.requested_level.clear();
                        warn_message("could not transition to " + destination + ": " + transition_error);
                    }
                }
            }
        }
        if (frame_dt > 0.0) caption_time = std::max(0.0f, caption_time - static_cast<float>(frame_dt));
        if (!user_settings.sound_captions || view != nullptr) {
            caption_cursor = game.sounds.written;
            caption_time = 0.0f;
            active_caption.clear();
            active_caption_direction.clear();
        } else {
            if (game.sounds.written < caption_cursor) {
                // Retry replaces GameState (including its sound queue) with a fresh run.
                caption_cursor = 0;
                caption_time = 0.0f;
                active_caption.clear();
                active_caption_direction.clear();
            }
            caption_cursor = sb::sound_reconcile_cursor(game.sounds, caption_cursor);
            while (caption_cursor != game.sounds.written) {
                const sb::SoundEvent* event = sb::sound_event_at(game.sounds, caption_cursor);
                ++caption_cursor;
                if (event == nullptr) continue;
                const char* key = sb::sound_caption_key(event->cue);
                if (key == nullptr) continue;
                const char* direction = nullptr;
                if (event->spatial) {
                    const float eye_height = config.player.eye_height +
                        (config.player.crouch_eye_height - config.player.eye_height) * game.player.crouch_blend;
                    const float dx = event->pos[0] - game.player.pos.x;
                    const float dy = event->pos[1] - (game.player.pos.y + eye_height);
                    const float dz = event->pos[2] - game.player.pos.z;
                    const float distance_squared = dx * dx + dy * dy + dz * dz;
                    // Match the audio falloff: distant sounds should not produce captions.
                    if (distance_squared > 400.0f) continue;
                    const float flat_distance = std::sqrt(dx * dx + dz * dz);
                    const float yaw = game.player.yaw_degrees * 0.01745329251994329577f;
                    direction = "caption_nearby";
                    if (flat_distance >= 0.75f) {
                        const float forward = (dx * std::sin(yaw) - dz * std::cos(yaw)) / flat_distance;
                        const float right = (dx * std::cos(yaw) + dz * std::sin(yaw)) / flat_distance;
                        if (right < -0.5f) direction = "caption_left";
                        else if (right > 0.5f) direction = "caption_right";
                        else if (forward > 0.5f) direction = "caption_ahead";
                        else if (forward < -0.5f) direction = "caption_behind";
                    }
                }
                const std::string* caption = sb::map_string(game.map, key);
                active_caption = caption != nullptr ? *caption : key;
                active_caption_direction = direction != nullptr ? direction : "";
                caption_time = 2.4f;
            }
        }
        const float alpha = sb::fixed_step_alpha(clock);

        int current_w = 0;
        int current_h = 0;
        sb::window_get_size(current_w, current_h);
        if (current_w > 0 && current_h > 0 &&
            (current_w != renderer.window_w || current_h != renderer.window_h ||
             user_settings.four_three_mode != renderer.four_three_mode ||
             static_cast<int>(user_settings.render_height) != renderer.target_height)) {
            if (!sb::renderer_resize(renderer, current_w, current_h, user_settings.four_three_mode,
                                     static_cast<int>(user_settings.render_height), error)) {
                exit_code = report_error(stats, error);
                break;
            }
        }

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
        debug.enemy = sb::enemy_render_state(game.enemy, alpha);
        debug.animation_time = (static_cast<float>(game.tick_count) + alpha) / 60.0f;
        debug.enemy_lunge = game.failed;
        debug.world = &game.world;
        debug.interpolation_alpha = alpha;
        debug.player_pos = sb::game_player_render_position(game, alpha);
        debug.player_half_extent = config.player.half_extent;
        debug.player_height = config.player.height;
        debug.show_colliders = show_colliders;
        debug.show_draft_walls = show_draft_walls;
        debug.show_enemy_sensors = overlay_visible;
        for (const sb::EnemyState& enemy : game.additional_enemies) {
            if (debug.additional_enemy_count >= 7u) break;
            debug.additional_enemies[debug.additional_enemy_count++] = sb::enemy_render_state(enemy, alpha);
        }
        sb::game_projectile_render_states(game, alpha, debug.projectiles);

        sb::RenderSettings render_settings = render_settings_for_preset(user_settings, preset_index);
        if (view == nullptr && menu.page == sb::MenuPage::Closed && !game.failed) {
            render_settings.scare_flicker = sb::game_scare_flicker(game);
        }
        // A nearly flat battery makes the beam stutter.
        if (view == nullptr && game.player.flashlight && game.player.battery < 0.12f &&
            (game.tick_count / 5) % 7 == 0) {
            render_settings.flashlight_intensity *= 0.25f;
        }
        sb::OverlayInfo overlay;
        overlay.visible = overlay_visible;
        const int fps = GetFPS();
        overlay.fps = fps > 0 ? static_cast<float>(fps)
                              : (frame_dt > 0.0 ? static_cast<float>(1.0 / frame_dt) : 0.0f);
        overlay.frame_ms = static_cast<float>(frame_dt * 1000.0);
        overlay.tick = game.tick_count;
        overlay.draw_calls = last_frame_stats.draw_calls;
        overlay.triangles = last_frame_stats.triangles;
        overlay.meshes = static_cast<int>(scene.meshes.size());
        overlay.textures = static_cast<int>(scene.textures.size());
        overlay.player_pos = view != nullptr ? camera.pos : game.player.pos;
        overlay.noclip = game.noclip;
        overlay.preset_index = preset_index;
        overlay.snap = render_settings.vertex_snap_amount;
        overlay.affine = render_settings.affine_amount;
        overlay.quantize = render_settings.quantize_amount;
        overlay.vignette = render_settings.vignette_amount;
        overlay.crt_amount = render_settings.crt_amount;
        overlay.brightness = render_settings.brightness;
        overlay.fov = render_settings.fov_y_degrees;
        overlay.post_enabled = render_settings.post_enabled;
        overlay.four_three_mode = user_settings.four_three_mode;
        const auto append_enemy_debug = [&](const sb::EnemyState& enemy) {
            if (overlay.enemy_count >= 8) return;
            char* line = overlay.enemy_lines[overlay.enemy_count++];
            if (enemy.target_active && enemy.has_last_noise) {
                std::snprintf(line, sizeof(overlay.enemy_lines[0]),
                              "%s  %s  awareness %.0f%%  target %.1f,%.1f  noise %s %.1f,%.1f",
                              enemy.id.c_str(), sb::enemy_mode_name(enemy.mode),
                              static_cast<double>(enemy.awareness * 100.0f),
                              static_cast<double>(enemy.target.x), static_cast<double>(enemy.target.z),
                              sb::noise_kind_name(enemy.last_noise_kind),
                              static_cast<double>(enemy.last_noise_pos.x), static_cast<double>(enemy.last_noise_pos.z));
            } else if (enemy.target_active) {
                std::snprintf(line, sizeof(overlay.enemy_lines[0]),
                              "%s  %s  awareness %.0f%%  target %.1f,%.1f",
                              enemy.id.c_str(), sb::enemy_mode_name(enemy.mode),
                              static_cast<double>(enemy.awareness * 100.0f),
                              static_cast<double>(enemy.target.x), static_cast<double>(enemy.target.z));
            } else if (enemy.has_last_noise) {
                std::snprintf(line, sizeof(overlay.enemy_lines[0]),
                              "%s  %s  awareness %.0f%%  noise %s %.1f,%.1f",
                              enemy.id.c_str(), sb::enemy_mode_name(enemy.mode),
                              static_cast<double>(enemy.awareness * 100.0f), sb::noise_kind_name(enemy.last_noise_kind),
                              static_cast<double>(enemy.last_noise_pos.x), static_cast<double>(enemy.last_noise_pos.z));
            } else {
                std::snprintf(line, sizeof(overlay.enemy_lines[0]), "%s  %s  awareness %.0f%%",
                              enemy.id.c_str(), sb::enemy_mode_name(enemy.mode),
                              static_cast<double>(enemy.awareness * 100.0f));
            }
        };
        if (game.enemy.active) append_enemy_debug(game.enemy);
        for (const sb::EnemyState& enemy : game.additional_enemies) append_enemy_debug(enemy);

        sb::UiFrame ui;
        ui.menu = &menu;
        ui.settings = &user_settings;
        ui.hud.visible = view == nullptr && menu.page == sb::MenuPage::Closed &&
                         !game.failed && !game.plan.open;
        ui.plan.visible = game.plan.open || (view != nullptr && view->ui == sb::ViewUi::Plan);
        ui.hud.settings = &user_settings;
        ui.note.settings = &user_settings;
        ui.plan.settings = &user_settings;
        ui.plan.cursor = game.plan.cursor;
        ui.plan.lines_in_hand = game.plan.lines_in_hand;
        ui.plan.visited_rooms = game.plan.visited_rooms;
        if (view != nullptr) {
            for (std::size_t i = 0; i < game.map.plan_rooms.size() && i < 32u; ++i) {
                const float* rect = game.map.plan_rooms[i].rect;
                if (camera.pos.x >= rect[0] && camera.pos.x < rect[2] &&
                    camera.pos.z >= rect[1] && camera.pos.z < rect[3]) {
                    ui.plan.visited_rooms |= (uint32_t{1} << i);
                }
            }
        }
        ui.plan.result_key = sb::plan_result_key(game.plan.last_result);
        ui.plan.player_pos = view != nullptr ? camera.pos : game.player.pos;
        ui.plan.player_yaw = view != nullptr ? view->yaw : game.player.yaw_degrees;
        for (const sb::MapPlanNote& note : game.map.plan_notes) {
            if (!sb::game_has_flag(game, note.flag)) continue;
            const std::string* note_text = sb::map_string(game.map, note.text_key.c_str());
            if (note_text != nullptr) ui.plan.notes.push_back(*note_text);
        }
        if (ui.hud.visible) {
            for (const sb::MapPickup& pickup : game.map.pickups) {
                if (sb::game_has_item(game, pickup.id)) {
                    ui.hud.has_item = true;
                    ui.hud.inventory_label = pickup.label.c_str();
                    break;
                }
            }
            ui.hud.has_flashlight = sb::game_has_flashlight(game);
            ui.hud.caption_text = caption_time > 0.0f ? active_caption.c_str() : nullptr;
            ui.hud.caption_direction = caption_time > 0.0f && !active_caption_direction.empty()
                                           ? active_caption_direction.c_str() : nullptr;
            ui.hud.message_key = sb::game_message_key(game.message);
            if (game.message == sb::GameMessage::Trigger && game.message_trigger >= 0 &&
                static_cast<std::size_t>(game.message_trigger) < game.map.triggers.size()) {
                ui.hud.message_key = game.map.triggers[static_cast<std::size_t>(game.message_trigger)].message_key.c_str();
            } else if (game.message == sb::GameMessage::StoryLine && !game.story_queue.empty()) {
                ui.hud.message_key = game.story_queue.front().text_key.c_str();
            }
            ui.hud.objective_key = sb::game_objective_key(game);
            const bool names_item = game.message == sb::GameMessage::KeyAcquired ||
                                    game.message == sb::GameMessage::DoorLocked ||
                                    game.message == sb::GameMessage::DoorUnlocked ||
                                    game.message == sb::GameMessage::ItemFull;
            if (names_item && game.message_item >= 0 &&
                static_cast<std::size_t>(game.message_item) < game.map.pickups.size()) {
                ui.hud.message_item_label = game.map.pickups[static_cast<std::size_t>(game.message_item)].label.c_str();
            }
            ui.hud.battery = game.player.battery;
            ui.hud.batteries = game.batteries;
            ui.hud.throwables = game.throwables;
            ui.hud.crouched = game.player.crouched;
            ui.hud.hidden = sb::game_is_hidden(game);
            ui.hud.awareness = game.enemy.awareness;
            ui.hud.hunted = game.enemy.mode == sb::EnemyMode::Chase;
            for (const sb::EnemyState& enemy : game.additional_enemies) {
                ui.hud.awareness = std::max(ui.hud.awareness, enemy.awareness);
                ui.hud.hunted = ui.hud.hunted || enemy.mode == sb::EnemyMode::Chase;
            }
            ui.hud.fps = user_settings.show_fps ? GetFPS() : 0;
            const sb::InteractionTarget target = sb::game_interaction_target(game, config);
            switch (target.kind) {
                case sb::InteractionKind::Pickup:
                    ui.hud.prompt_key = "hud_pickup";
                    if (target.index >= 0 && static_cast<std::size_t>(target.index) < game.map.pickups.size()) {
                        const sb::MapPickup& pickup =
                            game.map.pickups[static_cast<std::size_t>(target.index)];
                        if (pickup.kind == "note") ui.hud.prompt_key = "hud_read";
                        ui.hud.prompt_item_label = pickup.label.c_str();
                    }
                    break;
                case sb::InteractionKind::Use:
                    ui.hud.prompt_key = "hud_use";
                    if (target.index >= 0 && static_cast<std::size_t>(target.index) < game.map.pickups.size()) {
                        ui.hud.prompt_item_label = game.map.pickups[static_cast<std::size_t>(target.index)].label.c_str();
                    }
                    break;
                case sb::InteractionKind::DoorOpen: ui.hud.prompt_key = "hud_open"; break;
                case sb::InteractionKind::DoorClose: ui.hud.prompt_key = "hud_close"; break;
                case sb::InteractionKind::DoorLocked: ui.hud.prompt_key = "hud_locked"; break;
                case sb::InteractionKind::HidingSpot:
                    ui.hud.prompt_key = "hud_hide";
                    if (target.index >= 0 &&
                        static_cast<std::size_t>(target.index) < game.map.hiding_spots.size()) {
                        ui.hud.prompt_item_label =
                            game.map.hiding_spots[static_cast<std::size_t>(target.index)].label.c_str();
                    }
                    break;
                case sb::InteractionKind::LeaveHiding:
                    ui.hud.prompt_key = "hud_leave";
                    break;
                case sb::InteractionKind::Answer:
                    ui.hud.prompt_key = "hud_answer";
                    break;
                case sb::InteractionKind::None: break;
            }
        }
        if (game.reading_note >= 0 &&
            static_cast<std::size_t>(game.reading_note) < game.map.pickups.size()) {
            const sb::MapPickup& note = game.map.pickups[static_cast<std::size_t>(game.reading_note)];
            ui.note.visible = true;
            ui.note.text = note.text.c_str();
            ui.note.label = note.label.c_str();
        }
        if (view != nullptr && view->ui == sb::ViewUi::Note) {
            // Fixed note-overlay capture view: shows the first authored note.
            for (const sb::MapPickup& pickup : game.map.pickups) {
                if (pickup.kind == "note") {
                    ui.note.visible = true;
                    ui.note.text = pickup.text.c_str();
                    ui.note.label = pickup.label.c_str();
                    break;
                }
            }
        }
        ui.overlay = overlay;
        ui.failed.visible = game.failed || (view != nullptr && view->ui == sb::ViewUi::Failed);
        ui.failed.attempts = game.fail_count;

        sb::audio_update(audio, user_settings, game.sounds, ui_sounds, game.world, camera.pos, camera.yaw_degrees);

        const bool capture = sb::should_capture(options, frame);
        const char* screenshot_path = capture ? options.screenshot_path.c_str() : nullptr;
        sb::FrameStats frame_stats;
        const auto frame_start = Clock::now();
        const bool drew = sb::renderer_draw(renderer, scene, game.map, camera, render_settings, door_positions.data(),
                                            &game.pickup_taken, debug, ui, screenshot_path, frame_stats, error);
        const auto frame_end = Clock::now();
        if (!drew) {
            exit_code = report_error(stats, error);
            break;
        }
        last_frame_stats = frame_stats;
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
    sb::audio_shutdown(audio);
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
