// Поиск ячеек редких предметов по цвету фона и сравнение с картинками (без Windows).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
struct Img { int w, h; std::vector<uint32_t> p; };          // 0xAARRGGBB
struct Sig { float v[32*32*3]; float aspect; };
static inline int ch(uint32_t c,int k){return (c>>(k*8))&255;}
static inline bool rare(uint32_t c){
    int r=ch(c,2),g=ch(c,1),b=ch(c,0);
    bool purple = b>50 && r>g*1.15f && b>g*1.25f;
    bool gold = r>50 && g>40 && b<g*0.65f && r>=g*0.95f && r<g*1.6f;
    return purple||gold;
}
// рамка предмета внутри картинки, приведённая к 32x32
static Sig sig(const Img& m){
    int x0=m.w,y0=m.h,x1=0,y1=0;
    for(int y=0;y<m.h;y++) for(int x=0;x<m.w;x++) if(m.p[y*m.w+x]>>24){x0=std::min(x0,x);x1=std::max(x1,x);y0=std::min(y0,y);y1=std::max(y1,y);}
    Sig s{}; if(x1<=x0||y1<=y0) return s;
    int w=x1-x0+1,h=y1-y0+1; s.aspect=float(w)/h; double sum=0,sq=0;
    for(int j=0;j<32;j++) for(int i=0;i<32;i++){
        int ax=x0+i*w/32,bx=std::max(ax+1,x0+(i+1)*w/32),ay=y0+j*h/32,by=std::max(ay+1,y0+(j+1)*h/32);
        for(int k=0;k<3;k++){ float a=0; for(int y=ay;y<by;y++) for(int x=ax;x<bx;x++){uint32_t c=m.p[y*m.w+x]; if(c>>24) a+=ch(c,k);}
            a/=(bx-ax)*(by-ay); s.v[(j*32+i)*3+k]=a; sum+=a; sq+=a*a; }
    }
    float mean=float(sum/3072), dev=float(std::sqrt(std::max(1.0,sq/3072-mean*mean)));
    for(float& v:s.v) v=(v-mean)/dev;
    return s;
}
struct Cell { int x,y,w,h; };
static std::vector<Cell> cells(const Img& m){
    std::vector<uint8_t> mask(m.p.size()); for(size_t i=0;i<mask.size();i++) mask[i]=rare(m.p[i]);
    std::vector<Cell> out; std::vector<int> st;
    for(int s=0;s<(int)mask.size();s++){ if(mask[s]!=1) continue;
        st={s}; mask[s]=2; int x0=m.w,y0=m.h,x1=0,y1=0,n=0;
        while(!st.empty()){int p=st.back();st.pop_back(); int x=p%m.w,y=p/m.w; n++;
            x0=std::min(x0,x);x1=std::max(x1,x);y0=std::min(y0,y);y1=std::max(y1,y);
            const int nx[4]={x-1,x+1,x,x},ny[4]={y,y,y-1,y+1};
            for(int k=0;k<4;k++) if(nx[k]>=0&&ny[k]>=0&&nx[k]<m.w&&ny[k]<m.h&&mask[ny[k]*m.w+nx[k]]==1){mask[ny[k]*m.w+nx[k]]=2;st.push_back(ny[k]*m.w+nx[k]);}
        }
        int w=x1-x0+1,h=y1-y0+1;
        if(w>=40&&w<=200&&h>=w*0.85&&h<=w*1.15&&n>w*h*0.3) out.push_back({x0,y0,w,h});
    }
    return out;
}
// всё, что заметно отличается от фона ячейки
static Sig cellSig(const Img& m,const Cell& c){
    Img o{c.w,c.h,std::vector<uint32_t>(size_t(c.w)*c.h,0)};
    int e=c.w/16+1;
    for(int y=e;y<c.h-e;y++){
        uint32_t bg=m.p[(c.y+y)*m.w+c.x+e];                  // фон берём у края той же строки
        for(int x=e;x<c.w-e;x++){
            if(x>c.w*0.55&&y>c.h*0.74) continue;              // число предметов в углу
            uint32_t p=m.p[(c.y+y)*m.w+c.x+x]; int d=0; for(int k=0;k<3;k++) d+=std::abs(ch(p,k)-ch(bg,k));
            if(d>45) o.p[y*c.w+x]=p|0xFF000000u;
        }
    }
    return sig(o);
}
static int best(const Sig& s,const std::vector<Sig>& t,float& score){
    int id=-1; score=0.55f;                                   // порог уверенности
    for(size_t i=0;i<t.size();i++){
        if(std::fabs(std::log((s.aspect+0.01f)/(t[i].aspect+0.01f)))>0.35f) continue;
        float c=0; for(int k=0;k<3072;k++) c+=s.v[k]*t[i].v[k]; c/=3072;
        if(c>score){score=c;id=int(i);}
    }
    return id;
}
