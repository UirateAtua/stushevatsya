#pragma once

#include <string>
#include <vector>

#include "assets/map.h"
#include "raylib.h"

namespace sb {

// GPU-side mirror of a validated runtime map. Only construct or destroy this
// while an OpenGL context is current.
struct GpuTexture {
    std::string path;
    Texture2D texture{};
};

struct GpuPart {
    int texture_index = -1;
    int mesh_index = -1;
};

struct GpuChunk {
    std::string id;
    float bounds_min[3] = {0.0f, 0.0f, 0.0f};
    float bounds_max[3] = {0.0f, 0.0f, 0.0f};
    std::vector<GpuPart> parts;
};

struct GpuDoor {
    std::string id;
    float closed_pos[3] = {0.0f, 0.0f, 0.0f};
    float tint[3] = {1.0f, 1.0f, 1.0f};
    std::vector<GpuPart> parts;
};

struct GpuDraftWall {
    std::string id;
    bool drawn = false;
    float tint[3] = {1.0f, 1.0f, 1.0f};
    std::vector<GpuPart> parts;  // empty for non-colliding record strokes
};

struct GpuPickup {
    std::string id;
    float pos[3] = {0.0f, 0.0f, 0.0f};
    float tint[3] = {1.0f, 1.0f, 1.0f};
    std::vector<GpuPart> parts;
};

struct GpuScene {
    std::vector<GpuTexture> textures;
    std::vector<Mesh> meshes;
    std::vector<GpuChunk> chunks;
    std::vector<GpuDoor> doors;
    std::vector<GpuDraftWall> drafts;
    std::vector<GpuPickup> pickups;
    int triangle_count = 0;
};

// Loads and validates every referenced texture and .cmesh under `assets_root`.
// On failure nothing remains uploaded and `error` says what and where.
bool gpu_scene_load(const RuntimeMap& map, const std::string& assets_root, GpuScene& out, std::string& error);
void gpu_scene_unload(GpuScene& scene);

}  // namespace sb
