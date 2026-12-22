#pragma once

#include "roblox_file.h"

namespace rblm {

enum class Primitive { Box, Sphere, Cylinder, Wedge, CornerWedge, MeshProxy };

struct Bounds {
    Vec3 minimum;
    Vec3 maximum;
    bool valid = false;
    void include(Vec3 point);
    Vec3 center() const;
    Vec3 extent() const;
};

struct ScenePart {
    int objectIndex = -1;
    Vec3 position;
    Vec3 size;
    Rotation rotation = IdentityRotation;
    Color color;
    float transparency = 0;
    Primitive primitive = Primitive::Box;
    Bounds bounds;
};

struct Scene {
    std::vector<ScenePart> parts;
    Bounds bounds;
    Bounds contentBounds;
    std::size_t externalMeshCount = 0;
    std::size_t hiddenParts = 0;
    std::size_t invalidParts = 0;
    bool workspaceOnly = false;
};

Vec3 TransformPoint(const ScenePart& part, Vec3 local);
Scene BuildScene(const Document& document);

} // namespace rblm
