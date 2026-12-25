#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace sb {

struct CmeshVertex {
    float pos[3];
    float normal[3];
    float uv[2];
    unsigned char rgba[4];
};

struct CmeshData {
    std::vector<CmeshVertex> vertices;
    std::vector<std::uint16_t> indices;
};

// `.cmesh` version 1. All checks happen before anything reaches the GPU.
bool parse_cmesh_bytes(const unsigned char* data, std::size_t size, CmeshData& out, std::string& error);
bool load_cmesh(const std::string& path, CmeshData& out, std::string& error);
bool write_cmesh(const std::string& path, const CmeshData& data, std::string& error);

}  // namespace sb
