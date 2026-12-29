#include "render/world_renderer.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "world/world.h"

namespace sb {
namespace {

constexpr float kNearPlane = 0.01f;
constexpr float kFarPlane = 1000.0f;  // matches raylib's default cull distance
// DrawMesh reads this many MaterialMap entries (MAX_MATERIAL_MAPS in rmodels.c).
constexpr int kMaterialMapCount = 12;

Matrix matrix_identity() {
    Matrix m{};
    m.m0 = 1.0f;
    m.m5 = 1.0f;
    m.m10 = 1.0f;
    m.m15 = 1.0f;
    return m;
}

Matrix matrix_translate(float x, float y, float z) {
    Matrix m = matrix_identity();
    m.m12 = x;
    m.m13 = y;
    m.m14 = z;
    return m;
}

std::string join_path(const std::string& root, const std::string& name) {
    if (root.empty()) return name;
    if (root.back() == '/') return root + name;
    return root + "/" + name;
}

float dot3(float ax, float ay, float az, float bx, float by, float bz) {
    return ax * bx + ay * by + az * bz;
}

void unload_shader_safe(Shader& shader) {
    if (shader.locs == nullptr) {
        shader = Shader{};
        return;
    }
    if (shader.id > 0) {
        UnloadShader(shader);
    } else {
        MemFree(shader.locs);  // LoadShader allocates locs even when compilation fails
    }
    shader = Shader{};
}

bool load_shader_pair(const std::string& vs_path, const std::string& fs_path, Shader& out, std::string& error) {
    out = Shader{};
    Shader loaded = LoadShader(vs_path.c_str(), fs_path.c_str());
    if (!IsShaderValid(loaded)) {
        error = "could not compile shader " + vs_path + " + " + fs_path;
        unload_shader_safe(loaded);
        return false;
    }
    out = loaded;
    return true;
}

bool upload_fullscreen_quad(Mesh& quad, std::string& error) {
    quad = Mesh{};
    quad.vertexCount = 4;
    quad.triangleCount = 2;
    quad.vertices = static_cast<float*>(MemAlloc(4u * 3u * sizeof(float)));
    quad.texcoords = static_cast<float*>(MemAlloc(4u * 2u * sizeof(float)));
    quad.indices = static_cast<unsigned short*>(MemAlloc(6u * sizeof(unsigned short)));
    if (quad.vertices == nullptr || quad.texcoords == nullptr || quad.indices == nullptr) {
        MemFree(quad.vertices);
        MemFree(quad.texcoords);
        MemFree(quad.indices);
        quad = Mesh{};
        error = "out of memory while building the fullscreen quad";
        return false;
    }
    const float positions[4][3] = {{-1.0f, -1.0f, 0.0f}, {1.0f, -1.0f, 0.0f}, {1.0f, 1.0f, 0.0f}, {-1.0f, 1.0f, 0.0f}};
    const float uvs[4][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
    const unsigned short indices[6] = {0, 1, 2, 0, 2, 3};
    for (int i = 0; i < 4; ++i) {
        std::memcpy(quad.vertices + i * 3, positions[i], 3u * sizeof(float));
        std::memcpy(quad.texcoords + i * 2, uvs[i], 2u * sizeof(float));
    }
    std::memcpy(quad.indices, indices, sizeof(indices));
    UploadMesh(&quad, false);
    if (quad.vaoId == 0 || quad.vboId == nullptr) {
        MemFree(quad.vertices);
        MemFree(quad.texcoords);
        MemFree(quad.indices);
        MemFree(quad.vboId);
        quad = Mesh{};
        error = "GPU upload of the fullscreen quad failed";
        return false;
    }
    return true;
}

Color color_from_floats(const float rgb[3]) {
    Color color{};
    color.r = static_cast<unsigned char>(std::lround(std::min(1.0f, std::max(0.0f, rgb[0])) * 255.0f));
    color.g = static_cast<unsigned char>(std::lround(std::min(1.0f, std::max(0.0f, rgb[1])) * 255.0f));
    color.b = static_cast<unsigned char>(std::lround(std::min(1.0f, std::max(0.0f, rgb[2])) * 255.0f));
    color.a = 255;
    return color;
}

void draw_indexed(WorldRenderer& renderer, const Mesh& mesh, const Texture2D& texture, Matrix transform,
                  FrameStats& stats) {
    MaterialMap maps[kMaterialMapCount] = {};
    maps[MATERIAL_MAP_DIFFUSE].texture = texture;
    maps[MATERIAL_MAP_DIFFUSE].color = WHITE;
    Material material{};
    material.shader = renderer.world_shader;
    material.maps = maps;
    DrawMesh(mesh, material, transform);
    ++stats.draw_calls;
    stats.triangles += mesh.triangleCount;
}

void draw_fullscreen(const WorldRenderer& renderer, const Shader& shader, const Texture2D& texture, FrameStats& stats) {
    MaterialMap maps[kMaterialMapCount] = {};
    maps[MATERIAL_MAP_DIFFUSE].texture = texture;
    maps[MATERIAL_MAP_DIFFUSE].color = WHITE;
    Material material{};
    material.shader = shader;
    material.maps = maps;
    DrawMesh(renderer.quad, material, matrix_identity());
    ++stats.draw_calls;
}

void draw_wire_aabb(const Aabb& box, Color color) {
    const float x0 = box.min[0];
    const float y0 = box.min[1];
    const float z0 = box.min[2];
    const float x1 = box.max[0];
    const float y1 = box.max[1];
    const float z1 = box.max[2];
    rlBegin(RL_LINES);
    rlColor4ub(color.r, color.g, color.b, color.a);
    rlVertex3f(x0, y0, z0); rlVertex3f(x1, y0, z0);
    rlVertex3f(x1, y0, z0); rlVertex3f(x1, y0, z1);
    rlVertex3f(x1, y0, z1); rlVertex3f(x0, y0, z1);
    rlVertex3f(x0, y0, z1); rlVertex3f(x0, y0, z0);
    rlVertex3f(x0, y1, z0); rlVertex3f(x1, y1, z0);
    rlVertex3f(x1, y1, z0); rlVertex3f(x1, y1, z1);
    rlVertex3f(x1, y1, z1); rlVertex3f(x0, y1, z1);
    rlVertex3f(x0, y1, z1); rlVertex3f(x0, y1, z0);
    rlVertex3f(x0, y0, z0); rlVertex3f(x0, y1, z0);
    rlVertex3f(x1, y0, z0); rlVertex3f(x1, y1, z0);
    rlVertex3f(x1, y0, z1); rlVertex3f(x1, y1, z1);
    rlVertex3f(x0, y0, z1); rlVertex3f(x0, y1, z1);
    rlEnd();
}


Vector3 actor_point(const Vec3& root, float yaw_degrees, float x, float y, float z, float bob) {
    constexpr float kActorPi = 3.14159265358979323846f;
    const float yaw = yaw_degrees * (kActorPi / 180.0f);
    const float c = std::cos(yaw);
    const float s = std::sin(yaw);
    return Vector3{root.x + x * c - z * s, root.y + y + bob, root.z + x * s + z * c};
}

// ---- Actor triangle soup ----
// The creature rigs and thrown bottles used to issue one raylib Draw* call per
// body part (about 40 draw calls for the stalker). All parts are now appended
// into one dynamic mesh and drawn with a single world-shader DrawMesh, which
// keeps the PSX look (fog, flashlight, vertex snap) and the draw-call budget.
constexpr std::size_t kSoupVertices = 24000;

struct ActorSoup {
    std::vector<float> positions;         // 3 floats per vertex
    std::vector<float> normals;           // 3 floats per vertex
    std::vector<unsigned char> colors;    // 4 bytes per vertex
    std::size_t used = 0;                 // vertices in use this frame

    void clear() { used = 0; }

    void reserve_storage() {
        positions.resize(kSoupVertices * 3);
        normals.resize(kSoupVertices * 3);
        colors.resize(kSoupVertices * 4);
    }

    void triangle(Vector3 a, Vector3 an, Vector3 b, Vector3 bn, Vector3 c, Vector3 cn, Color color) {
        if (used + 3 > kSoupVertices) return;  // hard capacity guard, never reallocates
        const float* pts[3] = {&a.x, &c.x, &b.x};
        const float* nrm[3] = {&an.x, &cn.x, &bn.x};
        for (int v = 0; v < 3; ++v) {
            const std::size_t p = used * 3;
            positions[p] = pts[v][0];
            positions[p + 1] = pts[v][1];
            positions[p + 2] = pts[v][2];
            normals[p] = nrm[v][0];
            normals[p + 1] = nrm[v][1];
            normals[p + 2] = nrm[v][2];
            const std::size_t q = used * 4;
            colors[q] = color.r;
            colors[q + 1] = color.g;
            colors[q + 2] = color.b;
            colors[q + 3] = color.a;
            ++used;
        }
    }
};

ActorSoup actor_soup{};

Vector3 v3_sub(Vector3 a, Vector3 b) { return Vector3{a.x - b.x, a.y - b.y, a.z - b.z}; }
Vector3 v3_scale(Vector3 a, float s) { return Vector3{a.x * s, a.y * s, a.z * s}; }
float v3_len(Vector3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
Vector3 v3_norm(Vector3 a) {
    const float length = v3_len(a);
    return length > 1e-9f ? v3_scale(a, 1.0f / length) : Vector3{0.0f, 1.0f, 0.0f};
}
Vector3 v3_cross(Vector3 a, Vector3 b) {
    return Vector3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

// A cheap stable perpendicular for building a frame around an axis.
Vector3 v3_perpendicular(Vector3 axis) {
    Vector3 candidate = std::fabs(axis.y) < 0.9f ? Vector3{0.0f, 1.0f, 0.0f} : Vector3{1.0f, 0.0f, 0.0f};
    return v3_norm(v3_cross(candidate, axis));
}

// Port of raylib's DrawCapsule triangle layout, appending smooth normals.
void soup_capsule(Vector3 start, Vector3 end, float radius, int rings, int slices, Color color) {
    if (slices < 3) slices = 3;
    if (rings < 1) rings = 1;
    Vector3 direction = v3_sub(end, start);
    const bool sphere_case = direction.x == 0.0f && direction.y == 0.0f && direction.z == 0.0f;
    if (sphere_case) direction = Vector3{0.0f, 1.0f, 0.0f};
    Vector3 b0 = v3_norm(direction);
    Vector3 b1 = v3_perpendicular(b0);
    Vector3 b2 = v3_norm(v3_cross(b1, b0));
    Vector3 cap_center = end;
    const float slice_angle = 6.28318530717958647692f / static_cast<float>(slices);
    const float ring_angle = 1.57079632679489655800f / static_cast<float>(rings);

    for (int cap = 0; cap < 2; ++cap) {
        for (int i = 0; i < rings; ++i) {
            for (int j = 0; j < slices; ++j) {
                const float ring_sin[2] = {std::sin(slice_angle * static_cast<float>(j)),
                                           std::sin(slice_angle * static_cast<float>(j + 1))};
                const float ring_cos[2] = {std::cos(slice_angle * static_cast<float>(j)),
                                           std::cos(slice_angle * static_cast<float>(j + 1))};
                const float tilt_sin[2] = {std::sin(ring_angle * static_cast<float>(i)),
                                           std::sin(ring_angle * static_cast<float>(i + 1))};
                const float tilt_cos[2] = {std::cos(ring_angle * static_cast<float>(i)),
                                           std::cos(ring_angle * static_cast<float>(i + 1))};
                const auto vertex = [&](int ring, int slice) {
                    const float offset_x = tilt_sin[ring] * b0.x + ring_sin[slice] * tilt_cos[ring] * b1.x +
                                           ring_cos[slice] * tilt_cos[ring] * b2.x;
                    const float offset_y = tilt_sin[ring] * b0.y + ring_sin[slice] * tilt_cos[ring] * b1.y +
                                           ring_cos[slice] * tilt_cos[ring] * b2.y;
                    const float offset_z = tilt_sin[ring] * b0.z + ring_sin[slice] * tilt_cos[ring] * b1.z +
                                           ring_cos[slice] * tilt_cos[ring] * b2.z;
                    return std::make_pair(
                        Vector3{cap_center.x + offset_x * radius, cap_center.y + offset_y * radius,
                                cap_center.z + offset_z * radius},
                        v3_norm(Vector3{offset_x, offset_y, offset_z}));
                };
                auto [v1, n1] = vertex(0, 0);
                auto [v2, n2] = vertex(0, 1);
                auto [v3, n3] = vertex(1, 0);
                auto [v4, n4] = vertex(1, 1);
                if (cap == 0) {
                    actor_soup.triangle(v1, n1, v2, n2, v3, n3, color);
                    actor_soup.triangle(v2, n2, v4, n4, v3, n3, color);
                } else {
                    actor_soup.triangle(v1, n1, v3, n3, v2, n2, color);
                    actor_soup.triangle(v2, n2, v3, n3, v4, n4, color);
                }
            }
        }
        cap_center = start;
        b0 = v3_scale(b0, -1.0f);
    }
    if (sphere_case) return;
    for (int j = 0; j < slices; ++j) {
        const float sin_a = std::sin(slice_angle * static_cast<float>(j));
        const float cos_a = std::cos(slice_angle * static_cast<float>(j));
        const float sin_b = std::sin(slice_angle * static_cast<float>(j + 1));
        const float cos_b = std::cos(slice_angle * static_cast<float>(j + 1));
        const auto side = [&](float s, float c, Vector3 base) {
            return std::make_pair(Vector3{base.x + (s * b1.x + c * b2.x) * radius,
                                          base.y + (s * b1.y + c * b2.y) * radius,
                                          base.z + (s * b1.z + c * b2.z) * radius},
                                  v3_norm(Vector3{s * b1.x + c * b2.x, s * b1.y + c * b2.y, s * b1.z + c * b2.z}));
        };
        auto [v1, n1] = side(sin_a, cos_a, start);
        auto [v2, n2] = side(sin_b, cos_b, start);
        auto [v3, n3] = side(sin_a, cos_a, end);
        auto [v4, n4] = side(sin_b, cos_b, end);
        actor_soup.triangle(v1, n1, v3, n3, v2, n2, color);
        actor_soup.triangle(v2, n2, v3, n3, v4, n4, color);
    }
}

void soup_sphere(Vector3 center, float radius, int rings, int slices, Color color) {
    soup_capsule(center, center, radius, rings, slices, color);
}

// Tapered claw spikes: side quads plus small end caps, matching the old
// DrawCylinderEx calls at 3-27 mm radii.
void soup_claw(Vector3 start, Vector3 end, float start_radius, float end_radius, int slices, Color color) {
    if (slices < 3) slices = 3;
    Vector3 direction = v3_sub(end, start);
    if (direction.x == 0.0f && direction.y == 0.0f && direction.z == 0.0f) return;
    Vector3 b0 = v3_norm(direction);
    Vector3 b1 = v3_perpendicular(b0);
    Vector3 b2 = v3_norm(v3_cross(b1, b0));
    const float slice_angle = 6.28318530717958647692f / static_cast<float>(slices);
    for (int j = 0; j < slices; ++j) {
        const float sin_a = std::sin(slice_angle * static_cast<float>(j));
        const float cos_a = std::cos(slice_angle * static_cast<float>(j));
        const float sin_b = std::sin(slice_angle * static_cast<float>(j + 1));
        const float cos_b = std::cos(slice_angle * static_cast<float>(j + 1));
        const auto point = [&](float s, float c, Vector3 base, float r) {
            return Vector3{base.x + (s * b1.x + c * b2.x) * r, base.y + (s * b1.y + c * b2.y) * r,
                           base.z + (s * b1.z + c * b2.z) * r};
        };
        const auto normal = [&](float s, float c) {
            return v3_norm(Vector3{s * b1.x + c * b2.x, s * b1.y + c * b2.y, s * b1.z + c * b2.z});
        };
        const Vector3 v1 = point(sin_a, cos_a, start, start_radius);
        const Vector3 v2 = point(sin_b, cos_b, start, start_radius);
        const Vector3 v3 = point(sin_a, cos_a, end, end_radius);
        const Vector3 v4 = point(sin_b, cos_b, end, end_radius);
        const Vector3 n1 = normal(sin_a, cos_a);
        const Vector3 n2 = normal(sin_b, cos_b);
        actor_soup.triangle(v1, n1, v3, n1, v2, n2, color);
        actor_soup.triangle(v2, n2, v3, n1, v4, n2, color);
        // End cap fans so the spike tips are closed.
        actor_soup.triangle(v3, b0, v4, b0, end, b0, color);
    }
}

void draw_actor_capsule(const Vec3& root, float yaw, float bob, float x0, float y0, float z0,
                        float x1, float y1, float z1, float radius, Color color) {
    soup_capsule(actor_point(root, yaw, x0, y0, z0, bob),
                 actor_point(root, yaw, x1, y1, z1, bob), radius, 3, 5, color);
}

void draw_actor_sphere(const Vec3& root, float yaw, float bob, float x, float y, float z,
                       float radius, Color color) {
    soup_sphere(actor_point(root, yaw, x, y, z, bob), radius, 3, 5, color);
}

void draw_actor_claw(const Vec3& root, float yaw, float bob, float x0, float y0, float z0,
                     float x1, float y1, float z1, Color color) {
    soup_claw(actor_point(root, yaw, x0, y0, z0, bob),
             actor_point(root, yaw, x1, y1, z1, bob), 0.027f, 0.003f, 5, color);
}

// A compact, faceless creature assembled from low-sided capsules and spheres.
// All parts use the world shader, so flashlight, fog and PSX vertex snapping apply.
void draw_stalker_creature(const EnemyRenderState& enemy, float animation_time, bool lunge) {
    constexpr float kPi = 3.14159265358979323846f;
    const bool chasing = enemy.mode == EnemyMode::Chase;
    const bool searching = enemy.mode == EnemyMode::Search || enemy.mode == EnemyMode::Investigate;
    const float phase = enemy.gait_phase;
    const float idle_sway = std::sin(animation_time * (searching ? 2.4f : 1.15f));
    const float left_stride = enemy.moving ? std::sin(phase) : idle_sway * 0.035f;
    const float right_stride = enemy.moving ? -std::sin(phase) : -idle_sway * 0.035f;
    const float bob = enemy.moving ? 0.018f + std::fabs(std::sin(phase * 2.0f)) * (chasing ? 0.055f : 0.026f)
                                   : 0.012f * std::sin(animation_time * 2.0f);
    const float lean = lunge ? 0.26f : (chasing ? 0.16f : (searching ? 0.07f : 0.015f));
    const float scan = std::sin(animation_time * (enemy.mode == EnemyMode::Search ? 3.2f : 1.35f)) *
                       (enemy.mode == EnemyMode::Search ? 0.105f : (searching ? 0.06f : 0.025f));
    const float arm_drive = enemy.moving ? 1.0f : 0.22f;
    const float lunge_reach = lunge ? 0.20f : 0.0f;

    const Color hide{43, 51, 45, 255};
    const Color flesh{61, 71, 61, 255};
    const Color raised{78, 82, 70, 255};
    const Color tendon{54, 59, 52, 255};
    const Color socket{17, 20, 18, 255};
    const Color cut{76, 48, 42, 255};

    // Pelvis, rib cage and an unusually long neck make the silhouette readable at distance.
    draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, 0.0f, 0.62f, 0.0f,
                       0.0f, 0.91f, -lean * 0.38f, 0.205f, hide);
    draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, 0.0f, 0.82f, -lean * 0.30f,
                       0.0f, 1.34f, -lean, 0.225f, flesh);
    draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, -0.18f, 1.28f, -lean * 0.82f,
                       0.18f, 1.28f, -lean * 0.82f, 0.105f, raised);
    draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, 0.0f, 1.29f, -lean,
                       0.0f, 1.49f, -lean * 1.32f, 0.085f, tendon);

