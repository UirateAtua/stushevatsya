#pragma once

#include <map>
#include <string>
#include <vector>

namespace sb {

struct MapPart {
    std::string texture;  // relative to the assets root, forward slashes
    std::string mesh;     // relative to the assets root, forward slashes
};

struct MapChunk {
    std::string id;
    float bounds_min[3] = {0.0f, 0.0f, 0.0f};
    float bounds_max[3] = {0.0f, 0.0f, 0.0f};
    std::vector<MapPart> parts;
};

struct MapCollider {
    std::string id;
    float min[3] = {0.0f, 0.0f, 0.0f};
    float max[3] = {0.0f, 0.0f, 0.0f};
    std::string kind;
};

struct MapDoor {
    std::string id;
    std::string required_item;  // empty for an ordinary door; otherwise a pickup id
    std::string required_flag;  // optional: stays sealed until this progress flag is set
    std::vector<MapPart> parts;
    float closed_pos[3] = {0.0f, 0.0f, 0.0f};
    float open_pos[3] = {0.0f, 0.0f, 0.0f};
    float box_min[3] = {0.0f, 0.0f, 0.0f};
    float box_max[3] = {0.0f, 0.0f, 0.0f};
    float speed = 0.0f;
    float tint[3] = {1.0f, 1.0f, 1.0f};
};

struct MapPlanRoom {
    std::string id;
    float rect[4] = {0.0f, 0.0f, 0.0f, 0.0f};  // x0, z0, x1, z1
};

// A wall slot authored on the paper plan. Pencil and ink slots have a
// movable wall mesh/collider; record strokes are visual plan marks only.
struct MapDraftWall {
    std::string id;
    std::string kind = "pencil";  // pencil, ink or record
    std::string pair;
    std::string requires_flag;
    std::string drawn_flag;
    std::string erased_flag;
    std::vector<std::string> rooms;  // adjacent plan-room ids, derived by the cooker
    std::vector<MapPart> parts;       // empty for non-colliding record strokes
    float box_min[3] = {0.0f, 0.0f, 0.0f};
    float box_max[3] = {0.0f, 0.0f, 0.0f};
    float tint[3] = {1.0f, 1.0f, 1.0f};
    bool drawn = false;
    bool set = false;  // permanent, free line left by Halloran
};

struct MapPickup {
    std::string id;       // also the inventory item id
    std::string label;    // display label for the inventory and interaction prompt
    std::string kind = "key";  // "key", "battery", "throwable", "flashlight", "note" or "switch"
    std::string sets_flag;     // optional progress flag set by collecting, reading or using it
    // Readable note text; empty unless kind is "note". Level-authored fixture
    // content, never story prose.
    std::string text;
    std::vector<MapPart> parts;
    float pos[3] = {0.0f, 0.0f, 0.0f};
    float bounds_min[3] = {0.0f, 0.0f, 0.0f};  // local interaction bounds
    float bounds_max[3] = {0.0f, 0.0f, 0.0f};
    float tint[3] = {1.0f, 1.0f, 1.0f};
};

// A crouch nook (under a table, behind a crate). Standing in front of it and
// pressing E moves the player to hide_pos; the enemy cannot spot a hidden
// player unless it is already chasing them at arm's length.
struct MapHidingSpot {
    std::string id;
    std::string label;      // interaction prompt label
    float pos[3] = {0.0f, 0.0f, 0.0f};        // stand/exit position (floor)
    float hide_pos[3] = {0.0f, 0.0f, 0.0f};   // player position while hidden
    float hide_yaw_degrees = 0.0f;            // forward look direction while hidden
    float eye_height = 0.55f;                 // camera eye height while hidden
    float yaw_limit_degrees = 55.0f;          // look clamp around hide_yaw
    float pitch_limit_degrees = 25.0f;        // look clamp around level
    float bounds_min[3] = {0.0f, 0.0f, 0.0f};  // interaction bounds, local to pos
    float bounds_max[3] = {0.0f, 0.0f, 0.0f};
};

struct MapFootstepZone {
    std::string id;
    float min[2] = {0.0f, 0.0f};  // X, Z
    float max[2] = {0.0f, 0.0f};
    std::string surface = "concrete";  // concrete, tile, metal, wood
    float walk_radius = 6.0f;
    float sprint_radius = 11.0f;
    float crouch_radius = 2.0f;
};

struct MapAmbientZone {
    std::string id;
    std::string loop;  // identifier from AudioLoop catalog
    float min[3] = {0.0f, 0.0f, 0.0f};
    float max[3] = {0.0f, 0.0f, 0.0f};
    float volume = 0.35f;
    float fade_distance = 2.0f;
};

struct MapLight {
    float pos[3] = {0.0f, 0.0f, 0.0f};
    float color[3] = {0.0f, 0.0f, 0.0f};
    float radius = 0.0f;
    float intensity = 0.0f;
};

enum class ViewUi { None, Menu, Overlay, Failed, Note, Plan };

struct MapView {
    std::string name;
    float pos[3] = {0.0f, 0.0f, 0.0f};
    float yaw = 0.0f;
    float pitch = 0.0f;
    bool flashlight = false;
    ViewUi ui = ViewUi::None;
};

struct MapEnemyPoint {
    float pos[2] = {0.0f, 0.0f};  // floor position (X, Z)
    float wait = 0.0f;            // seconds to linger before moving on
};

struct MapEnemy {
    std::string id = "enemy";
    std::string archetype = "stalker";  // stalker, crawler or heavy; visual rig and traversal pace
    float spawn_pos[3] = {0.0f, 0.0f, 0.0f};
    float spawn_yaw_degrees = 0.0f;
    std::vector<MapEnemyPoint> patrol;
    std::map<std::string, float> tuning;  // optional enemy config overrides
    std::string wake_flag;  // empty means the enemy starts active
};

struct MapScare {
    std::string id;
    std::string required_item;
    std::string after_scare;  // optional earlier beat that must have fired first
    std::string sound;
    float trigger_min[3] = {0.0f, 0.0f, 0.0f};
    float trigger_max[3] = {0.0f, 0.0f, 0.0f};
    float source_pos[3] = {0.0f, 0.0f, 0.0f};
    float noise_radius = 0.0f;
    float volume = 0.0f;
    int duration_ticks = 96;
    float flicker_strength = 1.0f;
};

// A one-shot floor volume. It fires when the player is inside and has every
// requirement, then sets a flag, shows a message and/or makes a noise.
struct MapTrigger {
    std::string id;
    float min[3] = {0.0f, 0.0f, 0.0f};
    float max[3] = {0.0f, 0.0f, 0.0f};
    std::string requires_item;
    std::string requires_flag;
    std::string sets_flag;
    std::string message_key;
    std::string sound;
    float noise_radius = 0.0f;
    bool checkpoint = false;
    std::vector<std::string> lines;  // queued story string keys, shown in order
    float line_seconds = 3.0f;
};

struct MapPhone {
    std::string id;
    float pos[3] = {0.0f, 0.0f, 0.0f};
    std::string ring_flag;
    std::string answer_flag;
    bool lure = false;
};

struct MapPlanNote {
    std::string flag;
    std::string text_key;
};

// Shown in order: the current objective is the first whose flag is not set.
struct MapObjective {
    std::string text_key;
    std::string done_flag;
};

struct MapExit {
    std::string id;
    std::string destination;
    float min[3] = {0.0f, 0.0f, 0.0f};
    float max[3] = {0.0f, 0.0f, 0.0f};
};

struct RuntimeMap {
    std::string name;
    std::string title;  // may be empty; main falls back to name
    float ambient[3] = {0.0f, 0.0f, 0.0f};
    float spawn_pos[3] = {0.0f, 0.0f, 0.0f};
    float spawn_yaw_degrees = 0.0f;
    float fog_color[3] = {0.0f, 0.0f, 0.0f};
    float fog_start = 0.0f;
    float fog_end = 1.0f;
    std::vector<MapChunk> chunks;
    std::vector<MapCollider> colliders;
    std::vector<MapDoor> doors;
    int line_stock = 0;
    float smudge_seconds = 20.0f;
    std::vector<MapPlanRoom> plan_rooms;
    std::vector<MapDraftWall> draft_walls;
    std::vector<MapPickup> pickups;
    std::vector<MapHidingSpot> hiding_spots;
    std::vector<MapLight> lights;
    std::vector<MapFootstepZone> footstep_zones;
    std::vector<MapAmbientZone> ambient_zones;
    std::vector<MapView> views;
    std::vector<MapTrigger> triggers;
    std::vector<MapPhone> phones;
    std::vector<MapPlanNote> plan_notes;
    std::vector<MapObjective> objectives;
    std::vector<MapExit> exits;
    std::vector<MapScare> scares;
    bool has_enemy = false;
    MapEnemy enemy;  // compatibility alias for the first enemy
    std::vector<MapEnemy> enemies;
    std::map<std::string, std::string> strings;  // UI text lives in map data
};

const char* view_ui_name(ViewUi ui);

bool parse_runtime_map(const std::string& json_text, RuntimeMap& out, std::string& error);
bool load_runtime_map(const std::string& path, RuntimeMap& out, std::string& error);
const MapFootstepZone* map_footstep_zone_at(const RuntimeMap& map, float x, float z);
const MapView* find_view(const RuntimeMap& map, const std::string& name);
const std::string* map_string(const RuntimeMap& map, const char* key);

}  // namespace sb
