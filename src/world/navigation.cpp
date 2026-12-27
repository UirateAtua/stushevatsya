#include "world/navigation.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <queue>

namespace sb {
namespace {

constexpr std::size_t kMaxNavCells = 4u * 1024u * 1024u;

int cell_index(const NavGrid& nav, int cx, int cz) {
    return cz * nav.width + cx;
}

bool nearest_walkable_cell(const NavGrid& nav, Vec3 pos, int& out_cx, int& out_cz) {
    if (!std::isfinite(pos.x) || !std::isfinite(pos.z)) return false;
    int cx = 0;
    int cz = 0;
    if (nav.cell_of(pos, cx, cz) && nav.walkable_cell(cx, cz)) {
        out_cx = cx;
        out_cz = cz;
        return true;
    }
    // Search outward from the nearest grid edge when the requested point is
    // outside the navigation bounds. cell_of() deliberately returns sentinel
    // coordinates (-1 or width/height) rather than overflowing an int.
    cx = std::clamp(cx, 0, nav.width - 1);
    cz = std::clamp(cz, 0, nav.height - 1);
    const int max_radius = std::max(nav.width, nav.height);
    for (int radius = 1; radius <= max_radius; ++radius) {
        bool found = false;
        float best = std::numeric_limits<float>::infinity();
        int best_cx = 0;
        int best_cz = 0;
        for (int dz = -radius; dz <= radius; ++dz) {
            for (int dx = -radius; dx <= radius; ++dx) {
                if (std::max(std::abs(dx), std::abs(dz)) != radius) continue;
                const int tx = cx + dx;
                const int tz = cz + dz;
                if (!nav.walkable_cell(tx, tz)) continue;
                const Vec3 center = nav.cell_center(tx, tz);
                const float px = center.x - pos.x;
                const float pz = center.z - pos.z;
                const float distance = px * px + pz * pz;
                if (distance + 1e-6f < best) {
                    best = distance;
                    best_cx = tx;
                    best_cz = tz;
                    found = true;
                }
            }
        }
        if (found) {
            out_cx = best_cx;
            out_cz = best_cz;
            return true;
        }
    }
    return false;
}

float heuristic(int ax, int az, int bx, int bz) {
    const float dx = static_cast<float>(std::abs(ax - bx));
    const float dz = static_cast<float>(std::abs(az - bz));
    // Octile distance for 8-neighbour movement.
    return (dx + dz) + (1.41421356f - 2.0f) * std::min(dx, dz);
}

struct OpenNode {
    float f = 0.0f;
    int index = 0;
};

struct OpenCompare {
    bool operator()(const OpenNode& a, const OpenNode& b) const {
        if (a.f != b.f) return a.f > b.f;
        return a.index > b.index;
    }
};

}  // namespace

bool NavGrid::in_bounds(int cx, int cz) const {
    return cx >= 0 && cz >= 0 && cx < width && cz < height;
}

bool NavGrid::cell_of(Vec3 pos, int& cx, int& cz) const {
    if (!(cell_size > 0.0f) || width <= 0 || height <= 0) return false;
    if (!std::isfinite(pos.x) || !std::isfinite(pos.z)) {
        cx = -1;
        cz = -1;
        return false;
    }
    const double x = std::floor((static_cast<double>(pos.x) - origin_x) / cell_size);
    const double z = std::floor((static_cast<double>(pos.z) - origin_z) / cell_size);
    cx = x < 0.0 ? -1 : (x >= width ? width : static_cast<int>(x));
    cz = z < 0.0 ? -1 : (z >= height ? height : static_cast<int>(z));
    return in_bounds(cx, cz);
}

Vec3 NavGrid::cell_center(int cx, int cz) const {
    return Vec3{origin_x + (static_cast<float>(cx) + 0.5f) * cell_size, 0.0f,
                origin_z + (static_cast<float>(cz) + 0.5f) * cell_size};
}

bool NavGrid::walkable_cell(int cx, int cz) const {
    if (!in_bounds(cx, cz)) return false;
    const std::size_t index = static_cast<std::size_t>(cell_index(*this, cx, cz));
    return index < walkable.size() && walkable[index] != 0u;
}

void nav_build(NavGrid& nav, const std::vector<NavObstacle>& obstacles, float agent_half_extent) {
    nav = NavGrid{};
    nav.cell_size = kNavCellSize;
    if (obstacles.empty()) return;

    float min_x = std::numeric_limits<float>::infinity();
    float min_z = std::numeric_limits<float>::infinity();
    float max_x = -std::numeric_limits<float>::infinity();
    float max_z = -std::numeric_limits<float>::infinity();
    for (const NavObstacle& box : obstacles) {
        min_x = std::min(min_x, box.min_x);
        min_z = std::min(min_z, box.min_z);
        max_x = std::max(max_x, box.max_x);
        max_z = std::max(max_z, box.max_z);
    }
    if (!std::isfinite(min_x) || !std::isfinite(min_z) || !std::isfinite(max_x) || !std::isfinite(max_z)) {
        return;
    }
    // One cell of padding on every side.
    nav.origin_x = std::floor((min_x - nav.cell_size) / nav.cell_size) * nav.cell_size;
    nav.origin_z = std::floor((min_z - nav.cell_size) / nav.cell_size) * nav.cell_size;
    const float span_x = (max_x + nav.cell_size) - nav.origin_x;
    const float span_z = (max_z + nav.cell_size) - nav.origin_z;
    if (!(span_x > 0.0f) || !(span_z > 0.0f)) return;
    if (span_x > 4096.0f || span_z > 4096.0f) return;
    nav.width = static_cast<int>(std::ceil(span_x / nav.cell_size));
    nav.height = static_cast<int>(std::ceil(span_z / nav.cell_size));
    if (nav.width <= 0 || nav.height <= 0) return;
    const std::size_t cell_count = static_cast<std::size_t>(nav.width) * static_cast<std::size_t>(nav.height);
    if (cell_count > kMaxNavCells) {
        nav = NavGrid{};
        return;
    }
    nav.walkable.assign(cell_count, 1u);

    // Rasterize each obstacle's agent-expanded AABB directly into the cells
    // whose centres overlap it. This is O(sum of covered obstacle cells), not
    // O(grid cells * obstacle count), and preserves the strict-overlap rule.
    const double cell_size = static_cast<double>(nav.cell_size);
    const auto first_center_strictly_greater = [&](double edge, float origin) {
        const double relative = (edge - static_cast<double>(origin)) / cell_size - 0.5;
        return static_cast<int>(std::floor(relative)) + 1;
    };
    const auto first_center_greater_equal = [&](double edge, float origin) {
        const double relative = (edge - static_cast<double>(origin)) / cell_size - 0.5;
        return static_cast<int>(std::ceil(relative));
    };
    for (const NavObstacle& box : obstacles) {
        const int x0 = std::clamp(first_center_strictly_greater(
                                      static_cast<double>(box.min_x) - agent_half_extent, nav.origin_x),
                                  0, nav.width);
        const int x1 = std::clamp(first_center_greater_equal(
                                      static_cast<double>(box.max_x) + agent_half_extent, nav.origin_x),
                                  0, nav.width);
        const int z0 = std::clamp(first_center_strictly_greater(
                                      static_cast<double>(box.min_z) - agent_half_extent, nav.origin_z),
                                  0, nav.height);
        const int z1 = std::clamp(first_center_greater_equal(
                                      static_cast<double>(box.max_z) + agent_half_extent, nav.origin_z),
                                  0, nav.height);
        for (int cz = z0; cz < z1; ++cz) {
            const std::size_t row = static_cast<std::size_t>(cz) * static_cast<std::size_t>(nav.width);
            for (int cx = x0; cx < x1; ++cx) {
                nav.walkable[row + static_cast<std::size_t>(cx)] = 0u;
            }
        }
    }
}

bool nav_find_path(const NavGrid& nav, Vec3 start, Vec3 goal, std::vector<Vec3>& out_path) {
    out_path.clear();
    if (nav.width <= 0 || nav.height <= 0 || nav.walkable.empty()) return false;
    int sx = 0;
    int sz = 0;
    int gx = 0;
    int gz = 0;
    if (!nearest_walkable_cell(nav, start, sx, sz)) return false;
    if (!nearest_walkable_cell(nav, goal, gx, gz)) return false;

    const int total = nav.width * nav.height;
    const int start_index = cell_index(nav, sx, sz);
    const int goal_index = cell_index(nav, gx, gz);
    if (start_index == goal_index) {
        out_path.push_back(nav.cell_center(sx, sz));
        return true;
    }

    std::vector<float> g_score(static_cast<std::size_t>(total), std::numeric_limits<float>::infinity());
    std::vector<int> came_from(static_cast<std::size_t>(total), -1);
    std::vector<uint8_t> closed(static_cast<std::size_t>(total), 0u);
    std::priority_queue<OpenNode, std::vector<OpenNode>, OpenCompare> open;
    g_score[static_cast<std::size_t>(start_index)] = 0.0f;
    open.push(OpenNode{heuristic(sx, sz, gx, gz), start_index});

    static const int kDx[8] = {1, -1, 0, 0, 1, 1, -1, -1};
    static const int kDz[8] = {0, 0, 1, -1, 1, -1, 1, -1};
    static const float kCost[8] = {1.0f, 1.0f, 1.0f, 1.0f, 1.41421356f, 1.41421356f, 1.41421356f, 1.41421356f};

    bool found = false;
    while (!open.empty()) {
        const OpenNode node = open.top();
        open.pop();
        if (closed[static_cast<std::size_t>(node.index)] != 0u) continue;
        closed[static_cast<std::size_t>(node.index)] = 1u;
        if (node.index == goal_index) {
            found = true;
            break;
        }
        const int cx = node.index % nav.width;
        const int cz = node.index / nav.width;
        for (int n = 0; n < 8; ++n) {
            const int nx = cx + kDx[n];
            const int nz = cz + kDz[n];
            if (!nav.walkable_cell(nx, nz)) continue;
            // No cutting across the corner of a blocked cell.
            if (n >= 4 && (!nav.walkable_cell(cx + kDx[n], cz) || !nav.walkable_cell(cx, cz + kDz[n]))) continue;
            const int neighbor = cell_index(nav, nx, nz);
            if (closed[static_cast<std::size_t>(neighbor)] != 0u) continue;
            const float tentative = g_score[static_cast<std::size_t>(node.index)] + kCost[n];
            if (tentative + 1e-6f >= g_score[static_cast<std::size_t>(neighbor)]) continue;
            g_score[static_cast<std::size_t>(neighbor)] = tentative;
            came_from[static_cast<std::size_t>(neighbor)] = node.index;
            open.push(OpenNode{tentative + heuristic(nx, nz, gx, gz), neighbor});
        }
    }
    if (!found) return false;

    std::vector<int> cells;
    for (int index = goal_index; index >= 0; index = came_from[static_cast<std::size_t>(index)]) {
        cells.push_back(index);
        if (index == start_index) break;
    }
    if (cells.empty() || cells.back() != start_index) return false;
    std::reverse(cells.begin(), cells.end());

    // Return only forward waypoints. Including the start cell center makes a
    // moving agent walk back toward that center after every chase replan.
    // Keep each subsequent cell center to avoid smoothing through corners.
    out_path.reserve(cells.size() - 1);
    for (std::size_t i = 1; i < cells.size(); ++i) {
        const int index = cells[i];
        out_path.push_back(nav.cell_center(index % nav.width, index / nav.width));
    }
    return true;
}

}  // namespace sb