    const float head_x = scan;
    const float head_y = 1.63f + (chasing ? 0.015f : 0.0f);
    const float head_z = -0.035f - lean * 1.42f;
    draw_actor_sphere(enemy.pos, enemy.yaw_degrees, bob, head_x, head_y, head_z, 0.165f, flesh);
    draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, head_x, 1.54f, head_z - 0.085f,
                       head_x, 1.49f, head_z - 0.145f, 0.065f, hide);
    // Deep eye sockets and a narrow mouth; no bright eyes or human facial features.
    draw_actor_sphere(enemy.pos, enemy.yaw_degrees, bob, head_x - 0.058f, 1.655f, head_z - 0.142f,
                      0.027f, socket);
    draw_actor_sphere(enemy.pos, enemy.yaw_degrees, bob, head_x + 0.058f, 1.655f, head_z - 0.142f,
                      0.027f, socket);
    draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, head_x - 0.055f, 1.555f, head_z - 0.152f,
                       head_x + 0.055f, 1.555f, head_z - 0.152f, 0.014f, cut);

    // Low dorsal ridges break the outline without turning it into a spiky fantasy creature.
    for (int ridge = 0; ridge < 3; ++ridge) {
        const float y = 1.22f - static_cast<float>(ridge) * 0.16f;
        const float z = 0.15f + lean * 0.45f;
        draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, -0.055f, y, z,
                           0.0f, y + 0.10f, z + 0.09f, 0.045f, raised);
        draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, 0.055f, y, z,
                           0.0f, y + 0.10f, z + 0.09f, 0.045f, raised);
    }

    // Layered rib ridges and tendon seams give the silhouette a more deliberate,
    // irregular anatomy while keeping the same one-draw low-poly actor soup.
    for (int rib = 0; rib < 4; ++rib) {
        const float y = 1.18f - static_cast<float>(rib) * 0.13f;
        const float z = -0.155f - lean * 0.72f;
        const float spread = 0.17f - static_cast<float>(rib) * 0.012f;
        draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, -spread, y, z,
                           -0.025f, y - 0.045f, z - 0.045f, 0.028f, raised);
        draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, spread, y, z,
                           0.025f, y - 0.045f, z - 0.045f, 0.028f, raised);
    }
    draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, -0.13f, 0.91f, -0.16f,
                       0.13f, 0.91f, -0.16f, 0.025f, tendon);
    draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, -0.24f, 1.30f, -0.04f,
                       -0.18f, 1.18f, -0.13f, 0.045f, hide);
    draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, 0.24f, 1.30f, -0.04f,
                       0.18f, 1.18f, -0.13f, 0.045f, hide);

    // Long arms swing opposite the legs; the failed-state pose reaches forward.
    for (int side_index = 0; side_index < 2; ++side_index) {
        const float side = side_index == 0 ? -1.0f : 1.0f;
        const float swing = (side_index == 0 ? -left_stride : -right_stride) * arm_drive;
        const float shoulder_x = side * 0.255f;
        const float elbow_x = side * 0.345f;
        const float wrist_x = side * 0.405f;
        const float shoulder_z = -lean * 0.82f;
        const float elbow_z = shoulder_z - swing * 0.11f;
        const float wrist_z = shoulder_z - swing * (chasing ? 0.23f : 0.12f) - lunge_reach;
        const float wrist_y = 0.29f + (chasing ? std::max(0.0f, swing) * 0.07f : 0.0f) + (lunge ? 0.10f : 0.0f);
        draw_actor_sphere(enemy.pos, enemy.yaw_degrees, bob, shoulder_x, 1.26f, shoulder_z, 0.13f, raised);
        draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, shoulder_x, 1.24f, shoulder_z,
                           elbow_x, 0.79f, elbow_z, 0.105f, flesh);
        draw_actor_sphere(enemy.pos, enemy.yaw_degrees, bob, elbow_x, 0.79f, elbow_z, 0.082f, tendon);
        draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, elbow_x, 0.78f, elbow_z,
                           wrist_x, wrist_y, wrist_z, 0.075f, flesh);
        draw_actor_sphere(enemy.pos, enemy.yaw_degrees, bob, wrist_x, wrist_y, wrist_z, 0.073f, hide);
        for (int finger = -1; finger <= 1; ++finger) {
            const float spread = static_cast<float>(finger) * 0.045f;
            draw_actor_claw(enemy.pos, enemy.yaw_degrees, bob,
                            wrist_x + spread * 0.45f, wrist_y - 0.015f, wrist_z - 0.025f,
                            wrist_x + spread, wrist_y - 0.095f, wrist_z - 0.16f, tendon);
        }
    }

    // Bent legs alternate their stride; the chase cycle lifts the knees higher.
    for (int side_index = 0; side_index < 2; ++side_index) {
        const float side = side_index == 0 ? -1.0f : 1.0f;
        const float stride = side_index == 0 ? left_stride : right_stride;
        const float lift = enemy.moving ? std::max(0.0f, std::sin(phase + (side_index == 0 ? 0.0f : kPi))) *
                                              (chasing ? 0.13f : 0.055f)
                                        : 0.0f;
        const float hip_x = side * 0.13f;
        const float knee_x = side * 0.165f;
        const float ankle_x = side * 0.155f;
        const float knee_z = -stride * 0.13f;
        const float ankle_z = -stride * (chasing ? 0.28f : 0.19f);
        const float ankle_y = 0.105f + lift;
        draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, hip_x, 0.78f, 0.0f,
                           knee_x, 0.41f + lift * 0.25f, knee_z, 0.12f, flesh);
        draw_actor_sphere(enemy.pos, enemy.yaw_degrees, bob, knee_x, 0.41f + lift * 0.25f,
                          knee_z, 0.085f, raised);
        draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, knee_x, 0.41f + lift * 0.25f, knee_z,
                           ankle_x, ankle_y, ankle_z, 0.082f, tendon);
        draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, ankle_x, ankle_y, ankle_z,
                           ankle_x, 0.065f + lift, ankle_z - 0.16f, 0.065f, hide);
    }
}


