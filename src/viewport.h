#pragma once

#include "scene.h"
#include <windows.h>
#include <string>
#include <vector>

namespace rblm {

class Viewport {
public:
    ~Viewport();
    bool create(HWND parent, HINSTANCE instance);
    HWND window() const { return window_; }
    const Scene& scene() const { return scene_; }
    const std::string& graphicsDevice() const { return graphicsDevice_; }
    void setDocument(const Document& document);
    void setOverlay(std::string text, bool error = false);
    void fit();
    void toggleTop();
    void toggleWireframe();
    void toggleGrid();
    bool savedCamera();
    bool topView() const { return top_; }
    bool wireframe() const { return wireframe_; }
    bool grid() const { return grid_; }
    void paint();
    bool saveImage(const std::wstring& path);
    std::size_t renderedParts() const { return renderedParts_; }
    void release();

private:
    static LRESULT CALLBACK windowProc(HWND, UINT, WPARAM, LPARAM);
    bool initialize();
    void draw();
    void buildLists();
    void drawPart(const ScenePart& part) const;
    void drawGrid() const;
    void drawOverlay(int width, int height);
    void drawString(float x, float y, const std::string& text, Color color = { .78f, .83f, .89f });
    Vec3 eye() const;
    void pick(int x, int y, bool focus);
    void focusBounds(const Bounds& bounds);

    HWND window_ = nullptr;
    HDC dc_ = nullptr;
    HGLRC context_ = nullptr;
    const Document* document_ = nullptr;
    Scene scene_;
    Vec3 target_ { 0, 0, 0 };
    float distance_ = 35.f;
    float yaw_ = .72f;
    float pitch_ = .57f;
    float sceneRadius_ = 20.f;
    float groundY_ = -.01f;
    float fov_ = 50.f;
    float topPreviousYaw_ = .72f;
    float topPreviousPitch_ = .57f;
    bool top_ = false;
    bool wireframe_ = false;
    bool grid_ = false;
    int selected_ = -1;
    int dragMode_ = 0;
    POINT previousMouse_ {};
    POINT downMouse_ {};
    bool dragged_ = false;
    unsigned fontList_ = 0;
    unsigned shapeList_ = 0;
    unsigned opaqueList_ = 0;
    std::vector<int> transparent_;
    std::size_t renderedParts_ = 0;
    std::string graphicsDevice_;
    std::string overlay_;
    bool overlayError_ = false;
};

} // namespace rblm
