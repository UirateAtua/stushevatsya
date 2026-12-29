#include "assets/gpu_scene.h"

#include <cstring>
#include <utility>

#include "assets/cmesh.h"
#include "raylib.h"

namespace sb {
namespace {

std::string join_asset(const std::string& root, const std::string& relative) {
    if (root.empty()) return relative;
    if (root.back() == '/') return root + relative;
    return root + "/" + relative;
}

bool upload_mesh(const CmeshData& data, Mesh& mesh, std::string& error) {
    mesh = Mesh{};
    mesh.vertexCount = static_cast<int>(data.vertices.size());
    mesh.triangleCount = static_cast<int>(data.indices.size() / 3u);

    mesh.vertices = static_cast<float*>(MemAlloc(static_cast<unsigned int>(data.vertices.size() * 3u * sizeof(float))));
    mesh.normals = static_cast<float*>(MemAlloc(static_cast<unsigned int>(data.vertices.size() * 3u * sizeof(float))));
    mesh.texcoords = static_cast<float*>(MemAlloc(static_cast<unsigned int>(data.vertices.size() * 2u * sizeof(float))));
    mesh.colors = static_cast<unsigned char*>(MemAlloc(static_cast<unsigned int>(data.vertices.size() * 4u)));
    mesh.indices = static_cast<unsigned short*>(MemAlloc(static_cast<unsigned int>(data.indices.size() * sizeof(unsigned short))));
    if (mesh.vertices == nullptr || mesh.normals == nullptr || mesh.texcoords == nullptr ||
        mesh.colors == nullptr || mesh.indices == nullptr) {
        MemFree(mesh.vertices);
        MemFree(mesh.normals);
        MemFree(mesh.texcoords);
        MemFree(mesh.colors);
        MemFree(mesh.indices);
        mesh = Mesh{};
        error = "out of memory while preparing mesh";
        return false;
    }

    for (std::size_t i = 0; i < data.vertices.size(); ++i) {
        const CmeshVertex& vertex = data.vertices[i];
        std::memcpy(mesh.vertices + i * 3u, vertex.pos, 3u * sizeof(float));
        std::memcpy(mesh.normals + i * 3u, vertex.normal, 3u * sizeof(float));
        std::memcpy(mesh.texcoords + i * 2u, vertex.uv, 2u * sizeof(float));
        std::memcpy(mesh.colors + i * 4u, vertex.rgba, 4u);
    }
    std::memcpy(mesh.indices, data.indices.data(), data.indices.size() * sizeof(unsigned short));

    UploadMesh(&mesh, false);
    if (mesh.vaoId == 0 || mesh.vboId == nullptr) {
        // UploadMesh failed; the CPU arrays are still ours to free.
        MemFree(mesh.vertices);
        MemFree(mesh.normals);
        MemFree(mesh.texcoords);
        MemFree(mesh.colors);
        MemFree(mesh.indices);
        MemFree(mesh.vboId);
        mesh = Mesh{};
        error = "GPU mesh upload failed";
        return false;
    }
    return true;
}

bool load_texture(const std::string& full_path, const std::string& relative, Texture2D& texture, std::string& error) {
    Image image = LoadImage(full_path.c_str());
    if (!IsImageValid(image)) {
        error = "could not load texture " + relative;
        return false;
    }
    if (image.width != 64 || image.height != 64) {
        error = "texture " + relative + " must be 64x64, got " + std::to_string(image.width) + "x" +
                std::to_string(image.height);
        UnloadImage(image);
        return false;
    }
    if (image.format != PIXELFORMAT_UNCOMPRESSED_R8G8B8A8) ImageFormat(&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    texture = LoadTextureFromImage(image);
    UnloadImage(image);
    if (texture.id == 0) {
        error = "could not upload texture " + relative;
        return false;
    }
    SetTextureFilter(texture, TEXTURE_FILTER_POINT);
    SetTextureWrap(texture, TEXTURE_WRAP_REPEAT);
    return true;
}

int ensure_texture(const std::string& relative, const std::string& assets_root, GpuScene& scene, std::string& error) {
    for (std::size_t i = 0; i < scene.textures.size(); ++i) {
        if (scene.textures[i].path == relative) return static_cast<int>(i);
    }
    GpuTexture entry;
    entry.path = relative;
    if (!load_texture(join_asset(assets_root, relative), relative, entry.texture, error)) return -1;
    scene.textures.push_back(std::move(entry));
    return static_cast<int>(scene.textures.size() - 1);
}

bool load_part(const MapPart& part, const std::string& assets_root, GpuScene& scene, GpuPart& out, std::string& error) {
    out = GpuPart{};
    out.texture_index = ensure_texture(part.texture, assets_root, scene, error);
    if (out.texture_index < 0) return false;

    CmeshData data;
    const std::string mesh_path = join_asset(assets_root, part.mesh);
    if (!load_cmesh(mesh_path, data, error)) {
        error = part.mesh + ": " + error;
        return false;
    }
    Mesh mesh{};
    if (!upload_mesh(data, mesh, error)) {
        error = part.mesh + ": " + error;
        return false;
    }
    out.mesh_index = static_cast<int>(scene.meshes.size());
    scene.triangle_count += mesh.triangleCount;
    scene.meshes.push_back(mesh);
    return true;
}

}  // namespace

bool gpu_scene_load(const RuntimeMap& map, const std::string& assets_root, GpuScene& out, std::string& error) {
    out = GpuScene{};
    error.clear();
    out.chunks.reserve(map.chunks.size());
    out.doors.reserve(map.doors.size());
    out.drafts.reserve(map.draft_walls.size());
    out.pickups.reserve(map.pickups.size());

    for (const MapChunk& source : map.chunks) {
        GpuChunk chunk;
        chunk.id = source.id;
        std::memcpy(chunk.bounds_min, source.bounds_min, sizeof(chunk.bounds_min));
        std::memcpy(chunk.bounds_max, source.bounds_max, sizeof(chunk.bounds_max));
        chunk.parts.reserve(source.parts.size());
        for (const MapPart& part : source.parts) {
            GpuPart gpu_part;
            if (!load_part(part, assets_root, out, gpu_part, error)) {
                gpu_scene_unload(out);
                return false;
            }
            chunk.parts.push_back(gpu_part);
        }
        out.chunks.push_back(std::move(chunk));
    }

    for (const MapDoor& source : map.doors) {
        GpuDoor door;
        door.id = source.id;
        std::memcpy(door.closed_pos, source.closed_pos, sizeof(door.closed_pos));
        std::memcpy(door.tint, source.tint, sizeof(door.tint));
        door.parts.reserve(source.parts.size());
        for (const MapPart& part : source.parts) {
            GpuPart gpu_part;
            if (!load_part(part, assets_root, out, gpu_part, error)) {
                gpu_scene_unload(out);
                return false;
            }
            door.parts.push_back(gpu_part);
        }
        out.doors.push_back(std::move(door));
    }

    for (const MapDraftWall& source : map.draft_walls) {
        GpuDraftWall draft;
        draft.id = source.id;
        draft.drawn = source.drawn;
        std::memcpy(draft.tint, source.tint, sizeof(draft.tint));
        draft.parts.reserve(source.parts.size());
        for (const MapPart& part : source.parts) {
            GpuPart gpu_part;
            if (!load_part(part, assets_root, out, gpu_part, error)) {
                gpu_scene_unload(out);
                return false;
            }
            draft.parts.push_back(gpu_part);
        }
        out.drafts.push_back(std::move(draft));
    }

    for (const MapPickup& source : map.pickups) {
        GpuPickup pickup;
        pickup.id = source.id;
        std::memcpy(pickup.pos, source.pos, sizeof(pickup.pos));
        std::memcpy(pickup.tint, source.tint, sizeof(pickup.tint));
        pickup.parts.reserve(source.parts.size());
        for (const MapPart& part : source.parts) {
            GpuPart gpu_part;
            if (!load_part(part, assets_root, out, gpu_part, error)) {
                gpu_scene_unload(out);
                return false;
            }
            pickup.parts.push_back(gpu_part);
        }
        out.pickups.push_back(std::move(pickup));
    }
    return true;
}

void gpu_scene_unload(GpuScene& scene) {
    for (Mesh& mesh : scene.meshes) UnloadMesh(mesh);
    for (GpuTexture& texture : scene.textures) {
        if (texture.texture.id > 0) UnloadTexture(texture.texture);
    }
    scene = GpuScene{};
}

}  // namespace sb