void draw_crawler_creature(const EnemyRenderState& enemy, float animation_time, bool lunge) {
    constexpr float kPi = 3.14159265358979323846f;
    const bool chasing = enemy.mode == EnemyMode::Chase;
    const bool searching = enemy.mode == EnemyMode::Search || enemy.mode == EnemyMode::Investigate;
    // The simulation already scales gait phase by this archetype's stride length.
    const float phase = enemy.moving ? enemy.gait_phase :
                        animation_time * (searching ? 2.2f : 1.15f);
    const float body_bob = enemy.moving ? 0.012f + std::fabs(std::sin(phase * 2.0f)) * 0.022f
                                        : 0.009f * std::sin(animation_time * 2.0f);
    const float head_nod = std::sin(animation_time * (searching ? 3.0f : 1.4f)) * 0.035f;
    const Color hide{34, 41, 38, 255};
    const Color shell{52, 62, 54, 255};
    const Color raised{75, 79, 64, 255};
    const Color tendon{47, 53, 47, 255};
    const Color socket{13, 17, 16, 255};
    const Color cut{82, 49, 39, 255};

    draw_actor_capsule(enemy.pos, enemy.yaw_degrees, body_bob, 0.0f, 0.39f, 0.28f,
                       0.0f, 0.48f, -0.32f, 0.205f, shell);
    draw_actor_capsule(enemy.pos, enemy.yaw_degrees, body_bob, -0.18f, 0.48f, 0.08f,
                       0.18f, 0.48f, 0.08f, 0.12f, raised);
    draw_actor_capsule(enemy.pos, enemy.yaw_degrees, body_bob, 0.0f, 0.49f, -0.26f,
                       0.0f, 0.60f + head_nod, -0.52f - (lunge ? 0.12f : 0.0f), 0.115f, tendon);
    draw_actor_sphere(enemy.pos, enemy.yaw_degrees, body_bob, 0.0f, 0.65f + head_nod,
                      -0.58f - (lunge ? 0.12f : 0.0f), 0.145f, shell);
    draw_actor_sphere(enemy.pos, enemy.yaw_degrees, body_bob, -0.055f, 0.67f + head_nod,
                      -0.705f - (lunge ? 0.12f : 0.0f), 0.026f, socket);
    draw_actor_sphere(enemy.pos, enemy.yaw_degrees, body_bob, 0.055f, 0.67f + head_nod,
                      -0.705f - (lunge ? 0.12f : 0.0f), 0.026f, socket);
    draw_actor_capsule(enemy.pos, enemy.yaw_degrees, body_bob, -0.045f, 0.595f + head_nod, -0.70f,
                       0.045f, 0.595f + head_nod, -0.70f, 0.012f, cut);

    // A segmented carapace catches the lamp on raised ridges; dark gaps
    // between plates keep the crawler readable in silhouette.
    for (int segment = 0; segment < 4; ++segment) {
        const float z = -0.22f + static_cast<float>(segment) * 0.145f;
        const float y = 0.55f - static_cast<float>(segment) * 0.018f;
        for (int side = -1; side <= 1; side += 2) {
            const float x = static_cast<float>(side);
            draw_actor_capsule(enemy.pos, enemy.yaw_degrees, body_bob,
                               x * 0.12f, y, z, x * 0.24f, y + 0.055f, z + 0.035f,
                               0.042f, raised);
            draw_actor_capsule(enemy.pos, enemy.yaw_degrees, body_bob,
                               x * 0.22f, 0.34f, z, x * 0.30f, 0.29f, z + 0.055f,
                               0.028f, tendon);
        }
    }

    for (int leg = 0; leg < 4; ++leg) {
        const float side = (leg & 1) == 0 ? -1.0f : 1.0f;
        const bool front = leg < 2;
        const float leg_phase = phase + ((front == (side < 0.0f)) ? 0.0f : kPi);
        const float stride = enemy.moving ? std::sin(leg_phase) : 0.025f * std::sin(animation_time * 1.5f + leg);
        const float lift = enemy.moving ? std::max(0.0f, std::cos(leg_phase)) * (chasing ? 0.075f : 0.045f)
                                        : 0.0f;
        const float shoulder_x = side * 0.17f;
        const float elbow_x = side * 0.29f;
        const float paw_x = side * 0.365f;
        const float shoulder_z = front ? -0.22f : 0.23f;
        const float elbow_z = shoulder_z + stride * (front ? 0.16f : -0.16f);
        const float paw_z = shoulder_z + stride * (front ? 0.31f : -0.29f) -
                            (front ? (lunge ? 0.20f : 0.04f) : 0.0f);
        const float elbow_y = 0.26f + lift * 0.3f;
        const float paw_y = 0.075f + lift;
        draw_actor_sphere(enemy.pos, enemy.yaw_degrees, body_bob, shoulder_x, 0.45f,
                          shoulder_z, 0.115f, raised);
        draw_actor_capsule(enemy.pos, enemy.yaw_degrees, body_bob, shoulder_x, 0.43f, shoulder_z,
                           elbow_x, elbow_y, elbow_z, 0.085f, shell);
        draw_actor_sphere(enemy.pos, enemy.yaw_degrees, body_bob, elbow_x, elbow_y, elbow_z,
                          0.070f, tendon);
        draw_actor_capsule(enemy.pos, enemy.yaw_degrees, body_bob, elbow_x, elbow_y, elbow_z,
                           paw_x, paw_y, paw_z, 0.065f, shell);
        draw_actor_sphere(enemy.pos, enemy.yaw_degrees, body_bob, paw_x, paw_y, paw_z, 0.065f, hide);
        if (front) {
            for (int claw = -1; claw <= 1; ++claw) {
                const float spread = static_cast<float>(claw) * 0.035f;
                draw_actor_claw(enemy.pos, enemy.yaw_degrees, body_bob,
                                paw_x + spread, paw_y - 0.015f, paw_z - 0.025f,
                                paw_x + spread * 1.25f, paw_y - 0.035f, paw_z - 0.15f, tendon);
            }
        }
    }

    for (int spine = 0; spine < 4; ++spine) {
        const float z = -0.12f + static_cast<float>(spine) * 0.15f;
        draw_actor_capsule(enemy.pos, enemy.yaw_degrees, body_bob, -0.035f, 0.58f, z,
                           0.0f, 0.70f, z + 0.025f, 0.035f, raised);
        draw_actor_capsule(enemy.pos, enemy.yaw_degrees, body_bob, 0.035f, 0.58f, z,
                           0.0f, 0.70f, z + 0.025f, 0.035f, raised);
    }
    const float tail_sway = std::sin(animation_time * 2.8f) * 0.08f;
    draw_actor_capsule(enemy.pos, enemy.yaw_degrees, body_bob, 0.0f, 0.39f, 0.38f,
                       tail_sway, 0.30f, 0.70f, 0.055f, hide);
}

