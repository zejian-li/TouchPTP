#include "PowerPolicy.h"
#include <cassert>
#include <cstdio>

int main() {
    using namespace PowerPolicy;
    static_assert(heartbeatMs==400);
    Need n{false,false,false,false,false,true};
    unsigned transitions=0, period=0;
    Clock c;
    auto schedule=[&](unsigned ms){ ++transitions;period=ms;return true; };
    auto set=[&](){assert(c.set(choose(n),schedule));assert(period==c.interval);};
    n.taskPending=true;
    set();assert(period==400);
    n.taskPending=false;
    set();assert(period==0);
    for(unsigned i=0;i<9000;++i) set();
    assert(transitions==2);
    n.minimized=false;
    set();assert(period==1000);
    n.routing=true;
    set();assert(period==400);
    n.minimized=true;
    for(unsigned i=0;i<9000;++i) set();
    assert(transitions==4);
    n.routing=false;
    set();assert(period==0);
    n.trayRecovery=true;
    set();assert(period==400);
    n.trayRecovery=false;
    n.disconnected=true;
    set();assert(period==4000);
    n.sessionPaused=true;
    set();assert(period==0);
    n.sessionPaused=false;
    n.disconnected=false;
    set();assert(period==0);
    assert(!c.set(heartbeatMs,[](unsigned){return false;}));
    assert(c.interval==0);
    for(unsigned i=0;i<64;i++){
        Need m{bool(i&1),bool(i&2),bool(i&4),bool(i&8),bool(i&16),bool(i&32)};
        if(m.routing || m.taskPending) assert(choose(m)==heartbeatMs);
        if(choose(m)==0) assert(!m.routing && !m.taskPending && (m.sessionPaused ||
            (m.minimized && !m.trayRecovery && !m.disconnected)));
    }
    puts("PASS all 64 power policy combinations, stable timers and failed restart");
}
