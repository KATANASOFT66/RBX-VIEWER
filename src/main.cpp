#include "roblox_file.h"
#include "viewport.h"

#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <shellapi.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <future>
#include <string>
#include <vector>

namespace {
constexpr wchar_t MainClass[] = L"RblmViewerWindowV2";
enum : int { Open=100, Fit, Camera, Top, Wire, Grid, Capture };
const COLORREF Background=RGB(17,22,29), Header=RGB(21,27,35), Muted=RGB(130,147,168),
    Foreground=RGB(222,232,241), Accent=RGB(73,215,172), Border=RGB(39,50,64);

struct App {
    HWND window=nullptr;
    HFONT font=nullptr,smallFont=nullptr,titleFont=nullptr;
    rblm::Viewport viewport;
    rblm::Document document;
    ~App() {
        if (load.valid()) load.wait();
        DeleteObject(font);DeleteObject(smallFont);DeleteObject(titleFont);
    }
    std::wstring path,pendingPath,status=L"Local files only  /  Read-only viewer";
    std::vector<HWND> buttons;
    std::future<rblm::LoadResult> load;
    bool loading=false;
    float dpi=1.f;
    std::chrono::steady_clock::time_point started;
    int px(int value) const { return static_cast<int>(value*dpi); }
};

std::wstring wide(const std::string& text) {
    if (text.empty()) return {};
    const int n=MultiByteToWideChar(CP_UTF8,0,text.data(),static_cast<int>(text.size()),nullptr,0);
    std::wstring out(n,L'\0');
    MultiByteToWideChar(CP_UTF8,0,text.data(),static_cast<int>(text.size()),out.data(),n);
    return out;
}

std::wstring filename(const std::wstring& path) { return path.substr(path.find_last_of(L"\\/")+1); }

void fill(HDC dc,RECT area,COLORREF color) {
    HBRUSH brush=CreateSolidBrush(color);FillRect(dc,&area,brush);DeleteObject(brush);
}

void text(HDC dc,RECT rect,const std::wstring& value,HFONT font,COLORREF color,UINT flags=DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS) {
    const auto old=SelectObject(dc,font);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,color);
    DrawTextW(dc,value.c_str(),static_cast<int>(value.size()),&rect,flags);SelectObject(dc,old);
}

bool active(const App& app,int id) {
    if (id==Top) return app.viewport.topView();
    if (id==Wire) return app.viewport.wireframe();
    if (id==Grid) return app.viewport.grid();
    return false;
}

void setControls(App& app) {
    for (const auto button : app.buttons) {
        const int id=GetDlgCtrlID(button);
        EnableWindow(button,!app.loading && (id==Open || !app.document.objects.empty()));
        InvalidateRect(button,nullptr,FALSE);
    }
    InvalidateRect(app.window,nullptr,FALSE);
}

void layout(App& app) {
    RECT area{};GetClientRect(app.window,&area);
    const int header=app.px(114),footer=app.px(35);
    if (app.viewport.window()) MoveWindow(app.viewport.window(),0,header,area.right,std::max(1L,area.bottom-header-footer),TRUE);
    const int widths[]{124,88,104,92,96,88,118};
    int x=app.px(24);
    for (std::size_t i=0; i<app.buttons.size(); ++i) {
        int width=app.px(widths[i]);
        MoveWindow(app.buttons[i],x,app.px(68),width,app.px(32),TRUE);x+=width+app.px(8);
    }
    InvalidateRect(app.window,nullptr,FALSE);
}

void acceptLoad(App& app,rblm::LoadResult result) {
    app.loading=false;
    if (!result.ok) {
        app.status=L"Load failed  /  "+filename(app.pendingPath);
        app.viewport.setOverlay("Could not load "+std::string(result.error),true);
    } else {
        app.document=std::move(result.document);app.path=app.pendingPath;
        app.viewport.setDocument(app.document);
        const auto& scene=app.viewport.scene();
        const auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-app.started).count();
        app.status=std::to_wstring(app.document.objects.size())+L" objects  /  "+
            std::to_wstring(scene.parts.size())+L" scene parts  /  "+std::to_wstring(ms)+L" ms  /  "+wide(app.document.format);
        if (!scene.parts.size()) app.viewport.setOverlay("File loaded. No static BasePart geometry is present in the visible scene.");
        else if (scene.externalMeshCount || !app.document.warnings.empty()) {
            app.viewport.setOverlay(std::to_string(scene.externalMeshCount)+" mesh/CSG proxies; "+
                std::to_string(app.document.warnings.size())+" loader warnings. See RblmInspect for details.");
        }
        SetWindowTextW(app.window,(filename(app.path)+L"  -  RBLM Viewer").c_str());
    }
    setControls(app);
}