void draw_heavy_creature(const EnemyRenderState& enemy, float animation_time, bool lunge) {
    const bool chasing = enemy.mode == EnemyMode::Chase;
    const bool searching = enemy.mode == EnemyMode::Search || enemy.mode == EnemyMode::Investigate;
    // Use the distance-scaled gait phase directly so foot cadence matches traversal pace.
    const float phase = enemy.moving ? enemy.gait_phase :
                        animation_time * (searching ? 1.45f : 0.72f);
    const float stride = enemy.moving ? std::sin(phase) : 0.035f * std::sin(animation_time);
    const float bob = enemy.moving ? 0.025f + std::fabs(std::sin(phase * 2.0f)) * (chasing ? 0.075f : 0.045f)
                                   : 0.018f * std::sin(animation_time * 1.35f);
    const float sway = std::sin(phase * 0.5f + animation_time * 0.2f) * 0.055f;
    const float lean = lunge ? 0.34f : (chasing ? 0.22f : (searching ? 0.10f : 0.025f));
    const float reach = lunge ? 0.24f : (chasing ? 0.08f : 0.0f);
    const Color hide{39, 42, 38, 255};
    const Color flesh{57, 61, 52, 255};
    const Color raised{84, 78, 62, 255};
    const Color tendon{49, 52, 45, 255};
    const Color socket{12, 14, 13, 255};

    draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, 0.0f, 0.58f, 0.02f,
                       0.0f, 0.93f, -lean * 0.45f, 0.29f, hide);
    draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, -0.25f, 1.12f, -lean * 0.62f,
                       0.25f, 1.12f, -lean * 0.62f, 0.205f, raised);
    draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, 0.0f, 0.93f, -lean * 0.45f,
                       0.0f, 1.37f, -lean, 0.24f, flesh);
    draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, 0.0f, 1.32f, -lean,
                       0.0f, 1.48f, -lean * 1.5f, 0.125f, tendon);
    const float head_y = 1.56f + (chasing ? 0.02f : 0.0f);
    const float head_z = -0.02f - lean * 1.55f;
    draw_actor_sphere(enemy.pos, enemy.yaw_degrees, bob, sway * 0.35f, head_y, head_z,
                      0.17f, hide);
    draw_actor_sphere(enemy.pos, enemy.yaw_degrees, bob, sway * 0.35f - 0.06f, head_y + 0.01f,
                      head_z - 0.145f, 0.023f, socket);
    draw_actor_sphere(enemy.pos, enemy.yaw_degrees, bob, sway * 0.35f + 0.06f, head_y + 0.01f,
                      head_z - 0.145f, 0.023f, socket);

    // Deep stacked chest folds and shoulder plates break up the heavy's
    // broad front without using bright emissive or fantasy armour shapes.
    for (int rib = 0; rib < 3; ++rib) {
        const float y = 1.02f - static_cast<float>(rib) * 0.13f;
        const float width = 0.22f - static_cast<float>(rib) * 0.015f;
        const float z = -0.22f - lean * 0.70f;
        draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, -width, y, z,
                           0.0f, y - 0.035f, z - 0.035f, 0.045f, raised);
        draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, width, y, z,
                           0.0f, y - 0.035f, z - 0.035f, 0.045f, raised);
    }
    draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, -0.35f, 1.26f, -lean * 0.72f,
                       -0.22f, 1.38f, -lean * 0.9f, 0.08f, hide);
    draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, 0.35f, 1.26f, -lean * 0.72f,
                       0.22f, 1.38f, -lean * 0.9f, 0.08f, hide);

    for (int side_index = 0; side_index < 2; ++side_index) {
        const float side = side_index == 0 ? -1.0f : 1.0f;
        const float arm_swing = (side_index == 0 ? -stride : stride) * (enemy.moving ? 0.75f : 0.12f);
        const float shoulder_x = side * 0.34f;
        const float elbow_x = side * 0.39f;
        const float fist_x = side * 0.405f;
        const float shoulder_z = -lean * 0.75f;
        const float elbow_z = shoulder_z - arm_swing * 0.12f - reach * 0.25f;
        const float fist_z = shoulder_z - arm_swing * 0.24f - reach;
        const float fist_y = 0.47f + (lunge ? 0.13f : 0.0f);
        draw_actor_sphere(enemy.pos, enemy.yaw_degrees, bob, shoulder_x, 1.30f,
                          shoulder_z, 0.17f, raised);
        draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, shoulder_x, 1.27f, shoulder_z,
                           elbow_x, 0.79f, elbow_z, 0.15f, flesh);
        draw_actor_sphere(enemy.pos, enemy.yaw_degrees, bob, elbow_x, 0.79f, elbow_z,
                          0.13f, tendon);
        draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, elbow_x, 0.77f, elbow_z,
                           fist_x, fist_y, fist_z, 0.13f, flesh);
        draw_actor_sphere(enemy.pos, enemy.yaw_degrees, bob, fist_x, fist_y, fist_z,
                          0.14f, hide);
        for (int claw = -1; claw <= 1; ++claw) {
            const float spread = static_cast<float>(claw) * 0.055f;
            draw_actor_claw(enemy.pos, enemy.yaw_degrees, bob,
                            fist_x + spread * 0.4f, fist_y - 0.04f, fist_z - 0.04f,
                            fist_x + spread, fist_y - 0.12f, fist_z - 0.19f, tendon);
        }
    }

    for (int side_index = 0; side_index < 2; ++side_index) {
        const float side = side_index == 0 ? -1.0f : 1.0f;
        const float leg_phase = phase + (side_index == 0 ? 0.0f : 3.14159265358979323846f);
        const float lift = enemy.moving ? std::max(0.0f, std::sin(leg_phase)) * (chasing ? 0.105f : 0.065f)
                                        : 0.0f;
        const float hip_x = side * 0.19f;
        const float knee_x = side * (0.22f + sway * side);
        const float knee_z = -stride * 0.16f;
        const float ankle_z = -stride * 0.30f;
        draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, hip_x, 0.77f, 0.0f,
                           knee_x, 0.38f + lift * 0.25f, knee_z, 0.17f, flesh);
        draw_actor_sphere(enemy.pos, enemy.yaw_degrees, bob, knee_x, 0.38f + lift * 0.25f,
                          knee_z, 0.13f, raised);
        draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, knee_x, 0.38f + lift * 0.25f, knee_z,
                           hip_x, 0.12f + lift, ankle_z, 0.13f, tendon);
        draw_actor_capsule(enemy.pos, enemy.yaw_degrees, bob, hip_x, 0.12f + lift, ankle_z,
                           hip_x, 0.08f + lift, ankle_z - 0.19f, 0.12f, hide);
    }
}

