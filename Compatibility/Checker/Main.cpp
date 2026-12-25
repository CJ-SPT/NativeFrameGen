#include "Scan.h"
#include <shellapi.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string_view>

using namespace nfg;
using namespace std;

namespace {
constexpr int width = 892, height = 640;
constexpr int cbGPU = 101, btnRun = 102, btnCopy = 103;
constexpr COLORREF ink = RGB(22, 33, 46), sub = RGB(71, 87, 106), muted = RGB(88, 104, 122);
constexpr COLORREF navy = RGB(16, 29, 45), paper = RGB(246, 248, 251), white = RGB(255, 255, 255);
constexpr COLORREF stroke = RGB(218, 225, 233), teal = RGB(0, 103, 86), mint = RGB(89, 230, 184);

struct App {
    vector<Adapter> gpus;
    Scan scan;
    HWND window{}, combo{}, copy{}, again{};
    HFONT regular{}, medium{}, title{}, controlFont{}, badge{};
    double scale = 1;
    wstring notice;
    bool ready = false;
    int px(int n) const { return int(round(n * scale)); }
    RECT rect(int x, int y, int w, int h) const { return {px(x),px(y),px(x+w),px(y+h)}; }
    HFONT font(int size, int weight) const {
        return CreateFontW(-px(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    }
    ~App() { for (auto f : {regular, medium, title, controlFont, badge}) if (f) DeleteObject(f); }

    void box(HDC dc, RECT r, COLORREF color, int radius=0) const {
        auto old = SelectObject(dc, GetStockObject(DC_BRUSH));
        auto pen = SelectObject(dc, GetStockObject(NULL_PEN));
        SetDCBrushColor(dc, color);
        if (radius) RoundRect(dc, r.left, r.top, r.right, r.bottom, px(radius*2), px(radius*2));
        else FillRect(dc,&r,(HBRUSH)GetStockObject(DC_BRUSH));
        SelectObject(dc, pen);
        SelectObject(dc, old);
    }

    void text(HDC dc, RECT r, const wstring& s, HFONT f, COLORREF color,
              UINT flags=DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS) const {
        auto old = SelectObject(dc, f);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, color);
        DrawTextW(dc, s.c_str(), -1, &r, flags | DT_NOPREFIX);
        SelectObject(dc, old);
    }

    void row(HDC dc, const Row& item, int y) const {
        COLORREF fg = muted, bg = RGB(234, 239, 244);
        switch(item.state) {
            case State::Available: fg=teal; bg=RGB(216,246,234); break;
            case State::Blocked: fg=RGB(147,44,50); bg=RGB(253,231,232); break;
            case State::Conditional: fg=RGB(132,78,0); bg=RGB(255,241,207); break;
            case State::Running: fg=RGB(18,82,167); bg=RGB(224,238,255); break;
            case State::Unknown: fg=RGB(98,69,154); bg=RGB(239,232,255); break;
            default: break;
        }
        box(dc,rect(30,y,width-60,1),stroke);
        text(dc,rect(44,y,184,47),item.name,medium,ink);
        box(dc,rect(229,y+11,118,25),bg,11);
        text(dc,rect(229,y+10,118,26),label(item.state),badge,fg,DT_SINGLELINE|DT_VCENTER|DT_CENTER);
        wstring detail = item.state == State::Running ? L"Contacting the graphics driver…" : item.detail;
        auto area = rect(368,y+3,480,41);
        RECT size = area;
        const auto old = SelectObject(dc,regular);
        int lines = DrawTextW(dc,detail.c_str(),-1,&size,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);
        SelectObject(dc,old);
        area.top += max(0, (px(41)-lines)/2);
        text(dc,area,detail,regular,sub,DT_WORDBREAK|DT_END_ELLIPSIS);
    }

    void draw(HDC dc) const {
        box(dc,rect(0,0,width,height),paper);
        box(dc,rect(0,0,width,86),navy);
        // A stack of offset frames.
        for(int i=0;i<3;++i) {
            int x=30+8*i, y=23+6*i;
            box(dc,rect(x,y,32,27),i==2 ? mint : RGB(39,125,119),4);
            box(dc,rect(x+3,y+3,26,21),navy,2);
        }
        text(dc,rect(94,11,500,24),L"NATIVE FRAME GENERATION   /   1.2.0",badge,mint);
        text(dc,rect(93,30,500,43),L"Compatibility checker",title,white);
        text(dc,rect(569,24,293,36),L"SPT 4.1.x   /   5.0.x",medium,RGB(212,224,236),
             DT_RIGHT|DT_VCENTER|DT_SINGLELINE);
        text(dc,rect(30,95,115,40),L"Graphics card",medium,ink);
        if (gpus.size()==1)
            text(dc,rect(150,95,712,40),gpuName(gpus.front()),controlFont,sub);
        box(dc,rect(30,145,832,363),stroke,8);
        box(dc,rect(31,146,830,361),white,7);
        text(dc,rect(44,146,170,32),L"FEATURE",badge,muted);
        text(dc,rect(229,146,118,32),L"STATUS",badge,muted,DT_SINGLELINE|DT_VCENTER|DT_CENTER);
        text(dc,rect(368,146,470,32),L"DETAILS",badge,muted);
        if (!gpus.empty()) {
            int y = 178;
            for (const auto& item : scan.results()) {
                row(dc,item,y);
                y += 47;
            }
        } else {
            text(dc,rect(53,280,785,44),L"No hardware graphics adapter found",medium,ink,DT_CENTER|DT_SINGLELINE|DT_VCENTER);
            text(dc,rect(53,326,785,55),L"Check your display driver, then restart the checker.",regular,sub,DT_CENTER|DT_SINGLELINE);
        }
        text(dc,rect(30,516,830,24),L"In Tarkov, use Borderless or Windowed, SDR and either FSR 3.0 or DLSS upscaling.",medium,ink);
        text(dc,rect(30,541,830,22),L"Results describe this GPU and driver. Game settings and in-raid performance are not measured.",regular,sub);
        box(dc,rect(0,575,width,1),stroke);
        box(dc,rect(0,576,width,64),white);
        const wstring status = !notice.empty() ? notice : ready ? L"Scan complete" : L"Checking graphics support…";
        box(dc,rect(31,603,10,10),ready ? teal : RGB(72,113,168),5);
        text(dc,rect(52,586,481,43),status,medium,sub);
    }

    void button(const DRAWITEMSTRUCT& d) {
        bool primary = d.CtlID == btnCopy, enabled = !(d.itemState & ODS_DISABLED);
        bool pressed = d.itemState & ODS_SELECTED;
        COLORREF bg = !enabled ? paper : pressed ? (primary ? RGB(0,77,64) : stroke) : primary ? teal : white;
        box(d.hDC,d.rcItem,white);
        box(d.hDC,d.rcItem,primary && enabled ? teal : stroke,6);
        RECT r = d.rcItem;
        InflateRect(&r,-1,-1);
        box(d.hDC,r,bg,6);
        text(d.hDC,r,primary ? L"Copy report" : L"Run again",medium,
             !enabled ? muted : primary ? white : ink, DT_SINGLELINE|DT_CENTER|DT_VCENTER);
        if (d.itemState & ODS_FOCUS) { InflateRect(&r,-4,-4); DrawFocusRect(d.hDC,&r); }
    }

    void update() {
        ready = scan.done();
        if (ready) {
            KillTimer(window,1);
            EnableWindow(again,TRUE);
            EnableWindow(copy,TRUE);
        }
        InvalidateRect(window,nullptr,FALSE);
    }
    void begin() {
        const auto selected = SendMessageW(combo,CB_GETCURSEL,0,0);
        if (selected == CB_ERR) return;
        notice.clear();
        EnableWindow(again,FALSE);
        EnableWindow(copy,FALSE);
        scan.start(gpus[selected]);
        SetTimer(window,1,60,nullptr);
        update();
    }

    void init(HWND hwnd) {
        window = hwnd;
        regular=font(15,400); medium=font(15,600); title=font(29,600); controlFont=font(16,400); badge=font(13,600);
        auto add = [&](const wchar_t* type, const wchar_t* name, int id, DWORD style, int x, int y, int w, int h) {
            auto ctrl = CreateWindowExW(0,type,name,WS_CHILD|WS_VISIBLE|WS_TABSTOP|style,
                       px(x),px(y),px(w),px(h),hwnd,reinterpret_cast<HMENU>(INT_PTR(id)),GetModuleHandle(nullptr),nullptr);
            SendMessageW(ctrl,WM_SETFONT,WPARAM(controlFont),TRUE);
            return ctrl;
        };
        combo = add(L"COMBOBOX",L"",cbGPU,CBS_DROPDOWNLIST|WS_VSCROLL,150,101,712,260);
        SendMessageW(combo,CB_SETITEMHEIGHT,WPARAM(-1),px(23));
        SendMessageW(combo,CB_SETITEMHEIGHT,0,px(24));
        if (gpus.size()==1) ShowWindow(combo,SW_HIDE);
        again = add(L"BUTTON",L"Run again",btnRun,BS_OWNERDRAW,575,589,131,38);
        copy = add(L"BUTTON",L"Copy report",btnCopy,BS_OWNERDRAW,718,589,144,38);
        int n = 0;
        for (const auto& gpu : gpus) {
            wstring name = (gpus.size()>1 ? L"GPU " + to_wstring(++n) + L"    " : wstring()) + gpuName(gpu);
            SendMessageW(combo,CB_ADDSTRING,0,LPARAM(name.c_str()));
        }
        if (!gpus.empty()) {
            SendMessageW(combo,CB_SETCURSEL,0,0);
            begin();
        } else {
            notice=L"Unable to scan";
            for (auto ctrl : {combo,again,copy}) EnableWindow(ctrl,FALSE);
        }
    }
    void clipboard() {
        if (!ready) return;
        auto message=report(scan.adapter(),scan.results());
        auto bytes=(message.size()+1)*sizeof(wchar_t);
        auto memory=GlobalAlloc(GMEM_MOVEABLE,bytes);
        if (memory) {
            if (auto buffer=GlobalLock(memory)) {
                memcpy(buffer,message.c_str(),bytes);
                GlobalUnlock(memory);
                if (OpenClipboard(window)) {
                    if (EmptyClipboard() && SetClipboardData(CF_UNICODETEXT,memory)) memory=nullptr;
                    CloseClipboard();
                }
            }
            notice=memory ? L"Clipboard busy. Try again." : L"Report copied to clipboard";
            if (memory) GlobalFree(memory);
        } else notice=L"Not enough memory to copy report.";
        InvalidateRect(window,nullptr,FALSE);
    }
};

LRESULT CALLBACK procedure(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    auto app=reinterpret_cast<App*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if (msg==WM_CREATE) {
        app=static_cast<App*>(reinterpret_cast<CREATESTRUCT*>(l)->lpCreateParams);
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,LONG_PTR(app));
        app->init(hwnd);
        return 0;
    }
    if (!app) return DefWindowProcW(hwnd,msg,w,l);
    switch(msg) {
    case WM_COMMAND:
        if (LOWORD(w)==cbGPU && HIWORD(w)==CBN_SELCHANGE) app->begin();
        if (LOWORD(w)==btnRun && app->ready) app->begin();
        if (LOWORD(w)==btnCopy) app->clipboard();
        return 0;
    case WM_DRAWITEM: app->button(*reinterpret_cast<DRAWITEMSTRUCT*>(l)); return TRUE;
    case WM_TIMER: if (app->scan.tick()) app->update(); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PRINTCLIENT: app->draw((HDC)w); return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        auto dc=BeginPaint(hwnd,&ps);
        auto back=CreateCompatibleDC(dc);
        auto bitmap=CreateCompatibleBitmap(dc,app->px(width),app->px(height));
        auto old=SelectObject(back,bitmap);
        app->draw(back);
        BitBlt(dc,0,0,app->px(width),app->px(height),back,0,0,SRCCOPY);
        SelectObject(back,old); DeleteObject(bitmap); DeleteDC(back);
        EndPaint(hwnd,&ps);
        return 0;
    }
    }
    return DefWindowProcW(hwnd,msg,w,l);
}

