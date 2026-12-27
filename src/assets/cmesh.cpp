#include "assets/cmesh.h"

#include <cmath>
#include <cstring>
#include <fstream>
#include <vector>

namespace sb {
namespace {

constexpr std::uint32_t kVersion = 1;
constexpr std::size_t kHeaderSize = 16;
constexpr std::size_t kVertexSize = 36;
constexpr std::size_t kIndexSize = 2;
// Runtime meshes are cooked in small chunks. A 16 MiB ceiling is generous for
// authored maps while preventing corrupt headers/files from triggering huge allocations.
constexpr std::size_t kMaxCmeshBytes = 16u * 1024u * 1024u;

std::uint32_t read_u32(const unsigned char* p) {
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

float read_f32(const unsigned char* p) {
    const std::uint32_t bits = read_u32(p);
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

float read_finite_f32(const unsigned char* p, const char* what, std::string& error) {
    const float value = read_f32(p);
    if (!std::isfinite(value)) error = std::string("non-finite ") + what;
    return value;
}

void append_u32(std::vector<unsigned char>& out, std::uint32_t value) {
    out.push_back(static_cast<unsigned char>(value & 0xffu));
    out.push_back(static_cast<unsigned char>((value >> 8) & 0xffu));
    out.push_back(static_cast<unsigned char>((value >> 16) & 0xffu));
    out.push_back(static_cast<unsigned char>((value >> 24) & 0xffu));
}

void append_f32(std::vector<unsigned char>& out, float value) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    append_u32(out, bits);
}

bool validate_cmesh(const CmeshData& data, std::string& error) {
    if (data.vertices.empty() || data.vertices.size() > 65535u) {
        error = "vertex count must be 1..65535";
        return false;
    }
    if (data.indices.empty() || data.indices.size() % 3u != 0u) {
        error = "index count must be a positive multiple of 3";
        return false;
    }
    const std::size_t serialized_size = kHeaderSize + kVertexSize * data.vertices.size() +
                                        kIndexSize * data.indices.size();
    if (serialized_size > kMaxCmeshBytes) {
        error = "serialized .cmesh exceeds the 16 MiB safety limit";
        return false;
    }
    for (const CmeshVertex& vertex : data.vertices) {
        for (int axis = 0; axis < 3; ++axis) {
            if (!std::isfinite(vertex.pos[axis]) || !std::isfinite(vertex.normal[axis])) {
                error = "non-finite vertex position or normal";
                return false;
            }
        }
        for (int axis = 0; axis < 2; ++axis) {
            if (!std::isfinite(vertex.uv[axis])) {
                error = "non-finite vertex uv";
                return false;
            }
        }
    }
    for (std::uint16_t index : data.indices) {
        if (index >= data.vertices.size()) {
            error = "index out of range";
            return false;
        }
    }
    return true;
}

}  // namespace

bool parse_cmesh_bytes(const unsigned char* data, std::size_t size, CmeshData& out, std::string& error) {
    out = CmeshData{};
    error.clear();
    if (data == nullptr || size < kHeaderSize) {
        error = "truncated .cmesh header";
        return false;
    }
    if (size > kMaxCmeshBytes) {
        error = ".cmesh file exceeds the 16 MiB safety limit";
        return false;
    }
    if (std::memcmp(data, "CMES", 4) != 0) {
        error = "bad .cmesh magic";
        return false;
    }
    const std::uint32_t version = read_u32(data + 4);
    if (version != kVersion) {
        error = "unsupported .cmesh version " + std::to_string(version);
        return false;
    }
    const std::uint32_t vertex_count = read_u32(data + 8);
    const std::uint32_t index_count = read_u32(data + 12);
    if (vertex_count == 0u || vertex_count > 65535u) {
        error = "invalid .cmesh vertex count";
        return false;
    }
    if (index_count == 0u || index_count % 3u != 0u) {
        error = "invalid .cmesh index count";
        return false;
    }
    const std::uint64_t expected =
        static_cast<std::uint64_t>(kHeaderSize) + static_cast<std::uint64_t>(kVertexSize) * vertex_count +
        static_cast<std::uint64_t>(kIndexSize) * index_count;
    if (expected > kMaxCmeshBytes) {
        error = ".cmesh header exceeds the 16 MiB safety limit";
        return false;
    }
    if (expected != size) {
        error = "file size does not match header";
        return false;
    }

    CmeshData parsed;
    parsed.vertices.reserve(vertex_count);
    parsed.indices.reserve(index_count);
    const unsigned char* cursor = data + kHeaderSize;
    for (std::uint32_t i = 0; i < vertex_count; ++i) {
        CmeshVertex vertex{};
        for (int axis = 0; axis < 3; ++axis) {
            vertex.pos[axis] = read_finite_f32(cursor, "position", error);
            cursor += 4;
        }
        for (int axis = 0; axis < 3; ++axis) {
            vertex.normal[axis] = read_finite_f32(cursor, "normal", error);
            cursor += 4;
        }
        for (int axis = 0; axis < 2; ++axis) {
            vertex.uv[axis] = read_finite_f32(cursor, "uv", error);
            cursor += 4;
        }
        std::memcpy(vertex.rgba, cursor, 4);
        cursor += 4;
        if (!error.empty()) return false;
        parsed.vertices.push_back(vertex);
    }
    for (std::uint32_t i = 0; i < index_count; ++i) {
        const std::uint16_t index = static_cast<std::uint16_t>(cursor[0] | (cursor[1] << 8));
        cursor += 2;
        if (index >= vertex_count) {
            error = "index out of range";
            return false;
        }
        parsed.indices.push_back(index);
    }
    out = std::move(parsed);
    return true;
}

bool load_cmesh(const std::string& path, CmeshData& out, std::string& error) {
    out = CmeshData{};
    error.clear();
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        error = "could not open " + path;
        return false;
    }
    const std::streamoff length = file.tellg();
    if (length < 0) {
        error = "could not measure " + path;
        return false;
    }
    if (static_cast<std::uint64_t>(length) > kMaxCmeshBytes) {
        error = "file exceeds the 16 MiB .cmesh safety limit";
        return false;
    }
    file.seekg(0, std::ios::beg);
    std::vector<unsigned char> bytes(static_cast<std::size_t>(length));
    if (!bytes.empty()) file.read(reinterpret_cast<char*>(bytes.data()), length);
    if (!file) {
        error = "could not read " + path;
        return false;
    }
    return parse_cmesh_bytes(bytes.data(), bytes.size(), out, error);
}

bool write_cmesh(const std::string& path, const CmeshData& data, std::string& error) {
    error.clear();
    if (!validate_cmesh(data, error)) return false;
    std::vector<unsigned char> bytes;
    bytes.reserve(kHeaderSize + kVertexSize * data.vertices.size() + kIndexSize * data.indices.size());
    bytes.insert(bytes.end(), {'C', 'M', 'E', 'S'});
    append_u32(bytes, kVersion);
    append_u32(bytes, static_cast<std::uint32_t>(data.vertices.size()));
    append_u32(bytes, static_cast<std::uint32_t>(data.indices.size()));
    for (const CmeshVertex& vertex : data.vertices) {
        for (int axis = 0; axis < 3; ++axis) append_f32(bytes, vertex.pos[axis]);
        for (int axis = 0; axis < 3; ++axis) append_f32(bytes, vertex.normal[axis]);
        for (int axis = 0; axis < 2; ++axis) append_f32(bytes, vertex.uv[axis]);
        bytes.insert(bytes.end(), vertex.rgba, vertex.rgba + 4);
    }
    for (std::uint16_t index : data.indices) {
        bytes.push_back(static_cast<unsigned char>(index & 0xffu));
        bytes.push_back(static_cast<unsigned char>((index >> 8) & 0xffu));
    }
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        error = "could not create " + path;
        return false;
    }
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    file.close();
    if (!file) {
        error = "could not write " + path;
        return false;
    }
    return true;
}

}  // namespace sb
