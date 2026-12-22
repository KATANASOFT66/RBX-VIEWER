#include "roblox_file.h"
#include "scene.h"

#include <cstdio>
#include <map>

int wmain(int count, wchar_t** arguments) {
    if (count != 2) {
        std::fprintf(stderr, "Usage: RblmInspect.exe <model.rbxm | map.rbxl | model.rbxmx | map.rbxlx>\n");
        return 1;
    }
    const auto result = rblm::LoadFile(arguments[1]);
    if (!result.ok) {
        std::fprintf(stderr, "LOAD FAILED: %s\n", result.error.c_str());
        return 2;
    }
    const auto& document = result.document;
    const auto scene = rblm::BuildScene(document);
    std::map<std::string, std::size_t> classes;
    for (const auto& object : document.objects) ++classes[object.className];
    std::printf("LOAD OK: %s\nformat=%s instances=%zu classes=%zu roots=%zu\n",
        document.filePath.c_str(), document.format.c_str(), document.objects.size(), classes.size(), document.roots.size());
    std::printf("chunks=%zu property_chunks=%zu property_values=%zu zstd=%zu lz4=%zu unknown_properties=%zu warnings=%zu\n",
        document.stats.chunks, document.stats.propertyChunks, document.stats.propertyValues,
        document.stats.zstdChunks, document.stats.lz4Chunks, document.stats.unknownPropertyChunks, document.warnings.size());
    std::printf("scene_parts=%zu hidden=%zu mesh_proxies=%zu invalid_geometry=%zu workspace_only=%s\n",
        scene.parts.size(), scene.hiddenParts, scene.externalMeshCount, scene.invalidParts, scene.workspaceOnly ? "true" : "false");
    const auto& a = scene.bounds.minimum;
    const auto& b = scene.bounds.maximum;
    std::printf("world_bounds=(%.6g, %.6g, %.6g) .. (%.6g, %.6g, %.6g)\n", a.x, a.y, a.z, b.x, b.y, b.z);
    for (const auto& warning : document.warnings) std::printf("WARNING: %s\n", warning.c_str());
    for (const auto& part : scene.parts) {
        if (part.primitive == rblm::Primitive::MeshProxy) {
            const auto& object = document.objects[part.objectIndex];
            std::printf("MESH PROXY: %s | %s | texture=%s\n", object.name.c_str(), object.meshContent.c_str(), object.textureContent.c_str());
        }
    }
    return scene.invalidParts ? 3 : 0;
}