int show(HINSTANCE instance, int style) {
    App app;
    app.gpus=adapters();
    RECT screen{};
    SystemParametersInfoW(SPI_GETWORKAREA,0,&screen,0);
    app.scale=min({GetDpiForSystem()/96.,(screen.right-screen.left-20.)/width,
                   (screen.bottom-screen.top-66.)/height});
    WNDCLASSW wc{};
    wc.hInstance=instance;
    wc.lpfnWndProc=procedure;
    wc.lpszClassName=L"NativeFrameGenChecker";
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    wc.hIcon=LoadIconW(nullptr,IDI_APPLICATION);
    RegisterClassW(&wc);
    constexpr DWORD ws=WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX|WS_CLIPCHILDREN;
    auto bounds=app.rect(0,0,width,height);
    AdjustWindowRectEx(&bounds,ws,FALSE,0);
    int w=bounds.right-bounds.left, h=bounds.bottom-bounds.top;
    auto hwnd=CreateWindowExW(0,wc.lpszClassName,L"Native Frame Generation  •  Compatibility checker",ws,
        (screen.left+screen.right-w)/2,(screen.top+screen.bottom-h)/2,w,h,nullptr,nullptr,instance,&app);
    if (!hwnd) throw runtime_error("Could not create the main window.");
    ShowWindow(hwnd,style);
    MSG msg{};
    while(GetMessageW(&msg,nullptr,0,0)>0) {
        if(msg.message==WM_KEYDOWN && msg.wParam==VK_F5 && app.ready) {app.begin();continue;}
        if(msg.message==WM_KEYDOWN && msg.wParam=='C' && GetKeyState(VK_CONTROL)<0) {app.clipboard();continue;}
        if(msg.message==WM_KEYDOWN && msg.wParam==VK_RETURN && (msg.hwnd==app.again || msg.hwnd==app.copy)) {
            SendMessageW(msg.hwnd,BM_CLICK,0,0);
            continue;
        }
        if (!IsDialogMessageW(hwnd,&msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    }
    return 0;
}

int writeReport(const wchar_t* target) {
    wstring content;
    const auto gpus=adapters();
    for(const auto& gpu:gpus) {
        Scan scan;
        scan.start(gpu);
        while(!scan.done()) {Sleep(20); scan.tick();}
        content+=report(gpu,scan.results())+L"\r\n";
    }
    if(gpus.empty()) content=L"No hardware graphics adapter found.\r\n";
    int n=WideCharToMultiByte(CP_UTF8,0,content.c_str(),-1,nullptr,0,nullptr,nullptr);
    if (n<1) return 2;
    string bytes(n,0);
    WideCharToMultiByte(CP_UTF8,0,content.c_str(),-1,bytes.data(),n,nullptr,nullptr);
    ofstream stream(filesystem::path(target),ios::binary);
    stream.write(bytes.data(),n-1);
    stream.close();
    return !stream ? 2 : gpus.empty() ? 1 : 0;
}
}

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int style) {
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_SYSTEM_AWARE);
    int argc{};
    auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    if(!argv) return 2;
    const wstring_view mode=argc>1 ? argv[1] : L"";
    int result=2;
    try {
        if(mode==L"--worker") result=worker(argc,argv);
        else if(mode==L"--report" && argc==3) result=writeReport(argv[2]);
        else if(argc==1) result=show(instance,style);
    } catch(const exception& e) {
        if(argc==1) MessageBoxA(nullptr,e.what(),"Native Frame Generation",MB_OK|MB_ICONERROR);
    }
    LocalFree(argv);
    return result;
}
