#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace rblm {

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct Color {
    float r = 0.72f;
    float g = 0.72f;
    float b = 0.72f;
};

using Rotation = std::array<float, 9>;
inline constexpr Rotation IdentityRotation { 1, 0, 0, 0, 1, 0, 0, 0, 1 };

struct Property {
    std::string name;
    std::string type;
    std::string value;
    bool hasVector = false;
    bool isCFrame = false;
    Vec3 vector;
    Rotation rotation = IdentityRotation;
    bool hasColor = false;
    Color color;
    bool hasNumber = false;
    double number = 0.0;
};

struct Object {
    std::int32_t referent = -1;
    std::string className;
    std::string name;
    int parent = -1;
    std::vector<int> children;
    std::vector<Property> properties;

    bool hasPosition = false;
    Vec3 position;
    Rotation rotation = IdentityRotation;
    bool hasSize = false;
    Vec3 size { 4.0f, 1.0f, 4.0f };
    bool hasColor = false;
    Color color;
    float transparency = 0.0f;
    int shape = 1;
    std::string meshContent;
    std::string textureContent;
};

struct FileStats {
    std::size_t declaredInstances = 0;
    std::size_t declaredClasses = 0;
    std::size_t chunks = 0;
    std::size_t propertyChunks = 0;
    std::size_t propertyValues = 0;
    std::size_t zstdChunks = 0;
    std::size_t lz4Chunks = 0;
    std::size_t unknownPropertyChunks = 0;
};

struct OpaqueProperty {
    std::uint32_t classId = 0;
    std::string name;
    std::uint8_t type = 0;
    std::vector<std::uint8_t> bytes;
};

struct Document {
    std::string filePath;
    std::string format;
    std::vector<Object> objects;
    std::vector<int> roots;
    std::vector<std::string> warnings;
    std::vector<OpaqueProperty> opaqueProperties;
    FileStats stats;
};

struct LoadResult {
    bool ok = false;
    Document document;
    std::string error;
};

LoadResult LoadFile(const std::wstring& path);
LoadResult LoadBytes(const std::vector<std::uint8_t>& bytes, const std::string& label = "memory");

} // namespace rblm
