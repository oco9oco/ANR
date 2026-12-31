#include "warp.h"
#include <cassert>
using namespace warp;
int main(){
    QueueInfo q;
    assert(chooseQueue(q,true,true,0)==UnknownQueue);
    q.family=2;q.flags=6;
    assert(chooseQueue(q,true,false,0)==NoGraphics);
    assert(chooseQueue(q,false,true,0)==NoGraphics);
    assert(chooseQueue(q,true,true,0)==MissingWait);
    q.waits=1;
    assert(chooseQueue(q,true,true,0)==Running&&q.work==0&&q.route==Bridge);
    q=QueueInfo{};q.family=1;q.flags=7;
    assert(chooseQueue(q,false,false,-1)==Running&&q.work==1&&q.route==Direct);
    puts("PASS queue lookup, direct graphics, graphics bridge and bypass guards");
    History h; Config c;
    for(int i=0;i<2000;i++)h.add({1000000+i*1000,1,-2});
    auto r=h.read(2999500,c,16.f/9);
    assert(r.dx==5&&r.dy==-10&&r.oldInput==2994000&&r.newInput==2999000);
    assert(r.p.yaw>0&&r.p.pitch<0&&r.p.tx>r.p.ty);
    c.invert=1;assert(h.read(2999500,c,1).p.pitch>0);
    assert(!h.read(3100000,c,1).dx);
    h.add({3000000,9999,9999});assert(h.read(3000100,c,1).p.yaw<.027);
    Record a{};a.input=r;a.readyMs=2;
    assert(a.age()==7.5);a.applied=1;assert(a.age()==2.5);
    Stats s;for(int i=0;i<90;i++)s.add(a,1000./90);
    assert(std::abs(s.fps()-90)<.001&&s.age==225);
    puts("PASS Warp ring, input cutoff, sign, clamp, age and FPS");
}
