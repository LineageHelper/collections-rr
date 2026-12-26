#include <windows.h>
#include <windowsx.h>
#include <objidl.h>
#include <algorithm>
using std::min; using std::max;
#include <gdiplus.h>
#include <cstdio>
#include <string>
#include "data.h"
#include "match.h"
#include "update.hpp"
static HWND win, out; static RECT area; static bool full=false, automatic=false;
static std::vector<Sig> sigs; static std::vector<uint32_t> last; static std::wstring ini;
static const int N=sizeof(ITEMS)/sizeof(*ITEMS);

static void loadIcons(){
    for(int i=0;i<N;i++){
        HRSRC r=FindResourceW(nullptr,MAKEINTRESOURCEW(100+i),RT_RCDATA);
        HGLOBAL g=GlobalAlloc(GMEM_MOVEABLE,SizeofResource(nullptr,r));
        memcpy(GlobalLock(g),LockResource(LoadResource(nullptr,r)),SizeofResource(nullptr,r)); GlobalUnlock(g);
        IStream* st; CreateStreamOnHGlobal(g,TRUE,&st);
        { Gdiplus::Bitmap b(st); Img m{(int)b.GetWidth(),(int)b.GetHeight(),{}}; m.p.resize(size_t(m.w)*m.h);
          for(int y=0;y<m.h;y++) for(int x=0;x<m.w;x++){Gdiplus::Color c;b.GetPixel(x,y,&c); m.p[y*m.w+x]=(c.GetA()>100)?c.GetValue()|0xFF000000u:0;}
          sigs.push_back(sig(m)); }
        st->Release();
    }
}
static Img grab(){
    RECT r=area; if(full||IsRectEmpty(&r)) r={0,0,GetSystemMetrics(SM_CXSCREEN),GetSystemMetrics(SM_CYSCREEN)};
    Img m{r.right-r.left,r.bottom-r.top,{}}; m.p.resize(size_t(m.w)*m.h);
    HDC s=GetDC(nullptr),d=CreateCompatibleDC(s); HBITMAP b=CreateCompatibleBitmap(s,m.w,m.h); HGDIOBJ o=SelectObject(d,b);
    BitBlt(d,0,0,m.w,m.h,s,r.left,r.top,SRCCOPY); SelectObject(d,o);
    BITMAPINFO bi={{sizeof(BITMAPINFOHEADER),m.w,-m.h,1,32,BI_RGB}};
    GetDIBits(d,b,0,m.h,m.p.data(),&bi,DIB_RGB_COLORS); DeleteObject(b); DeleteDC(d); ReleaseDC(nullptr,s);
    return m;
}
static void scan(bool force){
    Img m=grab(); if(!force&&m.p==last) return; last=m.p;
    std::vector<int> have(N,0); int found=0,unknown=0;
    for(const Cell& c:cells(m)){ float sc; int i=best(cellSig(m,c),sigs,sc); if(i>=0){have[i]++;found++;} else unknown++; }
    std::wstring ready,part;
    for(const Col& c:COLS){
        int got=0,need=0; std::wstring miss,all;
        for(int k=0;k<c.n;k++){ int h=min(have[c.item[k]],c.qty[k]); got+=h; need+=c.qty[k];
            all+=(k?L", ":L"")+std::wstring(ITEMS[c.item[k]]);
            if(h<c.qty[k]) miss+=L"\r\n     нужно: "+std::to_wstring(c.qty[k]-h)+L" × "+ITEMS[c.item[k]]; }
        if(!got) continue;
        std::wstring line=std::wstring(c.gold?L"[ЗОЛОТО] ":L"[ФИОЛЕТ] ")+all;
        if(got==need) ready+=L"✔ "+line+L"\r\n\r\n";
        else part+=std::to_wstring(got)+L"/"+std::to_wstring(need)+L"  "+line+miss+L"\r\n\r\n";
    }
    std::wstring t=L"Найдено предметов: "+std::to_wstring(found)+L", не распознано ячеек: "+std::to_wstring(unknown)+L"\r\n\r\n"+ready+part;
    SetWindowTextW(out,t.c_str());
}
static POINT a,b; static bool drag;
static LRESULT CALLBACK selProc(HWND h,UINT m,WPARAM w,LPARAM l){
    POINT p={GET_X_LPARAM(l),GET_Y_LPARAM(l)};
    if(m==WM_LBUTTONDOWN){a=p;drag=true;SetCapture(h);}
    if(m==WM_LBUTTONUP&&drag){drag=false;ReleaseCapture();b=p;
        RECT r={min(a.x,b.x),min(a.y,b.y),max(a.x,b.x),max(a.y,b.y)};
        if(r.right-r.left>40&&r.bottom-r.top>40){area=r;FILE*f=_wfopen(ini.c_str(),L"w");if(f){fprintf(f,"%ld %ld %ld %ld",r.left,r.top,r.right,r.bottom);fclose(f);}}
        DestroyWindow(h);return 0;}
    if(m==WM_KEYDOWN&&w==VK_ESCAPE) DestroyWindow(h);
    return DefWindowProcW(h,m,w,l);
}
static LRESULT CALLBACK proc(HWND h,UINT m,WPARAM w,LPARAM l){
    if(m==WM_COMMAND){
        int id=LOWORD(w);
        if(id==1){HWND s=CreateWindowExW(WS_EX_TOPMOST|WS_EX_LAYERED,L"sel",L"",WS_POPUP,0,0,GetSystemMetrics(SM_CXSCREEN),GetSystemMetrics(SM_CYSCREEN),h,0,0,0);
            SetLayeredWindowAttributes(s,0,90,LWA_ALPHA);ShowWindow(s,SW_SHOW);SetForegroundWindow(s);}
        if(id==2) scan(true);
        if(id==3) automatic=IsDlgButtonChecked(h,3);
        if(id==4) full=IsDlgButtonChecked(h,4);
    }
    if(m==WM_HOTKEY) scan(true);
    if(m==WM_TIMER&&automatic) scan(false);
    if(m==WM_DESTROY) PostQuitMessage(0);
    return DefWindowProcW(h,m,w,l);
}
int WINAPI wWinMain(HINSTANCE in,HINSTANCE,PWSTR,int){
    SetProcessDPIAware();
    if(update::apply()&&update::restart(GetCommandLineW())) return 0;
    ULONG_PTR tok; Gdiplus::GdiplusStartupInput gi; Gdiplus::GdiplusStartup(&tok,&gi,nullptr);
    loadIcons();
    ini=update::exePath()+L".area";
    if(FILE*f=_wfopen(ini.c_str(),L"r")){ if(fscanf(f,"%ld %ld %ld %ld",&area.left,&area.top,&area.right,&area.bottom)!=4) area={}; fclose(f);}
    WNDCLASSW c={}; c.hInstance=in; c.lpfnWndProc=proc; c.lpszClassName=L"rrs"; c.hbrBackground=(HBRUSH)(COLOR_BTNFACE+1); c.hCursor=LoadCursor(0,IDC_ARROW); RegisterClassW(&c);
    c.lpfnWndProc=selProc; c.lpszClassName=L"sel"; c.hbrBackground=(HBRUSH)GetStockObject(BLACK_BRUSH); c.hCursor=LoadCursor(0,IDC_CROSS); RegisterClassW(&c);
    std::string v=APP_VERSION; std::wstring title=L"Сканер коллекций v"+std::wstring(v.begin(),v.end());
    win=CreateWindowW(L"rrs",title.c_str(),WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX,100,100,720,560,0,0,in,0);
    auto add=[&](const wchar_t*cls,const wchar_t*t,DWORD st,int x,int y,int cx,int cy,int id){
        HWND h=CreateWindowW(cls,t,WS_CHILD|WS_VISIBLE|st,x,y,cx,cy,win,(HMENU)(INT_PTR)id,in,0);
        SendMessageW(h,WM_SETFONT,(WPARAM)GetStockObject(DEFAULT_GUI_FONT),0); return h;};
    add(L"BUTTON",L"Выбрать область",0,10,10,160,32,1); add(L"BUTTON",L"Сканировать (F6)",0,180,10,160,32,2);
    add(L"BUTTON",L"Авто, раз в секунду",BS_AUTOCHECKBOX,355,15,170,22,3); add(L"BUTTON",L"Весь экран",BS_AUTOCHECKBOX,535,15,120,22,4);
    out=add(L"EDIT",L"Выбери область инвентаря и нажми F6.",WS_BORDER|WS_VSCROLL|ES_MULTILINE|ES_READONLY,10,52,684,460,5);
    RegisterHotKey(win,1,0,VK_F6); SetTimer(win,1,1000,0); ShowWindow(win,SW_SHOW);
    MSG m; while(GetMessageW(&m,0,0,0)>0){TranslateMessage(&m);DispatchMessageW(&m);} return 0;
}
