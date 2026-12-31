#include "meter.h"
#include <cassert>
using namespace meter;
int main(){
    Stats s;
    for(int i=1;i<=100;i++)s.add(i);
    assert(s.percentile(.95)==95&&s.percentile(.99)==99);
    assert(std::abs(s.fps()-1000./50.5)<1e-6);
    Frame a{};a.focus=1;a.t=1;a.sequence=1;auto b=a;b.t+=16000;++b.sequence;
    assert(classify({},a)==First&&classify(a,b)==Good);
    ++b.sequence;assert(classify(a,b)==Lost);--b.sequence;
    b.t+=500000;assert(classify(a,b)==Gap);
    ++b.id;assert(classify(a,b)==Recreated);
    b.focus=0;assert(classify(a,b)==Background);
    puts("PASS Meter percentiles, foreground, missing samples and swapchain boundaries");
}
