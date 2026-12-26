#include <windows.h>
#include <windowsx.h>
#include <objidl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <algorithm>
using std::min; using std::max;
#include <gdiplus.h>
#include <cstdio>
#include <string>
#include "data.h"
#include "match.h"
#include "update.hpp"
using namespace Gdiplus;

static const int N=sizeof(ITEMS)/sizeof(*ITEMS), NC=sizeof(COLS)/sizeof(*COLS);
static const ULONGLONG SCAN_MS=5*1000, UPD_MS=20*60*1000;
static const int W=760,H=660,LIST_Y=212,CARD=94;

static HWND win,sel; static RECT area; static bool full=false, automatic=true;
static std::vector<Sig> sigs; static std::vector<uint32_t> last; static std::wstring ini,cfg;
static Bitmap* thumb[N];
static std::vector<int> have(N,0); static int found=0,unknownCells=0,scroll=0,hover=0;
static bool scanned=false,updating=false,pending=false;
static ULONGLONG nextScan,nextUpd; static std::wstring updText=L"Обновления проверены при запуске";
static float ui=1;
static Bitmap* logo; static NOTIFYICONDATAW nid; static UINT taskbarMsg; static bool told=false;
static const UINT WM_TRAY=WM_APP+1;

static void loadLogo(){
    HRSRC r=FindResourceW(nullptr,MAKEINTRESOURCEW(200),RT_RCDATA);
    HGLOBAL g=GlobalAlloc(GMEM_MOVEABLE,SizeofResource(nullptr,r));
    memcpy(GlobalLock(g),LockResource(LoadResource(nullptr,r)),SizeofResource(nullptr,r)); GlobalUnlock(g);
    IStream* st; CreateStreamOnHGlobal(g,TRUE,&st); logo=new Bitmap(st);   // поток живёт вместе с картинкой
}
static void loadIcons(){
    for(int i=0;i<N;i++){
        HRSRC r=FindResourceW(nullptr,MAKEINTRESOURCEW(100+i),RT_RCDATA);
        HGLOBAL g=GlobalAlloc(GMEM_MOVEABLE,SizeofResource(nullptr,r));
        memcpy(GlobalLock(g),LockResource(LoadResource(nullptr,r)),SizeofResource(nullptr,r)); GlobalUnlock(g);
        IStream* st; CreateStreamOnHGlobal(g,TRUE,&st);
        { Bitmap b(st); Img m{(int)b.GetWidth(),(int)b.GetHeight(),{}}; m.p.resize(size_t(m.w)*m.h);
          for(int y=0;y<m.h;y++) for(int x=0;x<m.w;x++){Color c;b.GetPixel(x,y,&c); m.p[y*m.w+x]=(c.GetA()>100)?c.GetValue()|0xFF000000u:0;}
          sigs.push_back(sig(m));
          thumb[i]=new Bitmap(64,64,PixelFormat32bppPARGB); Graphics tg(thumb[i]);
          float k=64.f/max(m.w,m.h); tg.SetInterpolationMode(InterpolationModeHighQualityBicubic);
          tg.DrawImage(&b,(64-m.w*k)/2,(64-m.h*k)/2,m.w*k,m.h*k); }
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
static void redraw(){ InvalidateRect(win,nullptr,FALSE); }
static void scan(bool force){
    nextScan=GetTickCount64()+SCAN_MS; redraw();
    Img m=grab(); if(!force&&m.p==last) return; last=m.p;
    have.assign(N,0); found=0; unknownCells=0; scanned=true;
    for(const Cell& c:cells(m)){ float sc; int i=best(cellSig(m,c),sigs,sc); if(i>=0){have[i]++;found++;} else unknownCells++; }
    redraw();
}

static void showWindow(){ ShowWindow(win,IsIconic(win)?SW_RESTORE:SW_SHOW); SetForegroundWindow(win); }
static void addTray(){
    nid={}; nid.cbSize=sizeof(nid); nid.hWnd=win; nid.uID=1; nid.uFlags=NIF_MESSAGE|NIF_ICON|NIF_TIP;
    nid.uCallbackMessage=WM_TRAY;
    nid.hIcon=(HICON)LoadImageW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(1),IMAGE_ICON,GetSystemMetrics(SM_CXSMICON),GetSystemMetrics(SM_CYSMICON),0);
    wcscpy(nid.szTip,L"Сканер коллекций"); Shell_NotifyIconW(NIM_ADD,&nid);
}
static void trayMenu(){
    HMENU m=CreatePopupMenu(); POINT p; GetCursorPos(&p);
    AppendMenuW(m,MF_STRING,1,L"Открыть"); AppendMenuW(m,MF_STRING,2,L"Сканировать (F6)");
    AppendMenuW(m,MF_SEPARATOR,0,nullptr); AppendMenuW(m,MF_STRING,3,L"Выход");
    SetForegroundWindow(win);
    int id=TrackPopupMenu(m,TPM_RETURNCMD|TPM_RIGHTBUTTON,p.x,p.y,0,win,nullptr); DestroyMenu(m);
    if(id==1) showWindow(); if(id==2) scan(true); if(id==3) DestroyWindow(win);
}
static int got(int c,int& need){ int g=0; need=0; for(int k=0;k<COLS[c].n;k++){g+=min(have[COLS[c].item[k]],COLS[c].qty[k]); need+=COLS[c].qty[k];} return g; }
static std::vector<int> visibleCols(){
    std::vector<int> v; for(int i=0;i<NC;i++){int n; if(got(i,n)) v.push_back(i);}
    std::stable_sort(v.begin(),v.end(),[](int a,int b){int na,nb,ga=got(a,na),gb=got(b,nb); return ga*nb>gb*na;});
    return v;
}
static int maxScroll(){ return max(0,int(visibleCols().size())*CARD-(H-LIST_Y)); }

static void box(Graphics& g,RectF r,float rad,Color fill,Color line=Color(0,0,0,0)){
    GraphicsPath p; float d=rad*2;
    p.AddArc(r.X,r.Y,d,d,180,90); p.AddArc(r.X+r.Width-d,r.Y,d,d,270,90);
    p.AddArc(r.X+r.Width-d,r.Y+r.Height-d,d,d,0,90); p.AddArc(r.X,r.Y+r.Height-d,d,d,90,90); p.CloseFigure();
    SolidBrush b(fill); g.FillPath(&b,&p);
    if(line.GetA()){Pen pen(line,1); g.DrawPath(&pen,&p);}
}
static void text(Graphics& g,const std::wstring& s,RectF r,float size,Color c,bool bold=false,int align=0){
    Font f(L"Segoe UI",size,bold?FontStyleBold:FontStyleRegular,UnitPixel); SolidBrush b(c);
    StringFormat sf; sf.SetAlignment((StringAlignment)align); sf.SetLineAlignment(StringAlignmentCenter); sf.SetTrimming(StringTrimmingEllipsisCharacter);
    g.DrawString(s.c_str(),-1,&f,r,&sf,&b);
}
static const Color BG(255,15,17,23),PANEL(255,24,27,36),LINE(255,40,45,60),TXT(255,232,234,242),MUTED(255,134,141,165),
    ACC(255,108,99,255),ACC2(255,132,124,255),GOLD(255,233,184,72),PURPLE(255,170,110,245),GREEN(255,72,208,140),GRAY(255,32,36,47);

static const RectF B_AREA(16,76,176,42),B_SCAN(202,76,164,42),T_AUTO(388,76,180,42),T_FULL(580,76,164,42);
static void toggle(Graphics& g,RectF r,bool on,const wchar_t* label,bool hot){
    box(g,r,10,PANEL,hot?ACC:LINE);
    box(g,RectF(r.X+12,r.Y+12,34,18),9,on?ACC:LINE);
    SolidBrush k(Color(255,255,255,255)); g.FillEllipse(&k,r.X+(on?30.f:14.f),r.Y+14,14.f,14.f);
    text(g,label,RectF(r.X+54,r.Y,r.Width-56,r.Height),13,TXT);
}
static void paint(Graphics& g){
    g.Clear(BG); g.SetSmoothingMode(SmoothingModeAntiAlias); g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);

    std::vector<int> v=visibleCols();
    int y=LIST_Y-scroll;
    for(int ci:v){
        const Col& c=COLS[ci]; int need,gt=got(ci,need); bool done=gt==need; Color tier=c.gold?GOLD:PURPLE;
        box(g,RectF(16,y,728,CARD-10),12,PANEL,done?GREEN:LINE);
        box(g,RectF(28,y+10,66,18),9,Color(40,tier.GetR(),tier.GetG(),tier.GetB()));
        text(g,c.gold?L"ЗОЛОТО":L"ФИОЛЕТ",RectF(28,y+10,66,18),10,tier,true,1);
        box(g,RectF(106,y+17,500,5),2.5f,GRAY);
        box(g,RectF(106,y+17,max(5.f,500.f*gt/need),5),2.5f,done?GREEN:tier);
        text(g,done?L"✔ Готово":std::to_wstring(gt)+L" из "+std::to_wstring(need),RectF(616,y+9,116,20),12,done?GREEN:TXT,true,2);
        for(int k=0;k<c.n;k++){
            float x=28+k*236.f; int it=c.item[k],h=min(have[it],c.qty[k]); bool ok=h==c.qty[k];
            box(g,RectF(x,y+36,230,40),8,GRAY);
            ImageAttributes at; ColorMatrix cm={{{1,0,0,0,0},{0,1,0,0,0},{0,0,1,0,0},{0,0,0,h?1.f:.28f,0},{0,0,0,0,1}}}; at.SetColorMatrix(&cm);
            g.DrawImage(thumb[it],RectF(x+4,y+40,32,32),0,0,64,64,UnitPixel,&at);
            text(g,ITEMS[it],RectF(x+40,y+36,148,40),11,h?TXT:MUTED);
            text(g,std::to_wstring(h)+L"/"+std::to_wstring(c.qty[k]),RectF(x+188,y+36,36,40),12,ok?GREEN:MUTED,true,2);
        }
        y+=CARD;
    }
    if(v.empty()) text(g,scanned?L"Предметы из коллекций не найдены.\nОткрой инвентарь и проверь область."
        :L"Выбери область инвентаря.\nДальше сканирование идёт само раз в 5 секунд.",RectF(16,LIST_Y,728,200),15,MUTED,false,1);

    SolidBrush bg(BG); g.FillRectangle(&bg,0,0,W,LIST_Y);   // шапка поверх прокрутки
    g.DrawImage(logo,RectF(16,16,44,44));
    text(g,L"Сканер коллекций",RectF(70,14,320,30),22,TXT,true);
    std::string ver=APP_VERSION;
    text(g,L"v"+std::wstring(ver.begin(),ver.end())+(full?L"  •  весь экран":IsRectEmpty(&area)?L"  •  область не выбрана":L"  •  область выбрана"),RectF(70,42,340,20),12,MUTED);
    text(g,updText,RectF(380,16,364,28),12,MUTED,false,2);
    box(g,B_AREA,10,hover==1?ACC2:ACC); text(g,L"Выбрать область",B_AREA,14,Color(255,255,255,255),true,1);
    box(g,B_SCAN,10,PANEL,hover==2?ACC:LINE); text(g,L"Сканировать  F6",B_SCAN,14,TXT,true,1);
    toggle(g,T_AUTO,automatic,L"Авто, 5 сек",hover==3);
    toggle(g,T_FULL,full,L"Весь экран",hover==4);
    int ready=0; for(int i=0;i<NC;i++){int n; if(got(i,n)==n) ready++;}
    bool active=automatic&&(full||!IsRectEmpty(&area));
    wchar_t at[16]=L"—";
    if(active){ ULONGLONG now=GetTickCount64(),left=nextScan>now?nextScan-now:0; FILETIME ft; GetSystemTimeAsFileTime(&ft);
        ULARGE_INTEGER u; u.LowPart=ft.dwLowDateTime; u.HighPart=ft.dwHighDateTime; u.QuadPart+=left*10000;
        ft.dwLowDateTime=u.LowPart; ft.dwHighDateTime=u.HighPart; FILETIME lf; SYSTEMTIME t;
        FileTimeToLocalFileTime(&ft,&lf); FileTimeToSystemTime(&lf,&t); swprintf(at,16,L"%02d:%02d:%02d",t.wHour,t.wMinute,t.wSecond); }
    std::wstring val[4]={std::to_wstring(found),std::to_wstring(unknownCells),std::to_wstring(ready),
        at};
    const wchar_t* cap[4]={L"Найдено предметов",L"Не распознано",L"Готовых коллекций",L"Следующий скан"};
    for(int i=0;i<4;i++){ float x=16+i*184.f; box(g,RectF(x,132,176,66),12,PANEL,LINE);
        text(g,val[i],RectF(x+12,136,160,34),22,i==2&&ready?GREEN:TXT,true);
        text(g,cap[i],RectF(x+12,170,160,20),11,MUTED); }
}
static void save(){
    if(FILE*f=_wfopen(cfg.c_str(),L"w")){fprintf(f,"%d %d",automatic,full);fclose(f);}
}
static DWORD WINAPI checkThread(void*){
    int st=0; update::apply(&st); PostMessageW(win,WM_APP,st,0); return 0;
}
static void checkUpdate(){
    nextUpd=GetTickCount64()+UPD_MS; if(updating||pending) return;
    updating=true; updText=L"Проверяю обновления…"; redraw();
    HANDLE t=CreateThread(nullptr,0,checkThread,nullptr,0,nullptr);
    if(t) CloseHandle(t); else updating=false;
}
static void relaunch(){
    pending=false; save(); UnregisterHotKey(win,1);
    std::wstring cmd=L"\""+update::exePath()+L"\" --updated"+(IsWindowVisible(win)?L"":L" --tray");
    if(update::restart(cmd)) DestroyWindow(win);
    else { RegisterHotKey(win,1,0,VK_F6); updText=L"Обновлено — перезапусти программу"; redraw(); }
}
static POINT a,b; static bool drag;
static LRESULT CALLBACK selProc(HWND h,UINT m,WPARAM w,LPARAM l){
    POINT p={GET_X_LPARAM(l),GET_Y_LPARAM(l)};
    if(m==WM_LBUTTONDOWN){a=p;drag=true;SetCapture(h);}
    if(m==WM_LBUTTONUP&&drag){drag=false;ReleaseCapture();b=p;
        RECT r={min(a.x,b.x),min(a.y,b.y),max(a.x,b.x),max(a.y,b.y)};
        bool ok=r.right-r.left>40&&r.bottom-r.top>40;
        if(ok){area=r;if(FILE*f=_wfopen(ini.c_str(),L"w")){fprintf(f,"%ld %ld %ld %ld",r.left,r.top,r.right,r.bottom);fclose(f);}}
        DestroyWindow(h); if(ok){full=false;save();PostMessageW(win,WM_HOTKEY,1,0);} redraw(); return 0;}
    if(m==WM_KEYDOWN&&w==VK_ESCAPE) DestroyWindow(h);
    if(m==WM_DESTROY) sel=nullptr;
    return DefWindowProcW(h,m,w,l);
}
static int hit(LPARAM l){
    PointF p(GET_X_LPARAM(l)/ui,GET_Y_LPARAM(l)/ui);
    return B_AREA.Contains(p)?1:B_SCAN.Contains(p)?2:T_AUTO.Contains(p)?3:T_FULL.Contains(p)?4:0;
}
static LRESULT CALLBACK proc(HWND h,UINT m,WPARAM w,LPARAM l){
    if(taskbarMsg&&m==taskbarMsg){ addTray(); return 0; }   // проводник перезапустился
    switch(m){
    case WM_CLOSE: ShowWindow(h,SW_HIDE);
        if(!told){ told=true; nid.uFlags=NIF_INFO; wcscpy(nid.szInfoTitle,L"Сканер коллекций");
            wcscpy(nid.szInfo,L"Программа работает в трее. Выход — правой кнопкой по значку.");
            Shell_NotifyIconW(NIM_MODIFY,&nid); }
        return 0;
    case WM_TRAY: if(l==WM_LBUTTONUP||l==WM_LBUTTONDBLCLK) showWindow(); if(l==WM_RBUTTONUP) trayMenu(); return 0;
    case WM_APP+2: showWindow(); return 0;
    case WM_PAINT:{ PAINTSTRUCT ps; HDC dc=BeginPaint(h,&ps); RECT rc; GetClientRect(h,&rc);
        if(rc.right>0&&rc.bottom>0){ Bitmap back(rc.right,rc.bottom,PixelFormat32bppPARGB);
            { Graphics g(&back); g.ScaleTransform(ui,ui); paint(g); }
            Graphics(dc).DrawImage(&back,0,0,rc.right,rc.bottom); }
        EndPaint(h,&ps); return 0; }
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEMOVE:{ int n=hit(l); if(n!=hover){hover=n;redraw();}
        TRACKMOUSEEVENT t={sizeof(t),TME_LEAVE,h,0}; TrackMouseEvent(&t); return 0; }
    case WM_MOUSELEAVE: hover=0; redraw(); return 0;
    case WM_SETCURSOR: if(hover&&LOWORD(l)==HTCLIENT){SetCursor(LoadCursor(0,IDC_HAND));return TRUE;} break;
    case WM_MOUSEWHEEL: scroll=max(0,min(maxScroll(),scroll-GET_WHEEL_DELTA_WPARAM(w)/2)); redraw(); return 0;
    case WM_LBUTTONUP: switch(hit(l)){
        case 1: sel=CreateWindowExW(WS_EX_TOPMOST|WS_EX_LAYERED,L"sel",L"",WS_POPUP,0,0,GetSystemMetrics(SM_CXSCREEN),GetSystemMetrics(SM_CYSCREEN),h,0,0,0);
            SetLayeredWindowAttributes(sel,0,90,LWA_ALPHA);ShowWindow(sel,SW_SHOW);SetForegroundWindow(sel); break;
        case 2: scan(true); break;
        case 3: automatic=!automatic; nextScan=GetTickCount64()+SCAN_MS; save(); break;
        case 4: full=!full; save(); if(automatic) scan(true); break;
        } redraw(); return 0;
    case WM_HOTKEY: scan(true); return 0;
    case WM_TIMER:
        if(automatic&&!sel&&(full||!IsRectEmpty(&area))&&GetTickCount64()>=nextScan) scan(false);
        if(GetTickCount64()>=nextUpd) checkUpdate();
        if(pending&&!sel) relaunch();
        return 0;
    case WM_APP:{ updating=false;
        SYSTEMTIME t; GetLocalTime(&t); wchar_t s[80];
        if(w==update::UPDATED){ pending=true; updText=L"Обновление установлено, перезапуск…"; }
        else { swprintf(s,80,w==update::CURRENT?L"Версия актуальна • %02d:%02d":L"Обновление недоступно • %02d:%02d",t.wHour,t.wMinute); updText=s; }
        redraw(); return 0; }
    case WM_DESTROY: Shell_NotifyIconW(NIM_DELETE,&nid); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h,m,w,l);
}
int WINAPI wWinMain(HINSTANCE in,HINSTANCE,PWSTR args,int){
    SetProcessDPIAware();
    if(!wcsstr(args,L"--updated"))   // вторая копия не нужна: открываем уже запущенную
        if(HWND other=FindWindowW(L"rrs",nullptr)){ AllowSetForegroundWindow(ASFW_ANY); PostMessageW(other,WM_APP+2,0,0); return 0; }
    if(update::apply()&&update::restart(GetCommandLineW())) return 0;
    ULONG_PTR tok; GdiplusStartupInput gi; GdiplusStartup(&tok,&gi,nullptr);
    loadIcons(); loadLogo();
    ini=update::exePath()+L".area"; cfg=update::exePath()+L".cfg";
    if(FILE*f=_wfopen(ini.c_str(),L"r")){ if(fscanf(f,"%ld %ld %ld %ld",&area.left,&area.top,&area.right,&area.bottom)!=4) area={}; fclose(f);}
    if(FILE*f=_wfopen(cfg.c_str(),L"r")){ int x=1,y=0; if(fscanf(f,"%d %d",&x,&y)==2){automatic=x;full=y;} fclose(f);}
    HDC dc=GetDC(nullptr); ui=GetDeviceCaps(dc,LOGPIXELSX)/96.f; ReleaseDC(nullptr,dc);
    ui=min(ui,(GetSystemMetrics(SM_CYSCREEN)-110)/float(H));   // чтобы окно влезало в экран
    WNDCLASSW c={}; c.hInstance=in; c.lpfnWndProc=proc; c.lpszClassName=L"rrs"; c.hIcon=LoadIconW(in,MAKEINTRESOURCEW(1)); c.hCursor=LoadCursor(0,IDC_ARROW); RegisterClassW(&c);
    c.lpfnWndProc=selProc; c.lpszClassName=L"sel"; c.hbrBackground=(HBRUSH)GetStockObject(BLACK_BRUSH); c.hCursor=LoadCursor(0,IDC_CROSS); RegisterClassW(&c);
    DWORD st=WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX; RECT r={0,0,LONG(W*ui),LONG(H*ui)}; AdjustWindowRect(&r,st,FALSE);
    win=CreateWindowW(L"rrs",L"Сканер коллекций",st,100,40,r.right-r.left,r.bottom-r.top,0,0,in,0);
    BOOL dark=TRUE; DwmSetWindowAttribute(win,20,&dark,sizeof(dark));
    SetWindowDisplayAffinity(win,0x11);   // окно не попадает в захват и не распознаёт само себя
    nextScan=GetTickCount64()+2000; nextUpd=GetTickCount64()+UPD_MS;
    RegisterHotKey(win,1,0,VK_F6); SetTimer(win,1,1000,0);
    taskbarMsg=RegisterWindowMessageW(L"TaskbarCreated"); addTray();
    if(!wcsstr(args,L"--tray")) ShowWindow(win,SW_SHOW);
    MSG m; while(GetMessageW(&m,0,0,0)>0){TranslateMessage(&m);DispatchMessageW(&m);} return 0;
}