void openFile(App& app,const std::wstring& path,bool async=true) {
    if (app.loading) return;
    app.loading=true;app.pendingPath=path;app.started=std::chrono::steady_clock::now();
    app.status=L"Loading "+filename(path)+L" ...";
    app.viewport.setOverlay("Loading file and building 3D scene...");setControls(app);
    if (async) {
        app.load=std::async(std::launch::async,[path] {return rblm::LoadFile(path);});
        SetTimer(app.window,1,25,nullptr);
    } else acceptLoad(app,rblm::LoadFile(path));
}

void chooseFile(App& app) {
    if (app.loading) return;
    std::vector<wchar_t> path(32768,0);
    OPENFILENAMEW ofn{};ofn.lStructSize=sizeof(ofn);ofn.hwndOwner=app.window;
    ofn.lpstrTitle=L"Open Roblox model or map";
    ofn.lpstrFilter=L"Roblox models and maps\0*.rbxm;*.rbxl;*.rbxmx;*.rbxlx\0All files\0*.*\0";
    ofn.lpstrFile=path.data();ofn.nMaxFile=static_cast<DWORD>(path.size());
    ofn.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_EXPLORER|OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&ofn)) openFile(app,path.data());
}

void capture(App& app) {
    std::vector<wchar_t> path(32768,0);wcscpy_s(path.data(),path.size(),L"Rblm-view.bmp");
    OPENFILENAMEW ofn{};ofn.lStructSize=sizeof(ofn);ofn.hwndOwner=app.window;
    ofn.lpstrFilter=L"Bitmap image (*.bmp)\0*.bmp\0";ofn.lpstrFile=path.data();ofn.nMaxFile=static_cast<DWORD>(path.size());
    ofn.lpstrDefExt=L"bmp";ofn.Flags=OFN_OVERWRITEPROMPT|OFN_NOCHANGEDIR;
    if (GetSaveFileNameW(&ofn)) {
        app.status=app.viewport.saveImage(path.data())?L"Saved image  /  "+std::wstring(path.data()):L"Could not save image";
        InvalidateRect(app.window,nullptr,FALSE);
    }
}

void command(App& app,int id) {
    if (app.loading) return;
    switch (id) {
    case Open:chooseFile(app);break;
    case Fit:app.viewport.fit();break;
    case Camera:
        if (!app.viewport.savedCamera()) app.viewport.setOverlay("This file does not contain a saved Camera. Use Fit scene instead.");
        break;
    case Top:app.viewport.toggleTop();break;
    case Wire:app.viewport.toggleWireframe();break;
    case Grid:app.viewport.toggleGrid();break;
    case Capture:capture(app);break;
    default:break;
    }
    for (HWND button : app.buttons) InvalidateRect(button,nullptr,FALSE);
}

void paint(App& app,HDC dc) {
    RECT area{};GetClientRect(app.window,&area);fill(dc,area,Background);
    RECT header{0,0,area.right,app.px(114)};fill(dc,header,Header);
    fill(dc,{0,app.px(113),area.right,app.px(114)},Border);
    text(dc,{app.px(24),app.px(14),app.px(200),app.px(39)},L"RBLM / VIEWER",app.titleFont,Foreground);
    text(dc,{app.px(24),app.px(39),app.px(220),app.px(57)},L"ROBLOX MODELS + MAPS",app.smallFont,Muted);
    text(dc,{app.px(244),app.px(16),area.right-app.px(148),app.px(56)},
        app.loading?L"Loading...":app.path.empty()?L"No file open":filename(app.path),app.font,app.loading?Muted:Foreground);
    text(dc,{area.right-app.px(130),app.px(16),area.right-app.px(24),app.px(56)},L"VIEW ONLY",app.smallFont,Accent,DT_RIGHT|DT_VCENTER|DT_SINGLELINE);
    const int bottom=area.bottom-app.px(35);fill(dc,{0,bottom,area.right,bottom+1},Border);
    text(dc,{app.px(24),bottom,area.right-app.px(205),area.bottom},app.status,app.smallFont,Muted);
    text(dc,{area.right-app.px(195),bottom,area.right-app.px(24),area.bottom},L"No scripts executed",app.smallFont,RGB(94,118,137),DT_RIGHT|DT_VCENTER|DT_SINGLELINE);
}

