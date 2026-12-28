// Всплывающий показ готовых коллекций: значки без фона поверх всех окон.
#pragma once
static RECT popArea; static bool popOn=true; static int popEvery=300, popSec=3;
static std::wstring popIni;
static Bitmap* full64[N];                    // значки в исходном размере
static std::vector<ULONGLONG> popped(NC,0);  // когда коллекцию показывали
static HWND pop;
static int popScale=0;          // размер показа в процентах; 0 — «Авто», по выбранной области
static ULONGLONG popGone=0;     // когда всплывающее окно закрылось

static void popSave(){ if(FILE*f=_wfopen(popIni.c_str(),L"w")){
    fprintf(f,"%ld %ld %ld %ld %d %d %d 2 %d %d",popArea.left,popArea.top,popArea.right,popArea.bottom,popEvery,popSec,popOn?1:0,memMin,popScale); fclose(f);} }
static void popLoad(){
    popIni=update::exePath()+L".popup";
    if(FILE*f=_wfopen(popIni.c_str(),L"r")){ RECT r={}; int m=300,s=3,on=1,fmt=0,mem=5,sc=0;
        int n=fscanf(f,"%ld %ld %ld %ld %d %d %d %d %d %d",&r.left,&r.top,&r.right,&r.bottom,&m,&s,&on,&fmt,&mem,&sc); fclose(f);
        if(n>=10&&sc>=50&&sc<=300) popScale=sc;
        if(n>=4) popArea=r; if(n>=9&&mem>=1&&mem<=60) memMin=mem; if(n>=8&&m>0) popEvery=m; if(n>=6&&s>0&&s<=60) popSec=s; if(n>=7) popOn=on!=0; if(n<8) popSave(); }   // старый файл: там были минуты
    else popSave();
}
static LRESULT CALLBACK popProc(HWND h,UINT m,WPARAM w,LPARAM l){
    if(m==WM_TIMER){ DestroyWindow(h); return 0; }
    if(m==WM_DESTROY){ pop=nullptr; popGone=GetTickCount64(); }
    return DefWindowProcW(h,m,w,l);
}
// строка: подпись сверху, под ней предметы коллекции
static void popDraw(Graphics& g,const std::vector<int>& list){
    const float ROW=128, CELL=96;
    for(size_t r=0;r<list.size();r++){
        const Col& c=COLS[list[r]]; float y=r*ROW; Color tier=c.gold?Color(255,255,200,60):Color(255,190,110,255);
        { GraphicsPath p; FontFamily seg(L"Segoe UI"); const FontFamily* ff=seg.IsAvailable()?&seg:FontFamily::GenericSansSerif(); std::wstring s=c.gold?L"Готово • $500 000":L"Готово • $150 000";
          StringFormat sf; sf.SetAlignment(StringAlignmentCenter);
          p.AddString(s.c_str(),-1,ff,FontStyleBold,19,RectF(0,y,CELL*4,26),&sf);
          Pen pen(Color(230,0,0,0),4); pen.SetLineJoin(LineJoinRound); g.DrawPath(&pen,&p); SolidBrush b(tier); g.FillPath(&b,&p); }
        float x0=(CELL*4-CELL*c.n)/2;
        for(int k=0;k<c.n;k++){
            Bitmap* b=full64[c.item[k]]; float s=80.f/max(b->GetWidth(),b->GetHeight()),w=b->GetWidth()*s,h=b->GetHeight()*s;
            float x=x0+k*CELL+(CELL-w)/2, iy=y+34+(80-h)/2;
            // свечение: цветной силуэт значка, смещённый по кругу
            ImageAttributes at; ColorMatrix cm={{{0,0,0,0,0},{0,0,0,0,0},{0,0,0,0,0},{0,0,0,.16f,0},
                {tier.GetR()/255.f,tier.GetG()/255.f,tier.GetB()/255.f,0,1}}}; at.SetColorMatrix(&cm);
            for(float d=2;d<=6;d+=2) for(int a=0;a<12;a++){ float an=a*6.2832f/12;
                g.DrawImage(b,RectF(x+d*cosf(an),iy+d*sinf(an),w,h),0,0,(REAL)b->GetWidth(),(REAL)b->GetHeight(),UnitPixel,&at); }
            g.DrawImage(b,RectF(x,iy,w,h));
            if(c.qty[k]>1){ Font f(L"Segoe UI",18,FontStyleBold,UnitPixel); SolidBrush sh(Color(255,0,0,0)),wh(Color(255,255,255,255));
                std::wstring q=L"x"+std::to_wstring(c.qty[k]);
                g.DrawString(q.c_str(),-1,&f,PointF(x+w-20,iy+h-20),&sh); g.DrawString(q.c_str(),-1,&f,PointF(x+w-22,iy+h-22),&wh); }
        }
    }
}
static void popShow(const std::vector<int>& list){
    if(list.empty()) return;
    if(pop) DestroyWindow(pop);
    RECT a=popArea;
    int sw=GetSystemMetrics(SM_CXSCREEN),sh=GetSystemMetrics(SM_CYSCREEN);
    if(IsRectEmpty(&a)) a={sw/2-250,60,sw/2+250,60+sh/2};   // место не выбрано — сверху по центру
    // все строки вписываются в выбранную область; если их много — в несколько столбцов
    float aw=float(a.right-a.left),ah=float(a.bottom-a.top); int n=int(list.size()),cols=1; float k=0;
    for(int c=1;c<=n;c++){ int rows=(n+c-1)/c; float z=min(aw/(384.f*c),ah/(128.f*rows)); if(z>k){k=z;cols=c;} }
    k=min(k,2.5f);
    if(popScale){   // размер задан вручную, но не больше экрана
        int rr=(n+cols-1)/cols; k=min(popScale/100.f,min(sw/(384.f*cols),sh/(128.f*rr))); }
    int rows=(n+cols-1)/cols, w=max(1,int(384*cols*k)), h=max(1,int(128*rows*k));
    BITMAPINFO bi={{sizeof(BITMAPINFOHEADER),w,-h,1,32,BI_RGB}}; void* bits=nullptr;
    HDC s=GetDC(nullptr),d=CreateCompatibleDC(s);
    HBITMAP bm=CreateDIBSection(s,&bi,DIB_RGB_COLORS,&bits,nullptr,0); HGDIOBJ old=SelectObject(d,bm);
    { Bitmap surf(w,h,w*4,PixelFormat32bppPARGB,(BYTE*)bits); Graphics g(&surf);
      g.SetSmoothingMode(SmoothingModeAntiAlias); g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
      for(int c=0;c<cols;c++){ std::vector<int> part; for(int r=0;r<rows&&c*rows+r<n;r++) part.push_back(list[c*rows+r]);
          g.ResetTransform(); g.ScaleTransform(k,k); g.TranslateTransform(384.f*c,0); popDraw(g,part); } }
    pop=CreateWindowExW(WS_EX_TOPMOST|WS_EX_LAYERED|WS_EX_TRANSPARENT|WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"rrpop",L"",WS_POPUP,0,0,w,h,0,0,0,0);
    POINT dst={a.left+(a.right-a.left-w)/2,a.top+(a.bottom-a.top-h)/2},src={0,0};
    // крупный показ не должен уезжать за край экрана
    int vx=GetSystemMetrics(SM_XVIRTUALSCREEN),vy=GetSystemMetrics(SM_YVIRTUALSCREEN);
    dst.x=max((LONG)vx,min(dst.x,(LONG)(vx+GetSystemMetrics(SM_CXVIRTUALSCREEN)-w)));
    dst.y=max((LONG)vy,min(dst.y,(LONG)(vy+GetSystemMetrics(SM_CYVIRTUALSCREEN)-h))); SIZE sz={w,h}; BLENDFUNCTION bf={AC_SRC_OVER,0,255,AC_SRC_ALPHA};
    UpdateLayeredWindow(pop,s,&dst,&sz,d,&src,0,&bf,ULW_ALPHA);
    ShowWindow(pop,SW_SHOWNOACTIVATE); SetTimer(pop,1,popSec*1000,nullptr);
    SelectObject(d,old); DeleteObject(bm); DeleteDC(d); ReleaseDC(nullptr,s);
}
