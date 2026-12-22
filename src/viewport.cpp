#include "viewport.h"

#include <windowsx.h>
#include <gl/GL.h>
#include <gl/GLU.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <numeric>

namespace rblm {
namespace {
constexpr float Pi = 3.14159265358979323846f;
constexpr wchar_t ClassName[] = L"Rblm3DViewportV2";
Vec3 add(Vec3 a, Vec3 b) { return { a.x+b.x, a.y+b.y, a.z+b.z }; }
Vec3 subtract(Vec3 a, Vec3 b) { return { a.x-b.x, a.y-b.y, a.z-b.z }; }
Vec3 multiply(Vec3 a, float b) { return { a.x*b, a.y*b, a.z*b }; }
float dot(Vec3 a, Vec3 b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
Vec3 cross(Vec3 a, Vec3 b) { return { a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x }; }
float length(Vec3 v) { return std::sqrt(dot(v,v)); }
Vec3 normalize(Vec3 v) { const float n=length(v); return n>1e-8f ? multiply(v,1.f/n) : Vec3{0,1,0}; }

void vertex(Vec3 v) { glVertex3f(v.x, v.y, v.z); }
void face(Vec3 a, Vec3 b, Vec3 c, Vec3 d) {
    const auto n = normalize(cross(subtract(b,a),subtract(c,a)));
    glNormal3f(n.x,n.y,n.z);
    vertex(a); vertex(b); vertex(c); vertex(d);
}

void box() {
    glBegin(GL_QUADS);
    face({-.5f,-.5f,.5f},{.5f,-.5f,.5f},{.5f,.5f,.5f},{-.5f,.5f,.5f});
    face({.5f,-.5f,-.5f},{-.5f,-.5f,-.5f},{-.5f,.5f,-.5f},{.5f,.5f,-.5f});
    face({.5f,-.5f,.5f},{.5f,-.5f,-.5f},{.5f,.5f,-.5f},{.5f,.5f,.5f});
    face({-.5f,-.5f,-.5f},{-.5f,-.5f,.5f},{-.5f,.5f,.5f},{-.5f,.5f,-.5f});
    face({-.5f,.5f,.5f},{.5f,.5f,.5f},{.5f,.5f,-.5f},{-.5f,.5f,-.5f});
    face({-.5f,-.5f,-.5f},{.5f,-.5f,-.5f},{.5f,-.5f,.5f},{-.5f,-.5f,.5f});
    glEnd();
}

Vec3 spherePoint(float latitude, float longitude) {
    return { std::cos(latitude)*std::cos(longitude)*.5f, std::sin(latitude)*.5f,
        std::cos(latitude)*std::sin(longitude)*.5f };
}
void sphere() {
    for (int ring=0; ring<12; ++ring) {
        const float a = -Pi*.5f+Pi*ring/12.f, b = -Pi*.5f+Pi*(ring+1)/12.f;
        glBegin(GL_QUAD_STRIP);
        for (int slice=0; slice<=20; ++slice) {
            const float angle = 2.f*Pi*slice/20.f;
            for (float lat : {a,b}) {
                const auto p=spherePoint(lat,angle);
                glNormal3f(p.x*2,p.y*2,p.z*2); vertex(p);
            }
        }
        glEnd();
    }
}
void cylinder() {
    // Roblox cylinders run along their local X axis.
    glBegin(GL_QUAD_STRIP);
    for (int i=0; i<=24; ++i) {
        const float a=2.f*Pi*i/24.f, y=std::cos(a)*.5f, z=std::sin(a)*.5f;
        glNormal3f(0,y*2,z*2);
        glVertex3f(-.5f,y,z); glVertex3f(.5f,y,z);
    }
    glEnd();
    for (int side : {-1,1}) {
        glBegin(GL_TRIANGLE_FAN);
        glNormal3f(static_cast<float>(side),0,0); glVertex3f(side*.5f,0,0);
        for (int i=0; i<=24; ++i) {
            const float a=2.f*Pi*i/24.f;
            glVertex3f(side*.5f,std::cos(a)*.5f,std::sin(a)*.5f);
        }
        glEnd();
    }
}
void wedge(bool corner) {
    const Vec3 a{-.5f,-.5f,-.5f}, b{.5f,-.5f,-.5f}, c{.5f,-.5f,.5f}, d{-.5f,-.5f,.5f};
    const Vec3 e{-.5f,.5f,.5f}, f{.5f,.5f,.5f};
    glBegin(GL_QUADS);
    face(a,b,c,d);
    if (!corner) { face(d,c,f,e); face(e,f,b,a); }
    glEnd();
    glBegin(GL_TRIANGLES);
    const auto triangle=[](Vec3 x,Vec3 y,Vec3 z) {
        const auto n=normalize(cross(subtract(y,x),subtract(z,x)));
        glNormal3f(n.x,n.y,n.z); vertex(x); vertex(y); vertex(z);
    };
    if (corner) {
        triangle(a,b,f); triangle(a,f,d); triangle(d,f,c); triangle(b,c,f);
    } else { triangle(a,d,e); triangle(b,f,c); }
    glEnd();
}

void rect(float x, float y, float w, float h, Color color, float alpha=1.f) {
    glColor4f(color.r,color.g,color.b,alpha);
    glBegin(GL_QUADS);
    glVertex2f(x,y); glVertex2f(x+w,y); glVertex2f(x+w,y+h); glVertex2f(x,y+h);
    glEnd();
}
}

Viewport::~Viewport() { release(); }

bool Viewport::create(HWND parent, HINSTANCE instance) {
    WNDCLASSEXW wc{};
    wc.cbSize=sizeof(wc); wc.hInstance=instance; wc.lpszClassName=ClassName;
    wc.style=CS_OWNDC|CS_DBLCLKS; wc.lpfnWndProc=windowProc;
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    if (!RegisterClassExW(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return false;
    window_=CreateWindowExW(0,ClassName,L"3D map view",WS_CHILD|WS_VISIBLE|WS_CLIPSIBLINGS,
        0,0,100,100,parent,nullptr,instance,this);
    return window_ && initialize();
}

bool Viewport::initialize() {
    dc_=GetDC(window_);
    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize=sizeof(pfd); pfd.nVersion=1; pfd.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER;
    pfd.iPixelType=PFD_TYPE_RGBA; pfd.cColorBits=32; pfd.cDepthBits=24; pfd.iLayerType=PFD_MAIN_PLANE;
    const int format=ChoosePixelFormat(dc_,&pfd);
    if (!format || !SetPixelFormat(dc_,format,&pfd)) return false;
    context_=wglCreateContext(dc_);
    if (!context_ || !wglMakeCurrent(dc_,context_)) return false;
    const auto* device=glGetString(GL_RENDERER);
    graphicsDevice_=device ? reinterpret_cast<const char*>(device) : "unknown";
    using SwapInterval=BOOL(WINAPI*)(int);
    auto swapInterval=reinterpret_cast<SwapInterval>(wglGetProcAddress("wglSwapIntervalEXT"));
    if (swapInterval) swapInterval(1);
    fontList_=glGenLists(96);
    HFONT font=CreateFontW(-15,0,0,0,FW_MEDIUM,FALSE,FALSE,FALSE,ANSI_CHARSET,
        OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Consolas");
    HGDIOBJ old=SelectObject(dc_,font);
    const BOOL fontOk=wglUseFontBitmapsW(dc_,32,96,fontList_);
    SelectObject(dc_,old); DeleteObject(font);
    if (!fontOk) return false;
    shapeList_=glGenLists(5);
    glNewList(shapeList_,GL_COMPILE); box(); glEndList();
    glNewList(shapeList_+1,GL_COMPILE); sphere(); glEndList();
    glNewList(shapeList_+2,GL_COMPILE); cylinder(); glEndList();
    glNewList(shapeList_+3,GL_COMPILE); wedge(false); glEndList();
    glNewList(shapeList_+4,GL_COMPILE); wedge(true); glEndList();
    opaqueList_=glGenLists(1);
    return shapeList_ && opaqueList_;
}

void Viewport::release() {
    if (context_) {
        wglMakeCurrent(dc_,context_);
        if (fontList_) glDeleteLists(fontList_,96);
        if (shapeList_) glDeleteLists(shapeList_,5);
        if (opaqueList_) glDeleteLists(opaqueList_,1);
        wglMakeCurrent(nullptr,nullptr); wglDeleteContext(context_); context_=nullptr;
    }
    if (dc_) { ReleaseDC(window_,dc_); dc_=nullptr; }
}

void Viewport::setDocument(const Document& document) {
    document_=&document;
    scene_=BuildScene(document);
    selected_=-1; overlay_.clear();
    const Vec3 size=scene_.bounds.extent();
    sceneRadius_=std::max(5.f,length(size)*.5f);
    groundY_=scene_.contentBounds.minimum.y-.05f;
    // Place the reference grid on a baseplate when one exists, not below its underside.
    for (const auto& part : scene_.parts) {
        if (document.objects[part.objectIndex].name=="Baseplate") { groundY_=part.bounds.maximum.y+.15f; break; }
    }
    buildLists(); fit();
}

void Viewport::buildLists() {
    wglMakeCurrent(dc_,context_); transparent_.clear();
    glNewList(opaqueList_,GL_COMPILE);
    for (std::size_t i=0; i<scene_.parts.size(); ++i) {
        const auto& part=scene_.parts[i];
        if (part.transparency>=.999f) continue;
        if (part.transparency>.001f) transparent_.push_back(static_cast<int>(i));
        else drawPart(part);
    }
    glEndList();
}

void Viewport::drawPart(const ScenePart& part) const {
    const auto& r=part.rotation;
    const GLfloat transform[16] { r[0],r[3],r[6],0, r[1],r[4],r[7],0, r[2],r[5],r[8],0,
        part.position.x,part.position.y,part.position.z,1 };
    glPushMatrix(); glMultMatrixf(transform); glScalef(part.size.x,part.size.y,part.size.z);
    const auto channel=[](float v) { return std::isfinite(v)?std::clamp(v,0.f,1.f):.7f; };
    glColor4f(channel(part.color.r),channel(part.color.g),channel(part.color.b),1.f-part.transparency);
    unsigned shape=0;
    switch (part.primitive) {
    case Primitive::Sphere: shape=1; break;
    case Primitive::Cylinder: shape=2; break;
    case Primitive::Wedge: shape=3; break;
    case Primitive::CornerWedge: shape=4; break;
    default: break;
    }
    glCallList(shapeList_+shape); glPopMatrix();
}

void Viewport::setOverlay(std::string text, bool error) {
    overlay_=std::move(text); overlayError_=error;
    if (window_) InvalidateRect(window_,nullptr,FALSE);
}

void Viewport::focusBounds(const Bounds& bounds) {
    if (!bounds.valid) return;
    target_=bounds.center();
    RECT area{}; GetClientRect(window_,&area);
    const float aspect=static_cast<float>(std::max(1L,area.right))/std::max(1L,area.bottom);
    const float fov=std::atan(std::tan(fov_*Pi/360.f)*std::min(1.f,aspect));
    distance_=std::max(2.f,length(bounds.extent())*.55f/std::sin(fov));
    InvalidateRect(window_,nullptr,FALSE);
}
void Viewport::fit() { focusBounds(scene_.contentBounds); }
void Viewport::toggleTop() {
    if (!top_) { topPreviousYaw_=yaw_; topPreviousPitch_=pitch_; yaw_=0; pitch_=Pi*.5f-.0001f; top_=true; }
    else { yaw_=topPreviousYaw_; pitch_=topPreviousPitch_; top_=false; }
    InvalidateRect(window_,nullptr,FALSE);
}
void Viewport::toggleWireframe() { wireframe_=!wireframe_; InvalidateRect(window_,nullptr,FALSE); }
void Viewport::toggleGrid() { grid_=!grid_; InvalidateRect(window_,nullptr,FALSE); }

bool Viewport::savedCamera() {
    if (!document_) return false;
    for (const auto& object : document_->objects) {
        if (object.className!="Camera" || !object.hasPosition) continue;
        const auto& r=object.rotation;
        const Vec3 back=normalize({r[2],r[5],r[8]});
        distance_=std::max(10.f,sceneRadius_*.15f);
        target_=subtract(object.position,multiply(back,distance_));
        yaw_=std::atan2(back.x,back.z); pitch_=std::asin(std::clamp(back.y,-1.f,1.f));
        top_=false; InvalidateRect(window_,nullptr,FALSE); return true;
    }
    return false;
}

Vec3 Viewport::eye() const {
    return add(target_,multiply({std::sin(yaw_)*std::cos(pitch_),std::sin(pitch_),std::cos(yaw_)*std::cos(pitch_)},distance_));
}

void Viewport::drawGrid() const {
    const float span=std::max(10.f,distance_*1.6f);
    const float rawStep=span/36.f;
    const float step=std::pow(10.f,std::floor(std::log10(rawStep)));
    const float startX=std::floor((target_.x-span*.5f)/step)*step;
    const float startZ=std::floor((target_.z-span*.5f)/step)*step;
    const int lines=std::min(180,static_cast<int>(span/step));
    glDisable(GL_LIGHTING); glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    glLineWidth(1.f); glBegin(GL_LINES);
    for (int i=0; i<=lines; ++i) {
        const float x=startX+i*step, z=startZ+i*step;
        glColor4f(.4f,.49f,.59f,.16f);
        glVertex3f(x,groundY_,startZ); glVertex3f(x,groundY_,startZ+span);
        glVertex3f(startX,groundY_,z); glVertex3f(startX+span,groundY_,z);
    }
    glColor4f(.94f,.36f,.40f,.65f);
    glVertex3f(startX,groundY_+.01f,0); glVertex3f(startX+span,groundY_+.01f,0);
    glColor4f(.30f,.60f,.95f,.65f);
    glVertex3f(0,groundY_+.01f,startZ); glVertex3f(0,groundY_+.01f,startZ+span);
    glEnd(); glDisable(GL_BLEND); glEnable(GL_LIGHTING);
}

void Viewport::drawString(float x,float y,const std::string& text,Color color) {
    glColor3f(color.r,color.g,color.b); glRasterPos2f(x,y);
    std::string display=text;
    for (char& c : display) if (static_cast<unsigned char>(c)<32 || static_cast<unsigned char>(c)>126) c='?';
    glListBase(fontList_-32); glCallLists(static_cast<GLsizei>(display.size()),GL_UNSIGNED_BYTE,display.data());
}

void Viewport::drawOverlay(int width,int height) {
    glDisable(GL_DEPTH_TEST); glDisable(GL_LIGHTING);
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0,width,height,0,-1,1);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    rect(20,20,top_?112.f:148.f,30,{.055f,.071f,.094f},.88f);
    drawString(32,40,top_?"TOP / ORTHO":"PERSPECTIVE",{.52f,.91f,.77f});
    if (scene_.parts.empty() && overlay_.empty()) {
        const int cx=width/2, cy=height/2;
        glColor3f(.24f,.76f,.64f); glLineWidth(2.f);
        glBegin(GL_LINE_LOOP);
        glVertex2i(cx,cy-110);glVertex2i(cx+33,cy-92);glVertex2i(cx+33,cy-54);
        glVertex2i(cx,cy-36);glVertex2i(cx-33,cy-54);glVertex2i(cx-33,cy-92);
        glEnd();
        glBegin(GL_LINES);glVertex2i(cx-33,cy-92);glVertex2i(cx,cy-74);glVertex2i(cx,cy-74);glVertex2i(cx+33,cy-92);
        glVertex2i(cx,cy-74);glVertex2i(cx,cy-36);glEnd();
        drawString(static_cast<float>(cx-162),static_cast<float>(cy+6),"Drop a Roblox model or map here",{.87f,.92f,.97f});
        drawString(static_cast<float>(cx-166),static_cast<float>(cy+34),".rbxm  .rbxl  .rbxmx  .rbxlx",{.43f,.52f,.63f});
        drawString(static_cast<float>(cx-162),static_cast<float>(cy+80),"Open file or press Ctrl+O to browse",{.52f,.62f,.74f});
    }
    if (!overlay_.empty()) {
        const int boxWidth=std::min(width-40,850);
        const int chars=std::max(10,(boxWidth-32)/8);
        const int lineCount=static_cast<int>((overlay_.size()+chars-1)/chars);
        rect(20,64,static_cast<float>(boxWidth),static_cast<float>(24+lineCount*21),{.07f,.09f,.12f},.96f);
        rect(20,64,3,static_cast<float>(24+lineCount*21),overlayError_?Color{1,.35f,.35f}:Color{.31f,.88f,.70f});
        for (int i=0; i<lineCount; ++i) {
            drawString(36.f,88.f+i*21.f,overlay_.substr(static_cast<std::size_t>(i)*chars,chars),
                overlayError_?Color{1,.65f,.65f}:Color{.7f,.88f,.85f});
        }
    }
    rect(20,static_cast<float>(height-46),512,27,{.055f,.071f,.094f},.88f);
    drawString(31,static_cast<float>(height-28),"LMB orbit  /  RMB pan  /  Wheel zoom  /  F fit",{.58f,.65f,.74f});
    if (selected_>=0 && document_) {
        const std::string label=document_->objects[scene_.parts[selected_].objectIndex].name;
        rect(20,static_cast<float>(height-85),std::min(700.f,36.f+8.f*static_cast<float>(label.size())),28,{.055f,.071f,.094f},.9f);
        drawString(32,static_cast<float>(height-66),label,{.5f,.95f,.79f});
    }
    // Small orientation widget, projected from the same orbit angles as the scene.
    const Vec3 forward=normalize(subtract(target_,eye()));
    const Vec3 right=top_?Vec3{1,0,0}:normalize(cross(forward,{0,1,0}));
    const Vec3 up=top_?Vec3{0,0,1}:cross(right,forward);
    const float ax=static_cast<float>(width-66), ay=static_cast<float>(height-62);
    const Vec3 axes[]{{1,0,0},{0,1,0},{0,0,1}};
    const Color colors[]{{.97f,.40f,.43f},{.35f,.88f,.61f},{.38f,.65f,1.f}};
    for (int i=0; i<3; ++i) {
        const float x=ax+dot(axes[i],right)*30, y=ay-dot(axes[i],up)*30;
        glColor3f(colors[i].r,colors[i].g,colors[i].b);glLineWidth(2.f);
        glBegin(GL_LINES);glVertex2f(ax,ay);glVertex2f(x,y);glEnd();
        drawString(x+4,y+4,std::string(1,"XYZ"[i]),colors[i]);
    }
    glDisable(GL_BLEND); glLineWidth(1.f);
}

void Viewport::draw() {
    RECT area{}; GetClientRect(window_,&area);
    const int width=std::max(1L,area.right), height=std::max(1L,area.bottom);
    glViewport(0,0,width,height);glClearColor(.055f,.071f,.094f,1);
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    // Subtle vertical background gradient.
    glDisable(GL_DEPTH_TEST);glDisable(GL_LIGHTING);
    glMatrixMode(GL_PROJECTION);glLoadIdentity();glMatrixMode(GL_MODELVIEW);glLoadIdentity();
    glBegin(GL_QUADS);
    glColor3f(.10f,.135f,.175f);glVertex2f(-1,1);glVertex2f(1,1);
    glColor3f(.045f,.058f,.078f);glVertex2f(1,-1);glVertex2f(-1,-1);glEnd();
    glMatrixMode(GL_PROJECTION);glLoadIdentity();
    const float aspect=static_cast<float>(width)/height;
    const float nearClip=std::max(.02f,distance_/500.f), farClip=std::max(1000.f,distance_+sceneRadius_*4.f);
    if (top_) {
        const float half=distance_*std::tan(fov_*Pi/360.f);
        glOrtho(-half*aspect,half*aspect,-half,half,nearClip,farClip);
    } else gluPerspective(fov_,aspect,nearClip,farClip);
    glMatrixMode(GL_MODELVIEW);glLoadIdentity();
    const auto camera=eye();
    // A vertical top view cannot use world +Y as the look-at up vector; it is
    // parallel to the view direction and makes GLU's camera basis undefined.
    if (top_) gluLookAt(camera.x,camera.y,camera.z,target_.x,target_.y,target_.z,0,0,-1);
    else gluLookAt(camera.x,camera.y,camera.z,target_.x,target_.y,target_.z,0,1,0);
    glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LEQUAL);glEnable(GL_NORMALIZE);
    glEnable(GL_LIGHTING);glEnable(GL_LIGHT0);glEnable(GL_COLOR_MATERIAL);
    glColorMaterial(GL_FRONT_AND_BACK,GL_AMBIENT_AND_DIFFUSE);
    const GLfloat ambient[]{.50f,.53f,.57f,1}, diffuse[]{.66f,.65f,.62f,1}, light[]{-.4f,.85f,.5f,0};
    glLightModelfv(GL_LIGHT_MODEL_AMBIENT,ambient);
    glLightfv(GL_LIGHT0,GL_DIFFUSE,diffuse);glLightfv(GL_LIGHT0,GL_POSITION,light);
    glDisable(GL_CULL_FACE);
    glPolygonMode(GL_FRONT_AND_BACK,wireframe_?GL_LINE:GL_FILL);
    if (wireframe_) glDisable(GL_LIGHTING);
    if (document_) {
        glCallList(opaqueList_);
        std::vector<int> sorted=transparent_;
        std::sort(sorted.begin(),sorted.end(),[&](int a,int b) {
            const auto da=subtract(scene_.parts[a].position,camera),db=subtract(scene_.parts[b].position,camera);
            return dot(da,da)>dot(db,db);
        });
        glEnable(GL_BLEND);glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);glDepthMask(GL_FALSE);
        for (int index : sorted) drawPart(scene_.parts[index]);
        glDepthMask(GL_TRUE);glDisable(GL_BLEND);
    }
    renderedParts_=scene_.parts.size()-scene_.hiddenParts;
    glPolygonMode(GL_FRONT_AND_BACK,GL_FILL);
    if (grid_) drawGrid();
    if (selected_>=0) {
        const auto& bounds=scene_.parts[selected_].bounds;
        const auto c=bounds.center(),e=bounds.extent();
        glDisable(GL_LIGHTING);glColor3f(.3f,1.f,.76f);glLineWidth(2.f);
        glPushMatrix();glTranslatef(c.x,c.y,c.z);glScalef(e.x+.05f,e.y+.05f,e.z+.05f);
        glPolygonMode(GL_FRONT_AND_BACK,GL_LINE);glCallList(shapeList_);glPolygonMode(GL_FRONT_AND_BACK,GL_FILL);
        glPopMatrix();glLineWidth(1.f);
    }
    drawOverlay(width,height);
    glFlush();
}

void Viewport::paint() {
    if (!context_ || !dc_) return;
    wglMakeCurrent(dc_,context_);draw();SwapBuffers(dc_);
}

bool Viewport::saveImage(const std::wstring& path) {
    if (!context_) return false;
    wglMakeCurrent(dc_,context_);draw();glFinish();
    RECT area{};GetClientRect(window_,&area);
    const int width=area.right,height=area.bottom;
    if (width<1 || height<1) return false;
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(width)*height*4);
    glReadBuffer(GL_BACK);glPixelStorei(GL_PACK_ALIGNMENT,4);
    glReadPixels(0,0,width,height,GL_RGBA,GL_UNSIGNED_BYTE,rgba.data());
    if (glGetError()!=GL_NO_ERROR) return false;
    for (std::size_t i=0; i<rgba.size(); i+=4) std::swap(rgba[i],rgba[i+2]);
    BITMAPFILEHEADER file{};file.bfType=0x4d42;file.bfOffBits=sizeof(file)+sizeof(BITMAPINFOHEADER);
    file.bfSize=file.bfOffBits+static_cast<DWORD>(rgba.size());
    BITMAPINFOHEADER info{};info.biSize=sizeof(info);info.biWidth=width;info.biHeight=height;
    info.biPlanes=1;info.biBitCount=32;info.biCompression=BI_RGB;info.biSizeImage=static_cast<DWORD>(rgba.size());
    FILE* output=nullptr;
    if (_wfopen_s(&output,path.c_str(),L"wb")!=0 || !output) return false;
    const bool ok=std::fwrite(&file,sizeof(file),1,output)==1 && std::fwrite(&info,sizeof(info),1,output)==1 &&
        std::fwrite(rgba.data(),rgba.size(),1,output)==1;
    std::fclose(output);SwapBuffers(dc_);return ok;
}

void Viewport::pick(int x,int y,bool focus) {
    RECT area{};GetClientRect(window_,&area);
    const float width=static_cast<float>(std::max(1L,area.right)),height=static_cast<float>(std::max(1L,area.bottom));
    const auto camera=eye(), forward=normalize(subtract(target_,camera));
    const auto right=top_?Vec3{1,0,0}:normalize(cross(forward,{0,1,0}));
    const auto up=top_?Vec3{0,0,1}:cross(right,forward);
    const float px=(2.f*x/width-1.f)*width/height*std::tan(fov_*Pi/360.f);
    const float py=(1.f-2.f*y/height)*std::tan(fov_*Pi/360.f);
    const auto origin=top_?add(camera,add(multiply(right,px*distance_),multiply(up,py*distance_))):camera;
    const auto direction=top_?forward:normalize(add(forward,add(multiply(right,px),multiply(up,py))));
    float closest=1e30f;selected_=-1;
    for (std::size_t i=0; i<scene_.parts.size(); ++i) {
        const auto& part=scene_.parts[i];
        if (part.transparency>=.999f) continue;
        const auto relative=subtract(origin,part.position);
        const auto& r=part.rotation;
        const Vec3 o{r[0]*relative.x+r[3]*relative.y+r[6]*relative.z,r[1]*relative.x+r[4]*relative.y+r[7]*relative.z,r[2]*relative.x+r[5]*relative.y+r[8]*relative.z};
        const Vec3 d{r[0]*direction.x+r[3]*direction.y+r[6]*direction.z,r[1]*direction.x+r[4]*direction.y+r[7]*direction.z,r[2]*direction.x+r[5]*direction.y+r[8]*direction.z};
        const float os[]{o.x,o.y,o.z},ds[]{d.x,d.y,d.z},half[]{part.size.x*.5f,part.size.y*.5f,part.size.z*.5f};
        float lower=0,upper=closest;
        for (int axis=0; axis<3; ++axis) {
            if (std::abs(ds[axis])<1e-8f) { if (std::abs(os[axis])>half[axis]) {upper=-1;break;} }
            else {
                float a=(-half[axis]-os[axis])/ds[axis],b=(half[axis]-os[axis])/ds[axis];
                if (a>b) std::swap(a,b);
                lower=std::max(lower,a);upper=std::min(upper,b);
                if (lower>upper) break;
            }
        }
        if (lower<=upper && lower<closest) {closest=lower;selected_=static_cast<int>(i);}
    }
    if (focus && selected_>=0) focusBounds(scene_.parts[selected_].bounds);
    InvalidateRect(window_,nullptr,FALSE);
}

LRESULT CALLBACK Viewport::windowProc(HWND hwnd,UINT message,WPARAM wParam,LPARAM lParam) {
    auto* self=reinterpret_cast<Viewport*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if (message==WM_NCCREATE) {
        self=static_cast<Viewport*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        self->window_=hwnd;
    }
    if (!self) return DefWindowProcW(hwnd,message,wParam,lParam);
    switch (message) {
    case WM_PAINT: { PAINTSTRUCT ps{};BeginPaint(hwnd,&ps);self->paint();EndPaint(hwnd,&ps);return 0; }
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: InvalidateRect(hwnd,nullptr,FALSE);return 0;
    case WM_LBUTTONDOWN:case WM_RBUTTONDOWN:case WM_MBUTTONDOWN:
        SetFocus(hwnd);SetCapture(hwnd);self->dragMode_=message==WM_LBUTTONDOWN?1:2;
        self->downMouse_=self->previousMouse_={GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)};
        self->dragged_=false;return 0;
    case WM_LBUTTONUP:case WM_RBUTTONUP:case WM_MBUTTONUP:
        if (!self->dragged_ && message==WM_LBUTTONUP) self->pick(GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam),false);
        self->dragMode_=0;ReleaseCapture();return 0;
    case WM_CAPTURECHANGED:self->dragMode_=0;return 0;
    case WM_LBUTTONDBLCLK:self->pick(GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam),true);return 0;
    case WM_MOUSEMOVE: {
        if (!self->dragMode_) break;
        const int x=GET_X_LPARAM(lParam),y=GET_Y_LPARAM(lParam);
        const int dx=x-self->previousMouse_.x,dy=y-self->previousMouse_.y;
        if (std::abs(x-self->downMouse_.x)+std::abs(y-self->downMouse_.y)>4) self->dragged_=true;
        if (self->dragMode_==1 && !self->top_) {
            self->yaw_-=dx*.006f;self->pitch_=std::clamp(self->pitch_+dy*.006f,-1.52f,1.52f);
        } else {
            RECT r{};GetClientRect(hwnd,&r);
            const float factor=2.f*self->distance_*std::tan(self->fov_*Pi/360.f)/std::max(1L,r.bottom);
            const auto forward=normalize(subtract(self->target_,self->eye()));
            const auto right=self->top_?Vec3{1,0,0}:normalize(cross(forward,{0,1,0}));
            const auto up=self->top_?Vec3{0,0,1}:cross(right,forward);
            self->target_=add(self->target_,add(multiply(right,-dx*factor),multiply(up,dy*factor)));
        }
        self->previousMouse_={x,y};InvalidateRect(hwnd,nullptr,FALSE);return 0;
    }
    case WM_MOUSEWHEEL:
        self->distance_=std::clamp(self->distance_*std::exp(-GET_WHEEL_DELTA_WPARAM(wParam)/120.f*.13f),.1f,1e7f);
        InvalidateRect(hwnd,nullptr,FALSE);return 0;
    case WM_KEYDOWN:PostMessageW(GetParent(hwnd),WM_KEYDOWN,wParam,lParam);return 0;
    case WM_DESTROY:self->release();return 0;
    default:break;
    }
    return DefWindowProcW(hwnd,message,wParam,lParam);
}

} // namespace rblm
