#include "../windows-client/au_queue.hpp"
#include <cassert>
#include <iostream>
using namespace wxrd;
int main(){
    const Bytes idr{0,0,1,0x67,0,0,1,0x68,0,0,1,0x65,0x88},p{0,0,1,0x41,0x80};
    AuQueue q;assert(!q.push(p));assert(q.push(idr));assert(q.pop().reset);
    for(size_t i=0;i<AuQueue::capacity;++i)assert(q.push(p));
    assert(!q.push(p)&&q.empty());assert(!q.push(p));
    assert(q.push(idr));assert(q.push(p));
    auto a=q.pop();assert(a.reset&&a.bytes==idr);assert(!q.pop().reset&&q.empty());
    assert(q.dropped()==AuQueue::capacity+3);
    Bytes large(16*1024*1024,1);assert(q.push(large));assert(q.push(large));assert(!q.push(p)&&q.empty());
    auto g=Viewport::gesture(800,400,1600,800,1,0,0,200,100,200,100,2);
    auto v=Viewport::fit(800,400,1600,800,g[0],g[1],g[2]);auto pt=v.point(200,100);
    assert(g[0]==2&&pt[0]==16384&&pt[1]==16384);
    std::cout<<"AU overflow, IDR resync, byte limit and cursor-anchored zoom passed\n";
}