void draw_enemy_creature(const EnemyRenderState& enemy, float animation_time, bool lunge) {
    switch (enemy.archetype) {
        case EnemyArchetype::Crawler:
            draw_crawler_creature(enemy, animation_time, lunge);
            break;
        case EnemyArchetype::Heavy:
            draw_heavy_creature(enemy, animation_time, lunge);
            break;
        case EnemyArchetype::Stalker:
        default:
            draw_stalker_creature(enemy, animation_time, lunge);
            break;
    }
}

// A small low-poly thrown bottle, oriented along its flight direction. Appended
// to the actor soup so fog, the flashlight and PSX snapping apply with one draw.
void draw_thrown_bottle(const ProjectileRenderState& projectile) {
    Vec3 dir = projectile.velocity;
    const float speed = vec3_length(dir);
    if (speed < 1e-4f) {
        dir = Vec3{0.0f, 1.0f, 0.0f};
    } else {
        dir = Vec3{dir.x / speed, dir.y / speed, dir.z / speed};
    }
    const Vec3& p = projectile.pos;
    const Color glass{58, 108, 82, 255};
    const Color glass_dark{38, 78, 58, 255};
    const Color cap{96, 96, 102, 255};
    // Body, shoulder taper and neck, laid out along the flight direction.
    const Vector3 body_a{p.x - dir.x * 0.10f, p.y - dir.y * 0.10f, p.z - dir.z * 0.10f};
    const Vector3 body_b{p.x + dir.x * 0.02f, p.y + dir.y * 0.02f, p.z + dir.z * 0.02f};
    const Vector3 neck_a{p.x + dir.x * 0.05f, p.y + dir.y * 0.05f, p.z + dir.z * 0.05f};
    const Vector3 neck_b{p.x + dir.x * 0.13f, p.y + dir.y * 0.13f, p.z + dir.z * 0.13f};
    soup_capsule(body_a, body_b, 0.045f, 3, 5, glass);
    soup_capsule(neck_a, neck_b, 0.022f, 3, 5, glass_dark);
    const Vector3 cap_pos{p.x + dir.x * 0.14f, p.y + dir.y * 0.14f, p.z + dir.z * 0.14f};
    soup_sphere(cap_pos, 0.026f, 3, 5, cap);
}

// Uploads the frame's actor soup as one world-shader draw call. Returns the
// number of triangles drawn.
int draw_actor_soup_mesh(WorldRenderer& renderer) {
    if (actor_soup.used == 0) return 0;
    Mesh& mesh = renderer.soup_mesh;
    const int count = static_cast<int>(actor_soup.used);
    const int bytes_pos = count * 3 * static_cast<int>(sizeof(float));
    const int bytes_col = count * 4;
    UpdateMeshBuffer(mesh, 0, actor_soup.positions.data(), bytes_pos, 0);
    UpdateMeshBuffer(mesh, 2, actor_soup.normals.data(), bytes_pos, 0);
    UpdateMeshBuffer(mesh, 3, actor_soup.colors.data(), bytes_col, 0);
    mesh.vertexCount = count;
    mesh.triangleCount = count / 3;
    MaterialMap maps[kMaterialMapCount] = {};
    maps[MATERIAL_MAP_DIFFUSE].color = WHITE;
    Material material{};
    material.shader = renderer.world_shader;
    material.maps = maps;
    DrawMesh(mesh, material, matrix_identity());
    return mesh.triangleCount;
}

// Conservative bounding-sphere test against the camera frustum and fog end.
bool sphere_visible(const float center[3], float radius, const Vec3& cam, const CameraBasis& basis,
                    float tan_half_y, float aspect, float fog_end) {
    const float px = center[0] - cam.x;
    const float py = center[1] - cam.y;
    const float pz = center[2] - cam.z;
    const float z = dot3(px, py, pz, basis.forward.x, basis.forward.y, basis.forward.z);
    if (z + radius < kNearPlane) return false;
    if (z - radius > kFarPlane) return false;
    if (z - radius > fog_end) return false;

    const float x = dot3(px, py, pz, basis.right.x, basis.right.y, basis.right.z);
    const float y = dot3(px, py, pz, basis.up.x, basis.up.y, basis.up.z);
    const float tan_x = tan_half_y * aspect;
    const float inv_x = 1.0f / std::sqrt(1.0f + tan_x * tan_x);
    if ((x + z * tan_x) * inv_x < -radius) return false;
    if ((-x + z * tan_x) * inv_x < -radius) return false;
    const float inv_y = 1.0f / std::sqrt(1.0f + tan_half_y * tan_half_y);
    if ((y + z * tan_half_y) * inv_y < -radius) return false;
    if ((-y + z * tan_half_y) * inv_y < -radius) return false;

    const float distance = std::sqrt(px * px + py * py + pz * pz);
    if (distance - radius > fog_end) return false;
    return true;
}

void unload_targets(WorldRenderer& renderer) {
    if (renderer.scene_target.texture.id != 0 || renderer.scene_target.id != 0) {
        UnloadRenderTexture(renderer.scene_target);
    }
    if (renderer.post_target.texture.id != 0 || renderer.post_target.id != 0) {
        UnloadRenderTexture(renderer.post_target);
    }
    renderer.scene_target = RenderTexture2D{};
    renderer.post_target = RenderTexture2D{};
}

bool create_targets(WorldRenderer& renderer, std::string& error) {
    unload_targets(renderer);
    renderer.scene_target =
        LoadRenderTextureEx(renderer.internal_w, renderer.internal_h, PIXELFORMAT_UNCOMPRESSED_R32G32B32A32);
    if (renderer.scene_target.id == 0 || renderer.scene_target.texture.id == 0 ||
        !rlFramebufferComplete(renderer.scene_target.id)) {
        error = "float scene render target is not supported by this OpenGL driver";
        unload_targets(renderer);
        return false;
    }
    renderer.post_target =
        LoadRenderTextureEx(renderer.internal_w, renderer.internal_h, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    if (renderer.post_target.id == 0 || renderer.post_target.texture.id == 0 ||
        !rlFramebufferComplete(renderer.post_target.id)) {
        error = "post render target could not be created";
        unload_targets(renderer);
        return false;
    }
    SetTextureFilter(renderer.scene_target.texture, TEXTURE_FILTER_POINT);
    SetTextureWrap(renderer.scene_target.texture, TEXTURE_WRAP_CLAMP);
    SetTextureFilter(renderer.post_target.texture, TEXTURE_FILTER_POINT);
    SetTextureWrap(renderer.post_target.texture, TEXTURE_WRAP_CLAMP);
    return true;
}

}  // namespace

