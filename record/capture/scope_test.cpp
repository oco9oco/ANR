#include "scope.h"
#include <cassert>
#include <cstdio>
using namespace scope;
static Frame f;
static Panels p;
int main(){
    for(int t: {0,20,80,190}){
        demo(f,t);p.render(f,1.5f);
        assert(p.changed==67*79);
        for(int i=0;i<N;i++)assert((p.img[3][i]==0xffa43a)==(f.data[i].r>1));
    }
    for(int i=0;i<N;i++){
        auto& s=f.data[i];
        s.z=(i%101)*.01f;s.x=4+10*s.z;s.y=8+float(i/W)*.1f;
    }
    p.render(f,1);assert(!p.changed);
    f.data[99].x=NAN;f.data[182].r=INFINITY;
    p.render(f,1);
    assert(normZ(.1f,true)<normZ(.8f,true));
    assert(normZ(.1f,false)>normZ(.8f,false));
    puts("PASS: four panel transform, translation, depth flow, moving rectangle, reversed Z, nonfinite values");
}