void drawButton(App& app,const DRAWITEMSTRUCT& item) {
    const bool primary=item.CtlID==Open,toggled=active(app,static_cast<int>(item.CtlID));
    const bool disabled=(item.itemState&ODS_DISABLED)!=0,pressed=(item.itemState&ODS_SELECTED)!=0;
    const COLORREF color=primary?(pressed?RGB(46,170,133):Accent):toggled?RGB(35,69,62):pressed?RGB(45,57,72):RGB(31,40,51);
    fill(item.hDC,item.rcItem,Header);
    HBRUSH brush=CreateSolidBrush(disabled?RGB(27,34,43):color);
    HPEN pen=CreatePen(PS_SOLID,1,primary?color:toggled?RGB(60,133,111):Border);
    const auto oldBrush=SelectObject(item.hDC,brush),oldPen=SelectObject(item.hDC,pen);
    RoundRect(item.hDC,item.rcItem.left,item.rcItem.top,item.rcItem.right,item.rcItem.bottom,app.px(8),app.px(8));
    SelectObject(item.hDC,oldBrush);SelectObject(item.hDC,oldPen);DeleteObject(brush);DeleteObject(pen);
    wchar_t label[128]{};GetWindowTextW(item.hwndItem,label,128);
    RECT rect=item.rcItem;
    text(item.hDC,rect,label,app.font,disabled?RGB(80,96,111):primary?RGB(8,39,30):toggled?Accent:Foreground,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
    if ((item.itemState&ODS_FOCUS) && !disabled) { InflateRect(&rect,-4,-4);DrawFocusRect(item.hDC,&rect); }
}

LRESULT CALLBACK windowProc(HWND hwnd,UINT message,WPARAM wParam,LPARAM lParam) {
    auto* app=reinterpret_cast<App*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if (message==WM_NCCREATE) {
        app=static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        app->window=hwnd;SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(app));
    }
    if (!app) return DefWindowProcW(hwnd,message,wParam,lParam);
    switch (message) {
    case WM_PAINT: { PAINTSTRUCT ps{};const HDC dc=BeginPaint(hwnd,&ps);paint(*app,dc);EndPaint(hwnd,&ps);return 0; }
    case WM_ERASEBKGND:return 1;
    case WM_DRAWITEM:drawButton(*app,*reinterpret_cast<DRAWITEMSTRUCT*>(lParam));return TRUE;
    case WM_COMMAND:command(*app,LOWORD(wParam));return 0;
    case WM_SIZE:layout(*app);return 0;
    case WM_GETMINMAXINFO: {
        auto* size=reinterpret_cast<MINMAXINFO*>(lParam);size->ptMinTrackSize={app->px(900),app->px(600)};return 0;
    }
    case WM_DPICHANGED:
        app->dpi=static_cast<float>(HIWORD(wParam))/96.f;
        { const auto* r=reinterpret_cast<RECT*>(lParam);SetWindowPos(hwnd,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER); }
        layout(*app);return 0;
    case WM_TIMER:
        if (wParam==1 && app->loading && app->load.valid() && app->load.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
            KillTimer(hwnd,1);acceptLoad(*app,app->load.get());
        }
        return 0;
    case WM_DROPFILES: {
        const auto drop=reinterpret_cast<HDROP>(wParam);
        const UINT n=DragQueryFileW(drop,0,nullptr,0);std::vector<wchar_t> path(static_cast<std::size_t>(n)+1,0);
        if (n && DragQueryFileW(drop,0,path.data(),n+1)) openFile(*app,path.data());
        DragFinish(drop);return 0;
    }
    case WM_KEYDOWN:
        if ((GetKeyState(VK_CONTROL)&0x8000) && wParam=='O') command(*app,Open);
        else if (wParam=='F' || wParam==VK_HOME) command(*app,Fit);
        else if (wParam=='1') command(*app,Top);
        else if (wParam=='2') command(*app,Camera);
        else if (wParam=='W') command(*app,Wire);
        else if (wParam=='G') command(*app,Grid);
        return 0;
    case WM_DESTROY:KillTimer(hwnd,1);PostQuitMessage(0);return 0;
    default:break;
    }
    return DefWindowProcW(hwnd,message,wParam,lParam);
}