bool renderer_init(WorldRenderer& renderer, int window_w, int window_h, const std::string& shaders_root,
                   std::string& error) {
    renderer = WorldRenderer{};
    error.clear();
    if (window_w <= 0 || window_h <= 0) {
        error = "window size must be positive";
        return false;
    }

    renderer.window_w = window_w;
    renderer.window_h = window_h;
    renderer.scale = std::max(1, window_h / 216);
    renderer.internal_w = window_w / renderer.scale;
    renderer.internal_h = window_h / renderer.scale;
    renderer.offset_x = (window_w - renderer.internal_w * renderer.scale) / 2;
    renderer.offset_y = (window_h - renderer.internal_h * renderer.scale) / 2;
    renderer.four_three_mode = false;
    if (renderer.internal_w <= 0 || renderer.internal_h <= 0) {
        error = "window is too small for an internal frame";
        return false;
    }

    if (!load_shader_pair(join_path(shaders_root, "world.vert"), join_path(shaders_root, "world.frag"),
                          renderer.world_shader, error) ||
        !load_shader_pair(join_path(shaders_root, "fullscreen.vert"), join_path(shaders_root, "post.frag"),
                          renderer.post_shader, error) ||
        !load_shader_pair(join_path(shaders_root, "fullscreen.vert"), join_path(shaders_root, "blit.frag"),
                          renderer.blit_shader, error)) {
        renderer_shutdown(renderer);
        return false;
    }

    renderer.loc_internal_size = GetShaderLocation(renderer.world_shader, "internalSize");
    renderer.loc_snap_amount = GetShaderLocation(renderer.world_shader, "snapAmount");
    renderer.loc_snap_coarseness = GetShaderLocation(renderer.world_shader, "snapCoarseness");
    renderer.loc_camera_pos = GetShaderLocation(renderer.world_shader, "cameraPos");
    renderer.loc_flashlight_dir = GetShaderLocation(renderer.world_shader, "flashlightDir");
    renderer.loc_flashlight_color = GetShaderLocation(renderer.world_shader, "flashlightColor");
    renderer.loc_flashlight_intensity = GetShaderLocation(renderer.world_shader, "flashlightIntensity");
    renderer.loc_flashlight_on = GetShaderLocation(renderer.world_shader, "flashlightOn");
    renderer.loc_flashlight_range = GetShaderLocation(renderer.world_shader, "flashlightRange");
    renderer.loc_flashlight_inner = GetShaderLocation(renderer.world_shader, "flashlightInnerCos");
    renderer.loc_flashlight_outer = GetShaderLocation(renderer.world_shader, "flashlightOuterCos");
    renderer.loc_fog_color = GetShaderLocation(renderer.world_shader, "fogColor");
    renderer.loc_fog_start = GetShaderLocation(renderer.world_shader, "fogStart");
    renderer.loc_fog_end = GetShaderLocation(renderer.world_shader, "fogEnd");
    renderer.loc_affine_amount = GetShaderLocation(renderer.world_shader, "affineAmount");
    renderer.loc_tint = GetShaderLocation(renderer.world_shader, "tint");

    renderer.post_loc_resolution = GetShaderLocation(renderer.post_shader, "resolution");
    renderer.post_loc_brightness = GetShaderLocation(renderer.post_shader, "brightness");
    renderer.post_loc_gamma = GetShaderLocation(renderer.post_shader, "gamma");
    renderer.post_loc_quantize = GetShaderLocation(renderer.post_shader, "quantizeAmount");
    renderer.post_loc_vignette = GetShaderLocation(renderer.post_shader, "vignetteAmount");
    renderer.post_loc_crt_amount = GetShaderLocation(renderer.post_shader, "crtAmount");
    renderer.post_loc_scare_flicker = GetShaderLocation(renderer.post_shader, "scareFlicker");

    if (!create_targets(renderer, error)) {
        renderer_shutdown(renderer);
        return false;
    }

    if (!upload_fullscreen_quad(renderer.quad, error)) {
        renderer_shutdown(renderer);
        return false;
    }
    renderer.quad_uploaded = true;

    // The actor soup: one dynamic mesh that replaces per-part Draw* calls.
    actor_soup.reserve_storage();
    renderer.soup_mesh = Mesh{};
    renderer.soup_mesh.vertexCount = static_cast<int>(kSoupVertices);
    renderer.soup_mesh.triangleCount = static_cast<int>(kSoupVertices) / 3;
    renderer.soup_mesh.vertices = actor_soup.positions.data();
    renderer.soup_mesh.normals = actor_soup.normals.data();
    renderer.soup_mesh.colors = actor_soup.colors.data();
    UploadMesh(&renderer.soup_mesh, true);
    if (renderer.soup_mesh.vaoId == 0 || renderer.soup_mesh.vboId == nullptr) {
        renderer.soup_mesh.vertices = nullptr;
        renderer.soup_mesh.normals = nullptr;
        renderer.soup_mesh.colors = nullptr;
        error = "GPU upload of the actor soup mesh failed";
        renderer_shutdown(renderer);
        return false;
    }
    renderer.soup_uploaded = true;
    return true;
}

bool renderer_resize(WorldRenderer& renderer, int window_w, int window_h, bool four_three_mode, int target_height,
                     std::string& error) {
    error.clear();
    if (window_w <= 0 || window_h <= 0) {
        error = "window size must be positive";
        return false;
    }
    int scale = 1;
    int internal_w = 0;
    int internal_h = 0;
    if (four_three_mode) {
        internal_w = 320;
        internal_h = 240;
        scale = std::max(1, std::min(window_w / internal_w, window_h / internal_h));
    } else {
        scale = std::max(1, window_h / std::max(1, target_height));
        internal_w = window_w / scale;
        internal_h = window_h / scale;
    }
    if (internal_w <= 0 || internal_h <= 0) {
        error = "window is too small for an internal frame";
        return false;
    }
    const bool same_targets = renderer.internal_w == internal_w && renderer.internal_h == internal_h &&
                              renderer.scene_target.id != 0 && renderer.post_target.id != 0;
    renderer.window_w = window_w;
    renderer.window_h = window_h;
    renderer.scale = scale;
    renderer.internal_w = internal_w;
    renderer.internal_h = internal_h;
    renderer.offset_x = (window_w - internal_w * scale) / 2;
    renderer.offset_y = (window_h - internal_h * scale) / 2;
    renderer.four_three_mode = four_three_mode;
    renderer.target_height = target_height;
    if (same_targets) return true;
    return create_targets(renderer, error);
}

void renderer_shutdown(WorldRenderer& renderer) {
    if (renderer.quad_uploaded) {
        UnloadMesh(renderer.quad);
    }
    renderer.quad = Mesh{};
    renderer.quad_uploaded = false;
    if (renderer.soup_uploaded) {
        // The mesh's CPU arrays are owned by the actor soup storage, so detach
        // them before UnloadMesh frees its GPU buffers.
        renderer.soup_mesh.vertices = nullptr;
        renderer.soup_mesh.normals = nullptr;
        renderer.soup_mesh.colors = nullptr;
        UnloadMesh(renderer.soup_mesh);
    }
    renderer.soup_mesh = Mesh{};
    renderer.soup_uploaded = false;

    unload_targets(renderer);
    unload_shader_safe(renderer.world_shader);
    unload_shader_safe(renderer.post_shader);
    unload_shader_safe(renderer.blit_shader);
}

