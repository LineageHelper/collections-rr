// Читает количество на стопке — белые цифры в правом нижнем углу ячейки.
#pragma once
#include "match.h"
#include "digits.h"

static int cellCount(const Img& m,const Cell& c){
    const int x0=c.x+c.w*30/100, y0=c.y+c.h*62/100, w=c.x+c.w-x0-1, h=c.y+c.h-y0-1;
    if(w<8||h<8) return 1;
    // яркость белого: светлые и почти бесцветные точки
    std::vector<int> v(size_t(w)*h,0);
    for(int y=0;y<h;y++) for(int x=0;x<w;x++){
        uint32_t p=m.p[(y0+y)*m.w+x0+x]; int r=ch(p,2),g=ch(p,1),b=ch(p,0);
        int lo=std::min(r,std::min(g,b)),hi=std::max(r,std::max(g,b));
        if(hi-lo<60) v[y*w+x]=lo;
    }
    struct Blob{int x0,y0,x1,y1,id;};
    std::vector<int> mark(v.size(),0),st; std::vector<Blob> blobs;
    for(int s=0;s<(int)v.size();s++){
        if(v[s]<150||mark[s]) continue;
        Blob bl{w,h,0,0,(int)blobs.size()+1}; st={s}; mark[s]=bl.id;
        while(!st.empty()){ int p=st.back(); st.pop_back(); int x=p%w,y=p/w;
            bl.x0=std::min(bl.x0,x); bl.x1=std::max(bl.x1,x); bl.y0=std::min(bl.y0,y); bl.y1=std::max(bl.y1,y);
            const int nx[4]={x-1,x+1,x,x},ny[4]={y,y,y-1,y+1};
            for(int k=0;k<4;k++){ if(nx[k]<0||ny[k]<0||nx[k]>=w||ny[k]>=h) continue; int q=ny[k]*w+nx[k];
                if(v[q]>=150&&!mark[q]){mark[q]=bl.id;st.push_back(q);} }
        }
        blobs.push_back(bl);
    }
    struct Digit{int x0,x1,y1,hh,d;}; std::vector<Digit> found;
    for(const Blob& bl:blobs){
        int bw=bl.x1-bl.x0+1,bh=bl.y1-bl.y0+1;
        if(bh<c.h*0.12f||bh>c.h*0.27f||bw>bh*0.9f||bw*6<bh) continue;
        if(bl.y1>=h-1||bl.y0==0||c.y+c.h-(y0+bl.y1)>c.h*0.2f) continue;   // цифры стоят у нижнего края
        float cell[160];
        for(int j=0;j<16;j++) for(int i=0;i<10;i++){           // усреднение блока в сетку 10x16
            float sum=0; const int S=4;
            for(int sy=0;sy<S;sy++) for(int sx=0;sx<S;sx++){
                int x=bl.x0+int((i+(sx+0.5f)/S)*bw/10), y=bl.y0+int((j+(sy+0.5f)/S)*bh/16);
                sum+=v[y*w+x];
            }
            cell[j*10+i]=sum/(S*S);
        }
        float best=0.6f; int digit=-1;
        for(int d=0;d<10;d++){
            float ratio=std::fabs(std::log((float(bw)/bh)/DIGIT_ASPECT[d]));
            if(ratio>0.45f) continue;
            double ma=0,mb=0; for(int k=0;k<160;k++){ma+=cell[k];mb+=DIGITS[d][k];} ma/=160; mb/=160;
            double ab=0,aa=0,bb=0; for(int k=0;k<160;k++){double p=cell[k]-ma,q=DIGITS[d][k]-mb; ab+=p*q;aa+=p*p;bb+=q*q;}
            float score=float(ab/std::sqrt(aa*bb+1e-9))-0.25f*ratio;
            if(score>best){best=score;digit=d;}
        }
        if(digit>=0) found.push_back({bl.x0,bl.x1,bl.y1,bh,digit});
    }
    if(found.empty()) return 1;
    std::sort(found.begin(),found.end(),[](const Digit&a,const Digit&b){return a.x0>b.x0;});
    // берём цепочку цифр от правого края: одна высота, одна строка, без больших разрывов
    Digit last=found[0];
    if(w-last.x1>c.w*0.22f) return 1;
    int value=last.d,mul=10;
    for(size_t i=1;i<found.size()&&mul<=1000;i++){
        const Digit& d=found[i];
        if(std::abs(d.y1-last.y1)>2||std::abs(d.hh-last.hh)>2||last.x0-d.x1>last.hh/2) continue;
        value+=d.d*mul; mul*=10; last=d;
    }
    return value>0?value:1;
}