bool createApp(App& app,HINSTANCE instance) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSEXW wc{};wc.cbSize=sizeof(wc);wc.hInstance=instance;wc.lpfnWndProc=windowProc;
    wc.lpszClassName=MainClass;wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hIcon=LoadIconW(nullptr,IDI_APPLICATION);
    if (!RegisterClassExW(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return false;
    app.window=CreateWindowExW(WS_EX_ACCEPTFILES,MainClass,L"RBLM Viewer",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
        CW_USEDEFAULT,CW_USEDEFAULT,1360,900,nullptr,nullptr,instance,&app);
    if (!app.window) return false;
    app.dpi=static_cast<float>(GetDpiForWindow(app.window))/96.f;
    const auto makeFont=[&](int height,int weight) {return CreateFontW(-app.px(height),0,0,0,weight,FALSE,FALSE,FALSE,
        DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");};
    app.font=makeFont(13,FW_MEDIUM);app.smallFont=makeFont(12,FW_NORMAL);app.titleFont=makeFont(17,FW_SEMIBOLD);
    BOOL dark=TRUE;DwmSetWindowAttribute(app.window,20,&dark,sizeof(dark));
    const COLORREF titleColor=Header;DwmSetWindowAttribute(app.window,35,&titleColor,sizeof(titleColor));
    const wchar_t* labels[]{L"+  Open file",L"Fit scene",L"Saved view",L"Top view",L"Wireframe",L"Grid",L"Save image"};
    for (int i=0; i<7; ++i) {
        const HWND button=CreateWindowExW(0,L"BUTTON",labels[i],WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_OWNERDRAW,
            0,0,1,1,app.window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(Open+i)),instance,nullptr);
        if (!button) return false;
        app.buttons.push_back(button);
    }
    if (!app.viewport.create(app.window,instance)) return false;
    DragAcceptFiles(app.window,TRUE);setControls(app);layout(app);return true;
}

bool uiSmoke(App& app,const std::wstring& base) {
    const auto sendButton=[&](int id) { SendMessageW(GetDlgItem(app.window,id),BM_CLICK,0,0); };
    if (app.document.objects.empty() || !app.viewport.scene().parts.size()) return false;
    sendButton(Top);
    if (!app.viewport.topView() || !app.viewport.saveImage(base+L"-top.bmp")) return false;
    sendButton(Wire);
    if (!app.viewport.wireframe() || !app.viewport.saveImage(base+L"-wire.bmp")) return false;
    sendButton(Wire);sendButton(Top);sendButton(Grid);
    if (app.viewport.wireframe() || app.viewport.topView() || !app.viewport.grid()) return false;
    sendButton(Grid);sendButton(Camera);
    if (!app.viewport.saveImage(base+L"-camera.bmp")) return false;
    sendButton(Fit);
    const auto view=app.viewport.window();
    SendMessageW(view,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(300,250));
    SendMessageW(view,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(350,275));
    SendMessageW(view,WM_LBUTTONUP,0,MAKELPARAM(350,275));
    SendMessageW(view,WM_RBUTTONDOWN,MK_RBUTTON,MAKELPARAM(300,250));
    SendMessageW(view,WM_MOUSEMOVE,MK_RBUTTON,MAKELPARAM(315,260));
    SendMessageW(view,WM_RBUTTONUP,0,MAKELPARAM(315,260));
    SendMessageW(view,WM_MOUSEWHEEL,MAKEWPARAM(0,WHEEL_DELTA),0);
    if (!app.viewport.saveImage(base+L"-navigated.bmp")) return false;
    sendButton(Fit);
    return app.viewport.saveImage(base+L"-fit.bmp") && app.viewport.renderedParts()>0;
}
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int showCommand) {
    int argc=0;
    LPWSTR* argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if (!argv) return 1;
    const bool validate=argc>1 && std::wstring(argv[1])==L"--validate";
    if (validate) {
        if (argc!=3) {LocalFree(argv);return 1;}
        const auto result=rblm::LoadFile(argv[2]);LocalFree(argv);
        return result.ok ? 0 : 2;
    }
    const bool screenshot=argc==4 && std::wstring(argv[1])==L"--screenshot";
    const bool smoke=argc==4 && std::wstring(argv[1])==L"--ui-smoke";
    if ((argc>1 && argv[1][0]==L'-' && !screenshot && !smoke) || (argc>2 && !screenshot && !smoke)) {LocalFree(argv);return 1;}
    const std::wstring path=(screenshot||smoke)?argv[2]:argc==2?argv[1]:L"";
    const std::wstring image=(screenshot||smoke)?argv[3]:L"";LocalFree(argv);
    App app;
    if (!createApp(app,instance)) {
        MessageBoxW(nullptr,L"Could not initialize the Windows/OpenGL viewer.",L"RBLM Viewer",MB_ICONERROR);return 1;
    }
    ShowWindow(app.window,showCommand);UpdateWindow(app.window);
    if (!path.empty()) openFile(app,path,!(screenshot||smoke));
    if (screenshot||smoke) {
        UpdateWindow(app.window);
        const bool ok=smoke?uiSmoke(app,image):!app.document.objects.empty() && app.viewport.saveImage(image) && app.viewport.renderedParts()>0;
        DestroyWindow(app.window);
        return ok?0:2;
    }
    MSG message{};
    while (GetMessageW(&message,nullptr,0,0)>0) {
        if (message.message==WM_KEYDOWN && (GetKeyState(VK_CONTROL)&0x8000) && message.wParam=='O') {
            command(app,Open);continue;
        }
        if (!IsDialogMessageW(app.window,&message)) {TranslateMessage(&message);DispatchMessageW(&message);}
    }
    return static_cast<int>(message.wParam);
}
