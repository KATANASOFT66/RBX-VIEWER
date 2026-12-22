#include "scene.h"

#include <algorithm>
#include <cmath>

namespace rblm {

void Bounds::include(Vec3 point) {
    if (!valid) { minimum = maximum = point; valid = true; return; }
    minimum = { std::min(minimum.x, point.x), std::min(minimum.y, point.y), std::min(minimum.z, point.z) };
    maximum = { std::max(maximum.x, point.x), std::max(maximum.y, point.y), std::max(maximum.z, point.z) };
}

Vec3 Bounds::center() const {
    return { (minimum.x + maximum.x) * .5f, (minimum.y + maximum.y) * .5f, (minimum.z + maximum.z) * .5f };
}

Vec3 Bounds::extent() const {
    return { maximum.x - minimum.x, maximum.y - minimum.y, maximum.z - minimum.z };
}

Vec3 TransformPoint(const ScenePart& part, Vec3 local) {
    const auto& r = part.rotation;
    return { part.position.x + r[0]*local.x + r[1]*local.y + r[2]*local.z,
             part.position.y + r[3]*local.x + r[4]*local.y + r[5]*local.z,
             part.position.z + r[6]*local.x + r[7]*local.y + r[8]*local.z };
}

namespace {
bool isPartClass(const std::string& type) {
    return type == "Part" || type == "MeshPart" || type == "WedgePart" || type == "CornerWedgePart" ||
        type == "TrussPart" || type == "SpawnLocation" || type == "Seat" || type == "VehicleSeat" ||
        type == "UnionOperation" || type == "NegateOperation" || type == "PartOperation";
}

bool finite(Vec3 value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}
}

Scene BuildScene(const Document& document) {
    Scene scene;
    std::vector<bool> inWorld(document.objects.size(), true);
    int workspace = -1;
    for (std::size_t i = 0; i < document.objects.size(); ++i) {
        if (document.objects[i].className == "Workspace") { workspace = static_cast<int>(i); break; }
    }
    if (workspace >= 0) {
        scene.workspaceOnly = true;
        std::fill(inWorld.begin(), inWorld.end(), false);
        std::vector<int> todo { workspace };
        while (!todo.empty()) {
            const int index = todo.back(); todo.pop_back();
            if (inWorld[index]) continue;
            inWorld[index] = true;
            const auto& children = document.objects[index].children;
            todo.insert(todo.end(), children.begin(), children.end());
        }
    }
    for (std::size_t i = 0; i < document.objects.size(); ++i) {
        const auto& object = document.objects[i];
        if (!inWorld[i] || !isPartClass(object.className)) continue;
        if (!object.hasPosition || !finite(object.position) || !finite(object.size) ||
            !std::all_of(object.rotation.begin(), object.rotation.end(), [](float v) { return std::isfinite(v); })) {
            ++scene.invalidParts; continue;
        }
        ScenePart part;
        part.objectIndex = static_cast<int>(i);
        part.position = object.position;
        part.size = { std::max(.001f, std::abs(object.size.x)), std::max(.001f, std::abs(object.size.y)), std::max(.001f, std::abs(object.size.z)) };
        part.rotation = object.rotation;
        part.color = object.color;
        part.transparency = std::isfinite(object.transparency) ? std::clamp(object.transparency, 0.f, 1.f) : 0.f;
        if (object.shape == 0) part.primitive = Primitive::Sphere;
        if (object.shape == 2) part.primitive = Primitive::Cylinder;
        if (object.shape == 3 || object.className == "WedgePart") part.primitive = Primitive::Wedge;
        if (object.shape == 4 || object.className == "CornerWedgePart") part.primitive = Primitive::CornerWedge;
        if (object.className == "MeshPart" || object.className == "UnionOperation" || object.className == "NegateOperation") {
            part.primitive = Primitive::MeshProxy;
            ++scene.externalMeshCount;
        }
        for (int vertex = 0; vertex < 8; ++vertex) {
            const Vec3 corner { ((vertex & 1) ? .5f : -.5f) * part.size.x,
                ((vertex & 2) ? .5f : -.5f) * part.size.y, ((vertex & 4) ? .5f : -.5f) * part.size.z };
            part.bounds.include(TransformPoint(part, corner));
        }
        scene.bounds.include(part.bounds.minimum);
        scene.bounds.include(part.bounds.maximum);
        if (part.transparency >= .999f) ++scene.hiddenParts;
        // A huge baseplate should not push the actual model into a tiny dot on first open.
        if (object.name != "Baseplate" && part.transparency < .999f) {
            scene.contentBounds.include(part.bounds.minimum);
            scene.contentBounds.include(part.bounds.maximum);
        }
        scene.parts.push_back(part);
    }
    if (!scene.contentBounds.valid) scene.contentBounds = scene.bounds;
    return scene;
}

} // namespace rblm
