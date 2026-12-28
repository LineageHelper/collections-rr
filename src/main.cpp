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
#include "count.h"
#include "alloc.h"
#include "update.hpp"
using namespace Gdiplus;

static const int N=sizeof(ITEMS)/sizeof(*ITEMS), NC=sizeof(COLS)/sizeof(*COLS);
static int memMin=5;   // сколько помнить пропавший из кадра предмет
static const ULONGLONG SCAN_MS=5*1000, UPD_MS=20*60*1000;
static const int LIST_Y=256,CARD=94,MIN_W=720,MIN_H=500;
static int W=760,H=700;   // размер клиентской области в логических пикселях

static HWND win,sel; static bool running=true; static int tab=0;   // 0 — фиолетовые, 1 — золотые
static std::vector<Sig> sigs; static std::vector<uint32_t> last; static std::wstring ini;
static Bitmap* thumb[N];
static std::vector<int> cur(N,0);          // что видно на последнем снимке
static std::vector<ULONGLONG> seen(N,0);   // когда предмет видели в последний раз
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
#include "popup.hpp"
static Bitmap* resImage(int id){
    HRSRC r=FindResourceW(nullptr,MAKEINTRESOURCEW(id),RT_RCDATA);
    HGLOBAL g=GlobalAlloc(GMEM_MOVEABLE,SizeofResource(nullptr,r));
    memcpy(GlobalLock(g),LockResource(LoadResource(nullptr,r)),SizeofResource(nullptr,r)); GlobalUnlock(g);
    IStream* st; CreateStreamOnHGlobal(g,TRUE,&st);
    Bitmap b(st); Bitmap* c=new Bitmap(b.GetWidth(),b.GetHeight(),PixelFormat32bppPARGB);
    { Graphics gr(c); gr.DrawImage(&b,0,0,b.GetWidth(),b.GetHeight()); }
    st->Release(); return c;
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
    RECT r={0,0,GetSystemMetrics(SM_CXSCREEN),GetSystemMetrics(SM_CYSCREEN)};
    Img m{r.right-r.left,r.bottom-r.top,{}}; m.p.resize(size_t(m.w)*m.h);
    HDC s=GetDC(nullptr),d=CreateCompatibleDC(s); HBITMAP b=CreateCompatibleBitmap(s,m.w,m.h); HGDIOBJ o=SelectObject(d,b);
    BitBlt(d,0,0,m.w,m.h,s,r.left,r.top,SRCCOPY); SelectObject(d,o);
    BITMAPINFO bi={{sizeof(BITMAPINFOHEADER),m.w,-m.h,1,32,BI_RGB}};
    GetDIBits(d,b,0,m.h,m.p.data(),&bi,DIB_RGB_COLORS); DeleteObject(b); DeleteDC(d); ReleaseDC(nullptr,s);
    return m;
}
static void redraw(){ InvalidateRect(win,nullptr,FALSE); }
// Память: пропавший из кадра предмет помнится ещё 5 минут, затем удаляется.
static void remember(){
    ULONGLONG now=GetTickCount64(); bool changed=false; int total=0;
    for(int i=0;i<N;i++){
        int v=have[i];
        if(cur[i]){v=cur[i];seen[i]=now;} else if(v&&now-seen[i]>=ULONGLONG(memMin)*60000) v=0;
        if(v!=have[i]){have[i]=v;changed=true;}
        total+=v;
    }
    found=total; if(changed) redraw();
}
static int got(int c,int& need);
static void popCheck(){
    if(!popOn||sel) return;
    ULONGLONG now=GetTickCount64(); std::vector<int> ready; bool due=false;
    for(int i=0;i<NC;i++){ int need; if(got(i,need)!=need) continue; ready.push_back(i);
        if(!popped[i]||now-popped[i]>=ULONGLONG(popEvery)*1000) due=true; }
    if(!due) return;
    for(int i:ready) popped[i]=now;
    popShow(ready);
}
static void forget(){ cur.assign(N,0); have.assign(N,0); last.clear(); found=0; unknownCells=0; }
static void scan(bool force){
    // Показ виден на снимках экрана, поэтому пока он открыт (и мгновение после) не сканируем:
    // иначе программа посчитает собственные значки или не увидит предметы под ними.
    if(pop||GetTickCount64()-popGone<300){ if(force){ last.clear(); nextScan=0; } return; }
    nextScan=GetTickCount64()+SCAN_MS;
    Img m=grab();
    if(force||m.p!=last){
        last=m.p; cur.assign(N,0); unknownCells=0; scanned=true;
        for(const Cell& c:cells(m)){
            POINT p={c.x+c.w/2,c.y+c.h/2};
            if(GetAncestor(WindowFromPoint(p),GA_ROOT)==win) continue;   // иконки в окне самой программы не считаем
            float sc; int i=best(cellSig(m,c),sigs,sc); if(i>=0){cur[i]+=cellCount(m,c);} else unknownCells++; }
        redraw();
    }
    remember();
    popCheck();
}

