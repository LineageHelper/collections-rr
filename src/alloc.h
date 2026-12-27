// Распределение найденных предметов по коллекциям: один предмет идёт только в одну готовую.
#pragma once
#include <vector>
struct Alloc { std::vector<int> got; std::vector<std::vector<int>> h; };   // всего по коллекции и по каждому предмету
static Alloc allocate(const std::vector<int>& have){
    const int n=sizeof(COLS)/sizeof(*COLS);
    Alloc a{std::vector<int>(n,0),std::vector<std::vector<int>>(n,std::vector<int>(4,0))};
    std::vector<int> left=have; std::vector<bool> done(n,false);
    for(int c=0;c<n;c++){   // сначала собираем полные: они забирают предметы себе
        bool full=true; for(int k=0;k<COLS[c].n;k++) if(left[COLS[c].item[k]]<COLS[c].qty[k]) full=false;
        if(!full) continue;
        done[c]=true; for(int k=0;k<COLS[c].n;k++){ left[COLS[c].item[k]]-=COLS[c].qty[k]; a.h[c][k]=COLS[c].qty[k]; a.got[c]+=COLS[c].qty[k]; }
    }
    for(int c=0;c<n;c++){ if(done[c]) continue;   // остальным — только то, что осталось
        for(int k=0;k<COLS[c].n;k++){ int v=left[COLS[c].item[k]]; if(v>COLS[c].qty[k]) v=COLS[c].qty[k]; a.h[c][k]=v; a.got[c]+=v; } }
    return a;
}