bool renderer_draw(WorldRenderer& renderer, const GpuScene& scene, const RuntimeMap& map, const FrameCamera& camera,
                   const RenderSettings& settings, const Vec3* door_positions,
                   const std::vector<uint8_t>* pickup_taken, const DebugRenderState& debug, const UiFrame& ui,
                   const char* screenshot_path, FrameStats& stats, std::string& error) {
    stats = FrameStats{};
    error.clear();

    const CameraBasis basis = camera_basis(camera.yaw_degrees, camera.pitch_degrees);
    const float tan_half_y = std::tan(settings.fov_y_degrees * 0.5f * 3.14159265358979323846f / 180.0f);
    const float aspect = static_cast<float>(renderer.internal_w) / static_cast<float>(renderer.internal_h);

    Camera3D raylib_camera{};
    raylib_camera.position = Vector3{camera.pos.x, camera.pos.y, camera.pos.z};
    raylib_camera.target =
        Vector3{camera.pos.x + basis.forward.x, camera.pos.y + basis.forward.y, camera.pos.z + basis.forward.z};
    raylib_camera.up = Vector3{basis.up.x, basis.up.y, basis.up.z};
    raylib_camera.fovy = settings.fov_y_degrees;
    raylib_camera.projection = CAMERA_PERSPECTIVE;

    BeginDrawing();
    ClearBackground(BLACK);

    // ---- Scene pass into the float internal target ----
    BeginTextureMode(renderer.scene_target);
    ClearBackground(color_from_floats(map.fog_color));
    BeginMode3D(raylib_camera);
    rlDisableBackfaceCulling();
    rlEnableDepthTest();

    float internal_size[2] = {static_cast<float>(renderer.internal_w), static_cast<float>(renderer.internal_h)};
    float camera_pos[3] = {camera.pos.x, camera.pos.y, camera.pos.z};
    float flashlight_dir[3] = {basis.forward.x, basis.forward.y, basis.forward.z};
    float flashlight_color[3] = {settings.flashlight_color[0], settings.flashlight_color[1],
                                 settings.flashlight_color[2]};
    float flashlight_on = camera.flashlight ? 1.0f : 0.0f;
    float fog_color[3] = {map.fog_color[0], map.fog_color[1], map.fog_color[2]};
    float fog_start = map.fog_start;
    float fog_end = map.fog_end;
    float static_tint[3] = {1.0f, 1.0f, 1.0f};

    SetShaderValue(renderer.world_shader, renderer.loc_internal_size, internal_size, SHADER_UNIFORM_VEC2);
    SetShaderValue(renderer.world_shader, renderer.loc_snap_amount, &settings.vertex_snap_amount, SHADER_UNIFORM_FLOAT);
    SetShaderValue(renderer.world_shader, renderer.loc_snap_coarseness, &settings.vertex_snap_coarseness,
                   SHADER_UNIFORM_FLOAT);
    SetShaderValue(renderer.world_shader, renderer.loc_camera_pos, camera_pos, SHADER_UNIFORM_VEC3);
    SetShaderValue(renderer.world_shader, renderer.loc_flashlight_dir, flashlight_dir, SHADER_UNIFORM_VEC3);
    SetShaderValue(renderer.world_shader, renderer.loc_flashlight_color, flashlight_color, SHADER_UNIFORM_VEC3);
    SetShaderValue(renderer.world_shader, renderer.loc_flashlight_intensity, &settings.flashlight_intensity,
                   SHADER_UNIFORM_FLOAT);
    SetShaderValue(renderer.world_shader, renderer.loc_flashlight_on, &flashlight_on, SHADER_UNIFORM_FLOAT);
    SetShaderValue(renderer.world_shader, renderer.loc_flashlight_range, &settings.flashlight_range,
                   SHADER_UNIFORM_FLOAT);
    SetShaderValue(renderer.world_shader, renderer.loc_flashlight_inner, &settings.flashlight_inner_cos,
                   SHADER_UNIFORM_FLOAT);
    SetShaderValue(renderer.world_shader, renderer.loc_flashlight_outer, &settings.flashlight_outer_cos,
                   SHADER_UNIFORM_FLOAT);
    SetShaderValue(renderer.world_shader, renderer.loc_fog_color, fog_color, SHADER_UNIFORM_VEC3);
    SetShaderValue(renderer.world_shader, renderer.loc_fog_start, &fog_start, SHADER_UNIFORM_FLOAT);
    SetShaderValue(renderer.world_shader, renderer.loc_fog_end, &fog_end, SHADER_UNIFORM_FLOAT);
    SetShaderValue(renderer.world_shader, renderer.loc_affine_amount, &settings.affine_amount, SHADER_UNIFORM_FLOAT);
    SetShaderValue(renderer.world_shader, renderer.loc_tint, static_tint, SHADER_UNIFORM_VEC3);

    for (const GpuChunk& chunk : scene.chunks) {
        const float center[3] = {(chunk.bounds_min[0] + chunk.bounds_max[0]) * 0.5f,
                                 (chunk.bounds_min[1] + chunk.bounds_max[1]) * 0.5f,
                                 (chunk.bounds_min[2] + chunk.bounds_max[2]) * 0.5f};
        const float dx = chunk.bounds_max[0] - chunk.bounds_min[0];
        const float dy = chunk.bounds_max[1] - chunk.bounds_min[1];
        const float dz = chunk.bounds_max[2] - chunk.bounds_min[2];
        const float radius = 0.5f * std::sqrt(dx * dx + dy * dy + dz * dz);
        if (!sphere_visible(center, radius, camera.pos, basis, tan_half_y, aspect, map.fog_end)) {
            ++stats.chunks_culled;
            continue;
        }
        ++stats.chunks_drawn;
        for (const GpuPart& part : chunk.parts) {
            draw_indexed(renderer, scene.meshes[static_cast<std::size_t>(part.mesh_index)],
                         scene.textures[static_cast<std::size_t>(part.texture_index)].texture, matrix_identity(),
                         stats);
        }
    }

    for (std::size_t door_index = 0; door_index < scene.doors.size(); ++door_index) {
        const GpuDoor& door = scene.doors[door_index];
        float tint[3] = {door.tint[0], door.tint[1], door.tint[2]};
        SetShaderValue(renderer.world_shader, renderer.loc_tint, tint, SHADER_UNIFORM_VEC3);
        Vec3 position{door.closed_pos[0], door.closed_pos[1], door.closed_pos[2]};
        if (door_positions != nullptr) position = door_positions[door_index];
        const Matrix transform = matrix_translate(position.x, position.y, position.z);
        for (const GpuPart& part : door.parts) {
            draw_indexed(renderer, scene.meshes[static_cast<std::size_t>(part.mesh_index)],
                         scene.textures[static_cast<std::size_t>(part.texture_index)].texture, transform, stats);
        }
    }

    for (std::size_t i = 0; i < scene.drafts.size(); ++i) {
        const GpuDraftWall& draft = scene.drafts[i];
        if (draft.parts.empty()) continue;
        float progress = draft.drawn ? 1.0f : 0.0f;
        float height = 0.0f;
        if (debug.world != nullptr && i < debug.world->drafts.size()) {
            const DraftWallState& state = debug.world->drafts[i];
            progress = state.prev_progress +
                       (state.progress - state.prev_progress) * std::clamp(debug.interpolation_alpha, 0.0f, 1.0f);
            height = state.box.max[1] - state.box.min[1];
        }
        progress = std::clamp(progress, 0.0f, 1.0f);
        if (progress <= 0.0001f) continue;
        float draft_tint[3] = {draft.tint[0], draft.tint[1], draft.tint[2]};
        SetShaderValue(renderer.world_shader, renderer.loc_tint, draft_tint, SHADER_UNIFORM_VEC3);
        const Matrix transform = matrix_translate(0.0f, (progress - 1.0f) * height, 0.0f);
        for (const GpuPart& part : draft.parts) {
            draw_indexed(renderer, scene.meshes[static_cast<std::size_t>(part.mesh_index)],
                         scene.textures[static_cast<std::size_t>(part.texture_index)].texture,
                         transform, stats);
        }
    }

    for (std::size_t pickup_index = 0; pickup_index < scene.pickups.size(); ++pickup_index) {
        if (pickup_taken != nullptr && pickup_index < pickup_taken->size() &&
            (*pickup_taken)[pickup_index] != 0u && map.pickups[pickup_index].kind != "switch") {
            continue;
        }
        const GpuPickup& pickup = scene.pickups[pickup_index];
        SetShaderValue(renderer.world_shader, renderer.loc_tint, pickup.tint, SHADER_UNIFORM_VEC3);
        const Matrix transform = matrix_translate(pickup.pos[0], pickup.pos[1], pickup.pos[2]);
        for (const GpuPart& part : pickup.parts) {
            draw_indexed(renderer, scene.meshes[static_cast<std::size_t>(part.mesh_index)],
                         scene.textures[static_cast<std::size_t>(part.texture_index)].texture, transform, stats);
        }
    }

    // The creature and any in-flight bottles are appended into the actor soup
    // and drawn with a single world-shader DrawMesh instead of ~40 immediate
    // Draw* calls: fog, flashlight and vertex snapping still apply.
    actor_soup.clear();
    if (debug.enemy.active) draw_enemy_creature(debug.enemy, debug.animation_time, debug.enemy_lunge);
    for (std::size_t i = 0; i < std::min<std::size_t>(debug.additional_enemy_count, 7u); ++i) {
        if (debug.additional_enemies[i].active) {
            draw_enemy_creature(debug.additional_enemies[i], debug.animation_time, debug.enemy_lunge);
        }
    }
    if (!debug.projectiles.empty()) {
        for (const ProjectileRenderState& projectile : debug.projectiles) {
            draw_thrown_bottle(projectile);
        }
    }
    if (actor_soup.used > 0 && renderer.soup_uploaded) {
        const float creature_tint[3] = {1.0f, 1.0f, 1.0f};
        SetShaderValue(renderer.world_shader, renderer.loc_tint, creature_tint, SHADER_UNIFORM_VEC3);
        const int soup_triangles = draw_actor_soup_mesh(renderer);
        ++stats.draw_calls;
        stats.triangles += soup_triangles;
    }

    if ((debug.show_colliders || debug.show_draft_walls || debug.show_enemy_sensors) && debug.world != nullptr) {
        rlDisableDepthTest();
        // DrawMesh left the world shader bound; debug lines use raylib's default
        // unlit shader and the white default texture.
        rlSetShader(rlGetShaderIdDefault(), rlGetShaderLocsDefault());
        rlSetTexture(0);
        const Color static_color{80, 255, 120, 255};
        const Color door_color{255, 210, 70, 255};
        const Color player_color{90, 210, 255, 255};
        const Color draft_color{190, 130, 255, 255};
        const auto draw_enemy_sensors = [&](const EnemyRenderState& enemy) {
            if (!enemy.active) return;
            Color sensor_color{95, 155, 255, 235};
            if (enemy.mode == EnemyMode::Investigate) sensor_color = Color{255, 210, 85, 235};
            else if (enemy.mode == EnemyMode::Search) sensor_color = Color{255, 150, 70, 235};
            else if (enemy.mode == EnemyMode::Chase) sensor_color = Color{255, 65, 65, 245};
            const float yaw = enemy.yaw_degrees * (3.14159265358979323846f / 180.0f);
            const float half_angle = std::clamp(enemy.sight_half_angle_degrees, 1.0f, 89.0f) *
                                     (3.14159265358979323846f / 180.0f);
            const Vector3 origin{enemy.pos.x, enemy.pos.y + 1.35f, enemy.pos.z};
            constexpr int segments = 16;
            Vector3 previous{};
            for (int i = 0; i <= segments; ++i) {
                const float angle = yaw - half_angle + (2.0f * half_angle * static_cast<float>(i) /
                                                        static_cast<float>(segments));
                const Vector3 endpoint{origin.x + std::sin(angle) * enemy.sight_range,
                                       origin.y,
                                       origin.z - std::cos(angle) * enemy.sight_range};
                if (i > 0) DrawLine3D(previous, endpoint, sensor_color);
                if (i == 0 || i == segments || i == segments / 2) DrawLine3D(origin, endpoint, sensor_color);
                previous = endpoint;
            }
            if (enemy.target_active) {
                DrawLine3D(origin, Vector3{enemy.target.x, enemy.target.y + 0.15f, enemy.target.z},
                           Color{255, 230, 100, 255});
            }
            if (enemy.has_last_noise) {
                const Vector3 noise{enemy.last_noise_pos.x, enemy.last_noise_pos.y + 0.08f,
                                    enemy.last_noise_pos.z};
                constexpr float marker = 0.16f;
                DrawLine3D(Vector3{noise.x - marker, noise.y, noise.z},
                           Vector3{noise.x + marker, noise.y, noise.z}, Color{255, 135, 75, 255});
                DrawLine3D(Vector3{noise.x, noise.y, noise.z - marker},
                           Vector3{noise.x, noise.y, noise.z + marker}, Color{255, 135, 75, 255});
            }
        };
        if (debug.show_enemy_sensors) {
            draw_enemy_sensors(debug.enemy);
            for (std::size_t i = 0; i < std::min<std::size_t>(debug.additional_enemy_count, 7u); ++i) {
                draw_enemy_sensors(debug.additional_enemies[i]);
            }
        }
        if (debug.show_draft_walls) for (const DraftWallState& draft : debug.world->drafts) {
            draw_wire_aabb(draft.box, draft_color);
        }
        if (debug.show_colliders) for (const ColliderBox& box : debug.world->static_boxes) {
            draw_wire_aabb(box.bounds, static_color);
        }
        if (debug.show_colliders) for (std::size_t i = 0; i < debug.world->doors.size(); ++i) {
            const DoorState& door = debug.world->doors[i];
            Vec3 position{door.closed_pos[0], door.closed_pos[1], door.closed_pos[2]};
            if (door_positions != nullptr && i < scene.doors.size()) position = door_positions[i];
            Aabb box = door.local_box;
            box.min[0] += position.x; box.max[0] += position.x;
            box.min[1] += position.y; box.max[1] += position.y;
            box.min[2] += position.z; box.max[2] += position.z;
            draw_wire_aabb(box, door_color);
        }
        if (debug.show_colliders) {
        Aabb player_box;
        player_box.min[0] = debug.player_pos.x - debug.player_half_extent;
        player_box.max[0] = debug.player_pos.x + debug.player_half_extent;
        player_box.min[1] = debug.player_pos.y;
        player_box.max[1] = debug.player_pos.y + debug.player_height;
        player_box.min[2] = debug.player_pos.z - debug.player_half_extent;
        player_box.max[2] = debug.player_pos.z + debug.player_half_extent;
        draw_wire_aabb(player_box, player_color);
        }
        rlEnableDepthTest();
    }

    EndMode3D();
    EndTextureMode();

    // ---- Post pass at internal resolution, then menu/UI in the same target ----
    rlDisableDepthTest();
    rlDisableBackfaceCulling();
    BeginTextureMode(renderer.post_target);
    ClearBackground(BLACK);
    if (settings.post_enabled) {
        float resolution[2] = {static_cast<float>(renderer.internal_w), static_cast<float>(renderer.internal_h)};
        SetShaderValue(renderer.post_shader, renderer.post_loc_resolution, resolution, SHADER_UNIFORM_VEC2);
        SetShaderValue(renderer.post_shader, renderer.post_loc_brightness, &settings.brightness, SHADER_UNIFORM_FLOAT);
        SetShaderValue(renderer.post_shader, renderer.post_loc_gamma, &settings.gamma, SHADER_UNIFORM_FLOAT);
        SetShaderValue(renderer.post_shader, renderer.post_loc_quantize, &settings.quantize_amount,
                       SHADER_UNIFORM_FLOAT);
        SetShaderValue(renderer.post_shader, renderer.post_loc_vignette, &settings.vignette_amount,
                       SHADER_UNIFORM_FLOAT);
        SetShaderValue(renderer.post_shader, renderer.post_loc_crt_amount, &settings.crt_amount,
                       SHADER_UNIFORM_FLOAT);
        SetShaderValue(renderer.post_shader, renderer.post_loc_scare_flicker, &settings.scare_flicker,
                       SHADER_UNIFORM_FLOAT);
        draw_fullscreen(renderer, renderer.post_shader, renderer.scene_target.texture, stats);
    } else {
        // Raw preset: straight copy of the scene target, no post effects.
        draw_fullscreen(renderer, renderer.blit_shader, renderer.scene_target.texture, stats);
    }
    if (ui.hud.visible) {
        rlDisableDepthTest();
        rlSetTexture(0);
        rlSetShader(rlGetShaderIdDefault(), rlGetShaderLocsDefault());
        BeginBlendMode(BLEND_ALPHA);
        ui_draw_hud(map, ui.hud, renderer.internal_w, renderer.internal_h);
        EndBlendMode();
    }
    if (ui.failed.visible) {
        rlDisableDepthTest();
        rlSetTexture(0);
        rlSetShader(rlGetShaderIdDefault(), rlGetShaderLocsDefault());
        BeginBlendMode(BLEND_ALPHA);
        ui_draw_failed(map, ui.failed, renderer.internal_w, renderer.internal_h);
        EndBlendMode();
    }
    if (ui.note.visible) {
        rlDisableDepthTest();
        rlSetTexture(0);
        rlSetShader(rlGetShaderIdDefault(), rlGetShaderLocsDefault());
        BeginBlendMode(BLEND_ALPHA);
        ui_draw_note(map, ui.note, renderer.internal_w, renderer.internal_h);
        EndBlendMode();
    }
    if (ui.menu != nullptr && ui.settings != nullptr && ui.menu->page != MenuPage::Closed) {
        rlDisableDepthTest();
        rlSetTexture(0);
        rlSetShader(rlGetShaderIdDefault(), rlGetShaderLocsDefault());
        BeginBlendMode(BLEND_ALPHA);
        ui_draw_menu(map, *ui.menu, *ui.settings, renderer.internal_w, renderer.internal_h);
        EndBlendMode();
    }
    EndTextureMode();

    // ---- Integer nearest upscale to the window, black around the leftover edge ----
    rlDisableDepthTest();
    rlViewport(renderer.offset_x, renderer.offset_y, renderer.internal_w * renderer.scale,
               renderer.internal_h * renderer.scale);
    draw_fullscreen(renderer, renderer.blit_shader, renderer.post_target.texture, stats);
    rlViewport(0, 0, renderer.window_w, renderer.window_h);

    // ---- Debug overlay at window resolution, after the blit ----
    if (ui.overlay.visible) {
        rlDisableDepthTest();
        rlSetTexture(0);
        rlSetShader(rlGetShaderIdDefault(), rlGetShaderLocsDefault());
        BeginBlendMode(BLEND_ALPHA);
        ui_draw_overlay(map, ui.overlay, renderer.window_w, renderer.window_h);
        EndBlendMode();
    }
    if (ui.plan.visible) {
        rlDisableDepthTest();
        rlSetTexture(0);
        rlSetShader(rlGetShaderIdDefault(), rlGetShaderLocsDefault());
        BeginBlendMode(BLEND_ALPHA);
        ui_draw_plan(map, ui.plan, renderer.window_w, renderer.window_h);
        EndBlendMode();
    }

    bool saved = true;
    if (screenshot_path != nullptr) {
        rlDrawRenderBatchActive();
        Image image = LoadImageFromScreen();
        saved = IsImageValid(image) && ExportImage(image, screenshot_path);
        UnloadImage(image);
    }
    EndDrawing();
    if (!saved) {
        error = std::string("could not write ") + screenshot_path;
        return false;
    }
    return true;
}

}  // namespace sb
