#include "SwitchState.h"
#include <assert.h>
#include <stdio.h>
int main() {
    SwitchState s;
    assert(!s.on() && !s.kernel());
    s.surface();
    assert(s.on() && !s.kernel() && !s.timedOut(222000));
    s.direct();
    s.activated(3000);
    assert(s.kernel() && s.seconds(3000)==15 && s.seconds(3001)==15 && s.seconds(4000)==14);
    assert(!s.confirm(3500,0));
    assert(s.seconds(17999)==1 && s.timedOut(18000) && !s.confirm(18000,3));
    s.direct(); assert(!s.on() && !s.verified);
    s.activated(45000); assert(s.confirm(46500, 20));
    assert(s.verified && !s.timedOut(100000));
    s.direct(); s.activated(110000); assert(s.mode==SwitchState::Mode::Driver);
    s.reset(); assert(!s.on() && !s.verified);
    s.activated(0x100000000ULL); assert(s.timedOut(0x100000000ULL+15000));
    puts("SwitchTests passed");
}