// Автозапуска больше нет: убираем запись, оставленную прошлыми версиями.
static void removeAutostart(){ RegDeleteKeyValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",L"CollectionScanner"); }
static void setRunning(bool on){
    if(running==on) return;
    running=on; if(on) scan(true); redraw();
}
static void showWindow(){ ShowWindow(win,IsIconic(win)?SW_RESTORE:SW_SHOW); SetForegroundWindow(win); }
static void addTray(){
    nid={}; nid.cbSize=sizeof(nid); nid.hWnd=win; nid.uID=1; nid.uFlags=NIF_MESSAGE|NIF_ICON|NIF_TIP;
    nid.uCallbackMessage=WM_TRAY;
    nid.hIcon=(HICON)LoadImageW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(1),IMAGE_ICON,GetSystemMetrics(SM_CXSMICON),GetSystemMetrics(SM_CYSMICON),0);
    wcscpy(nid.szTip,L"Сканер коллекций"); Shell_NotifyIconW(NIM_ADD,&nid);
}
static void popPreview(){
    std::vector<int> v; for(int i=0;i<NC;i++){int n; if(got(i,n)==n) v.push_back(i);}
    if(v.empty()) for(int i=0;i<NC;i++) if(COLS[i].gold==tab){v.push_back(i);break;}   // пример, пока готовых нет
    popShow(v);
}
static void trayMenu(){
    HMENU m=CreatePopupMenu(); POINT p; GetCursorPos(&p);
    AppendMenuW(m,MF_STRING,1,L"Открыть"); AppendMenuW(m,MF_STRING,2,running?L"Стоп":L"Старт");
    AppendMenuW(m,MF_STRING|(popOn?MF_CHECKED:0),5,L"Всплывающий показ коллекций"); AppendMenuW(m,MF_STRING,6,L"Показать сейчас");
    AppendMenuW(m,MF_SEPARATOR,0,nullptr); AppendMenuW(m,MF_STRING,3,L"Выход");
    SetForegroundWindow(win);
    int id=TrackPopupMenu(m,TPM_RETURNCMD|TPM_RIGHTBUTTON,p.x,p.y,0,win,nullptr); DestroyMenu(m);
    if(id==1) showWindow(); if(id==2) setRunning(!running); if(id==3) DestroyWindow(win);
    if(id==5){ popOn=!popOn; popSave(); if(!popOn&&pop) DestroyWindow(pop); }
    if(id==6) popPreview();
}
static int got(int c,int& need){ need=0; for(int k=0;k<COLS[c].n;k++) need+=COLS[c].qty[k]; return allocate(have).got[c]; }
static std::vector<int> visibleCols(){
    std::vector<int> v; for(int i=0;i<NC;i++){int n; got(i,n); if(COLS[i].gold==tab) v.push_back(i);}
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
    ACC(255,108,99,255),ACC2(255,132,124,255),GOLD(255,233,184,72),PURPLE(255,170,110,245),GREEN(255,72,208,140),RED(255,242,96,110),GRAY(255,32,36,47),ORANGE(255,255,150,60);

static const RectF B_START(16,76,120,42),B_STOP(144,76,120,42),B_TAB0(16,210,180,34),B_TAB1(204,210,180,34),B_GEAR(272,76,42,42),
    C_ON(32,190,420,32),B_EM(300,236,36,34),B_EP(440,236,36,34),B_DM(300,280,36,34),B_DP(440,280,36,34),
    B_MM(300,324,36,34),B_MP(440,324,36,34),
    B_SM(300,368,36,34),B_SP(440,368,36,34),
    B_POP(32,424,176,42),B_TEST(220,424,176,42),B_CLR(408,424,176,42);
static bool settings=false;
static void gear(Graphics& g,float cx,float cy,Color c,Color hole){
    SolidBrush b(c),h(hole);
    for(int i=0;i<8;i++){ GraphicsState s=g.Save(); g.TranslateTransform(cx,cy); g.RotateTransform(i*45.f); g.FillRectangle(&b,-2.5f,-12.f,5.f,7.f); g.Restore(s); }
    g.FillEllipse(&b,cx-8,cy-8,16.f,16.f); g.FillEllipse(&h,cx-3.5f,cy-3.5f,7.f,7.f);
}
static void paintSettings(Graphics& g){
    box(g,RectF(16,132,W-32,350),12,PANEL,LINE);
    text(g,L"Настройки показа",RectF(32,146,300,30),16,TXT,true);
    box(g,RectF(32,197,18,18),4,popOn?ACC:GRAY,popOn||hover==9?ACC:MUTED);
    if(popOn) text(g,L"✔",RectF(32,196,18,20),12,TXT,true,1);
    text(g,L"Показывать готовые коллекции",RectF(60,190,390,32),13,TXT);
    text(g,L"Повторять каждые",RectF(32,236,250,34),13,TXT);
    text(g,L"Длительность показа",RectF(32,280,250,34),13,TXT);
    text(g,std::to_wstring(popEvery)+L" сек",RectF(336,236,104,34),14,TXT,true,1);
    text(g,std::to_wstring(popSec)+L" сек",RectF(336,280,104,34),14,TXT,true,1);
    text(g,L"Помнить предметы",RectF(32,324,250,34),13,TXT);
    text(g,std::to_wstring(memMin)+L" мин",RectF(336,324,104,34),14,TXT,true,1);
    text(g,L"Размер показа",RectF(32,368,250,34),13,TXT);
    text(g,popScale?std::to_wstring(popScale)+L" %":std::wstring(L"Авто"),RectF(336,368,104,34),14,TXT,true,1);
    box(g,B_CLR,10,GRAY,hover==18?ACC2:LINE); text(g,L"Очистить память",B_CLR,13,TXT,true,1);
    const RectF* r[8]={&B_EM,&B_EP,&B_DM,&B_DP,&B_MM,&B_MP,&B_SM,&B_SP}; const int id[8]={10,11,12,13,16,17,19,20};
    for(int i=0;i<8;i++){ box(g,*r[i],8,GRAY,hover==id[i]?ACC2:LINE); text(g,i%2?L"+":L"−",*r[i],18,TXT,true,1); }
    box(g,B_POP,10,GRAY,hover==7?ACC2:LINE); text(g,L"Область показа",B_POP,13,TXT,true,1);
    box(g,B_TEST,10,GRAY,hover==8?ACC2:LINE); text(g,L"Проверить показ",B_TEST,13,TXT,true,1);
}
static void paint(Graphics& g){
    g.Clear(BG); g.SetSmoothingMode(SmoothingModeAntiAlias); g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);

    Alloc al=allocate(have); std::vector<int> v; if(!settings) v=visibleCols();
    int y=LIST_Y-scroll;
    for(int ci:v){
        const Col& c=COLS[ci]; int need,gt=got(ci,need); bool done=gt==need; Color tier=c.gold?GOLD:PURPLE;
        box(g,RectF(16,y,W-32,CARD-10),12,PANEL,done?GREEN:need-gt==1?ORANGE:LINE);
        box(g,RectF(28,y+10,88,18),9,Color(40,tier.GetR(),tier.GetG(),tier.GetB()));
        text(g,c.gold?L"ЗОЛОТАЯ":L"ФИОЛЕТОВАЯ",RectF(28,y+10,88,18),10,tier,true,1);
        float bar=W-368.f, chip=(W-56-12)/3.f;
        text(g,c.gold?L"$500 000":L"$150 000",RectF(126,y+9,86,20),12,tier,true);
        box(g,RectF(214,y+17,bar,5),2.5f,GRAY);
        if(gt) box(g,RectF(214,y+17,max(5.f,bar*gt/need),5),2.5f,done?GREEN:tier);
        text(g,done?L"✔ Готово":need-gt==1?L"Остался 1":std::to_wstring(gt)+L" из "+std::to_wstring(need),RectF(W-144.f,y+9,116,20),12,done?GREEN:need-gt==1?ORANGE:TXT,true,2);
        for(int k=0;k<c.n;k++){
            float x=28+k*(chip+6); int it=c.item[k],h=al.h[ci][k]; bool ok=h==c.qty[k]; bool miss=!done&&need-gt==1&&!ok;
            box(g,RectF(x,y+36,chip,40),8,GRAY,miss?ORANGE:Color(0,0,0,0));
            ImageAttributes at; ColorMatrix cm={{{1,0,0,0,0},{0,1,0,0,0},{0,0,1,0,0},{0,0,0,h?1.f:.28f,0},{0,0,0,0,1}}}; at.SetColorMatrix(&cm);
            g.DrawImage(thumb[it],RectF(x+4,y+40,32,32),0,0,64,64,UnitPixel,&at);
            text(g,ITEMS[it],RectF(x+40,y+36,chip-82,40),11,h?TXT:MUTED);
            text(g,std::to_wstring(h)+L"/"+std::to_wstring(c.qty[k]),RectF(x+chip-42,y+36,36,40),12,ok?GREEN:MUTED,true,2);
        }
        y+=CARD;
    }
    if(v.empty()&&!settings) text(g,scanned?L"Предметы из коллекций не найдены.\nОткрой инвентарь."
        :L"Открой инвентарь.\nЭкран сканируется сам раз в 5 секунд, пока нажат «Старт».",RectF(16,LIST_Y,W-32,200),15,MUTED,false,1);

    SolidBrush bg(BG); g.FillRectangle(&bg,0,0,W,LIST_Y);   // шапка поверх прокрутки
    g.DrawImage(logo,RectF(16,16,44,44));
    std::string ver=APP_VERSION;
    text(g,L"v"+std::wstring(ver.begin(),ver.end()),RectF(70,28,340,20),12,MUTED);
    text(g,updText,RectF(W-380.f,16,364,28),12,MUTED,false,2);
    box(g,B_START,10,running?GREEN:PANEL,hover==2?ACC:running?GREEN:LINE); text(g,L"▶  Старт",B_START,14,running?BG:TXT,true,1);
    box(g,B_STOP,10,running?PANEL:RED,hover==3?ACC:running?LINE:RED); text(g,L"■  Стоп",B_STOP,14,running?TXT:BG,true,1);
    box(g,B_GEAR,10,settings?ACC:PANEL,hover==15?ACC2:LINE); gear(g,B_GEAR.X+21,B_GEAR.Y+21,TXT,settings?ACC:PANEL);
    if(settings){ paintSettings(g); return; }
    box(g,B_TAB0,9,tab==0?ACC:PANEL,hover==4?ACC2:LINE); text(g,L"Фиолетовые",B_TAB0,13,TXT,true,1);
    box(g,B_TAB1,9,tab==1?ACC:PANEL,hover==5?ACC2:LINE); text(g,L"Золотые",B_TAB1,13,TXT,true,1);
    int ready=0; for(int i=0;i<NC;i++){int n; if(got(i,n)==n) ready++;}
    std::wstring val[3]={std::to_wstring(found),std::to_wstring(unknownCells),std::to_wstring(ready)};
    const wchar_t* cap[3]={L"Найдено предметов",L"Не распознано",L"Готовых коллекций"};
    float tile=(W-32-16)/3.f;
    for(int i=0;i<3;i++){ float x=16+i*(tile+8); box(g,RectF(x,132,tile,66),12,PANEL,LINE);
        text(g,val[i],RectF(x+12,136,tile-16,34),22,i==2&&ready?GREEN:TXT,true);
        text(g,cap[i],RectF(x+12,170,tile-16,20),11,MUTED); }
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
    pending=false; 
    std::wstring cmd=L"\""+update::exePath()+L"\" --updated"+(IsWindowVisible(win)?L"":L" --tray")+(running?L"":L" --stopped");
    if(update::restart(cmd)) DestroyWindow(win);
    else { updText=L"Обновлено — перезапусти программу"; redraw(); }
}
static POINT a,b; static bool drag;
static RECT dragRect(){ return {min(a.x,b.x),min(a.y,b.y),max(a.x,b.x),max(a.y,b.y)}; }
static void selPaint(HWND h){
    PAINTSTRUCT ps; HDC dc=BeginPaint(h,&ps); RECT rc; GetClientRect(h,&rc);
    { Bitmap back(rc.right,rc.bottom,PixelFormat32bppPARGB); Graphics g(&back);
      g.Clear(Color(255,0,0,0)); g.SetTextRenderingHint(TextRenderingHintAntiAlias);
      // подсказка — вверху по центру основного монитора
      float px=-float(GetSystemMetrics(SM_XVIRTUALSCREEN)),py=-float(GetSystemMetrics(SM_YVIRTUALSCREEN));
      text(g,L"Зажми левую кнопку мыши и растяни область показа. Esc или правая кнопка — отмена",
          RectF(px,py+24*ui,float(GetSystemMetrics(SM_CXSCREEN)),40*ui),20*ui,Color(255,255,255,255),true,1);
      if(drag){ RECT r=dragRect(); int w=r.right-r.left,hh=r.bottom-r.top;
          SolidBrush fill(ACC); g.FillRectangle(&fill,(INT)r.left,(INT)r.top,w,hh);
          Pen pen(Color(255,255,255,255),3*ui); g.DrawRectangle(&pen,(INT)r.left,(INT)r.top,w,hh);
          text(g,std::to_wstring(w)+L" × "+std::to_wstring(hh),RectF(float(r.left),float(r.top),max(float(w),160*ui),34*ui),18*ui,Color(255,255,255,255),true,1); }
      Graphics(dc).DrawImage(&back,0,0,rc.right,rc.bottom); }
    EndPaint(h,&ps);
}
static LRESULT CALLBACK selProc(HWND h,UINT m,WPARAM w,LPARAM l){
    POINT p={GET_X_LPARAM(l),GET_Y_LPARAM(l)};
    if(m==WM_PAINT){ selPaint(h); return 0; }
    if(m==WM_ERASEBKGND) return 1;
    if(m==WM_LBUTTONDOWN){a=b=p;drag=true;SetCapture(h);InvalidateRect(h,nullptr,FALSE);}
    if(m==WM_MOUSEMOVE&&drag){b=p;InvalidateRect(h,nullptr,FALSE);}
    if(m==WM_LBUTTONUP&&drag){drag=false;ReleaseCapture();b=p;
        RECT r=dragRect();
        if(r.right-r.left<=40||r.bottom-r.top<=40){ InvalidateRect(h,nullptr,FALSE); return 0; }   // просто щелчок — ждём, пока растянут
        OffsetRect(&r,GetSystemMetrics(SM_XVIRTUALSCREEN),GetSystemMetrics(SM_YVIRTUALSCREEN));
        popArea=r; popOn=true; popScale=0; popSave();
        DestroyWindow(h); popPreview(); redraw(); return 0;}
    if((m==WM_KEYDOWN&&w==VK_ESCAPE)||m==WM_RBUTTONUP){ DestroyWindow(h); return 0; }
    if(m==WM_DESTROY){ sel=nullptr; drag=false; }
    return DefWindowProcW(h,m,w,l);
}
static int hit(LPARAM l){
    PointF p(GET_X_LPARAM(l)/ui,GET_Y_LPARAM(l)/ui);
    if(B_START.Contains(p)) return 2;
    if(B_STOP.Contains(p)) return 3;
    if(B_GEAR.Contains(p)) return 15;
    if(!settings) return B_TAB0.Contains(p)?4:B_TAB1.Contains(p)?5:0;
    return B_POP.Contains(p)?7:B_TEST.Contains(p)?8:C_ON.Contains(p)?9:B_EM.Contains(p)?10:B_EP.Contains(p)?11:B_DM.Contains(p)?12:B_DP.Contains(p)?13:B_MM.Contains(p)?16:B_MP.Contains(p)?17:B_CLR.Contains(p)?18:B_SM.Contains(p)?19:B_SP.Contains(p)?20:0;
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
    case WM_SIZE:
        if(w!=SIZE_MINIMIZED){ W=int(LOWORD(l)/ui); H=int(HIWORD(l)/ui); scroll=min(scroll,maxScroll()); redraw(); }
        return 0;
    case WM_GETMINMAXINFO:{ RECT m2={0,0,LONG(MIN_W*ui),LONG(MIN_H*ui)}; AdjustWindowRect(&m2,WS_OVERLAPPEDWINDOW,FALSE);
        ((MINMAXINFO*)l)->ptMinTrackSize={m2.right-m2.left,m2.bottom-m2.top}; return 0; }
    case WM_MOUSEMOVE:{ int n=hit(l); if(n!=hover){hover=n;redraw();}
        TRACKMOUSEEVENT t={sizeof(t),TME_LEAVE,h,0}; TrackMouseEvent(&t); return 0; }
    case WM_MOUSELEAVE: hover=0; redraw(); return 0;
    case WM_SETCURSOR: if(hover&&LOWORD(l)==HTCLIENT){SetCursor(LoadCursor(0,IDC_HAND));return TRUE;} break;
    case WM_MOUSEWHEEL: scroll=max(0,min(maxScroll(),scroll-GET_WHEEL_DELTA_WPARAM(w)/2)); redraw(); return 0;
    case WM_LBUTTONUP: switch(hit(l)){
        case 7: if(pop) DestroyWindow(pop); sel=CreateWindowExW(WS_EX_TOPMOST|WS_EX_LAYERED|WS_EX_TOOLWINDOW,L"sel",L"",WS_POPUP,GetSystemMetrics(SM_XVIRTUALSCREEN),GetSystemMetrics(SM_YVIRTUALSCREEN),
                GetSystemMetrics(SM_CXVIRTUALSCREEN),GetSystemMetrics(SM_CYVIRTUALSCREEN),h,0,0,0);
            SetLayeredWindowAttributes(sel,0,140,LWA_ALPHA);ShowWindow(sel,SW_SHOW);SetForegroundWindow(sel); break;
        case 8: popPreview(); break;
        case 15: settings=!settings; break;
        case 9: popOn=!popOn; popSave(); if(!popOn&&pop) DestroyWindow(pop); break;
        case 10: popEvery=max(30,popEvery-30); popSave(); break;
        case 11: popEvery=min(36000,popEvery+30); popSave(); break;
        case 12: popSec=max(1,popSec-1); popSave(); break;
        case 13: popSec=min(30,popSec+1); popSave(); break;
        case 16: memMin=max(1,memMin-1); popSave(); break;
        case 17: memMin=min(60,memMin+1); popSave(); break;
        case 18: forget(); break;
        // из «Авто» любая кнопка даёт 100 %, ниже 50 % — снова «Авто»; каждое изменение сразу показывается на экране
        case 19: popScale=!popScale?100:popScale<=50?0:popScale-25; popSave(); popPreview(); break;
        case 20: popScale=popScale?min(300,popScale+25):100; popSave(); popPreview(); break;
        case 2: setRunning(true); break;
        case 3: setRunning(false); break;
        case 4: tab=0; scroll=0; break;
        case 5: tab=1; scroll=0; break;
        } redraw(); return 0;
    case WM_TIMER:
        if(running&&!sel&&GetTickCount64()>=nextScan) scan(false);   // весь экран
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
    loadIcons(); loadLogo(); popLoad();
    for(int i=0;i<N;i++) full64[i]=resImage(300+i);
    removeAutostart();
    HDC dc=GetDC(nullptr); ui=GetDeviceCaps(dc,LOGPIXELSX)/96.f; ReleaseDC(nullptr,dc);
    ui=min(ui,(GetSystemMetrics(SM_CYSCREEN)-110)/float(H));   // чтобы окно влезало в экран
    WNDCLASSW c={}; c.hInstance=in; c.lpfnWndProc=proc; c.lpszClassName=L"rrs"; c.hIcon=LoadIconW(in,MAKEINTRESOURCEW(1)); c.hCursor=LoadCursor(0,IDC_ARROW); RegisterClassW(&c);
    c.lpfnWndProc=selProc; c.lpszClassName=L"sel"; c.hbrBackground=(HBRUSH)GetStockObject(BLACK_BRUSH); c.hCursor=LoadCursor(0,IDC_CROSS); RegisterClassW(&c);
    WNDCLASSW pc={}; pc.hInstance=in; pc.lpfnWndProc=popProc; pc.lpszClassName=L"rrpop"; RegisterClassW(&pc);
    DWORD st=WS_OVERLAPPEDWINDOW; RECT r={0,0,LONG(W*ui),LONG(H*ui)}; AdjustWindowRect(&r,st,FALSE);
    win=CreateWindowW(L"rrs",L"Сканер коллекций",st,100,40,r.right-r.left,r.bottom-r.top,0,0,in,0);
    BOOL dark=TRUE; DwmSetWindowAttribute(win,20,&dark,sizeof(dark));
    nextScan=GetTickCount64()+2000; nextUpd=GetTickCount64()+UPD_MS;
    running=!wcsstr(args,L"--stopped"); SetTimer(win,1,1000,0);
    taskbarMsg=RegisterWindowMessageW(L"TaskbarCreated"); addTray();
    if(!wcsstr(args,L"--tray")) ShowWindow(win,SW_SHOW);
    MSG m; while(GetMessageW(&m,0,0,0)>0){TranslateMessage(&m);DispatchMessageW(&m);} return 0;
}
