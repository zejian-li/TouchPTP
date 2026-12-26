#pragma once
#include "TouchFrame.h"

// Embed one normalized axis in a square of side max(width10,height10).
// The physical offset is half the unused space. Round once, combining
// that offset with the scale. All lengths are in tenths of a millimetre.
// For 0 < span <= side <= 32767 and value <= 65535 the largest numerator
// is 2*32767*65535 + 32767, within the range of an unsigned 32-bit ULONG.
constexpr ULONG TpSquareAxis(ULONG value, ULONG span, ULONG side) {
    return span==side ? value :
        ((side-span)*65535u + 2u*span*value + side) / (2u*side);
}

// After the fixed mounting transform, the active area is width10 x
// height10. Center that rectangle in the static VHF square BEFORE rotation.
// The controller translates the Windows angle to the 3.3.1 wire convention.
// Keep one frame of reference for all packets and lifts in a gesture.
struct TP_ROTATION {
    UCHAR requested, gesture;
    void begin(bool idle) { if(idle) gesture=requested; }
    void apply(TP_FRAME& frame, USHORT width10, USHORT height10) const {
        // TpVhfInit validates both lengths before the filter can be enabled.
        if(frame.count>16 || !width10 || !height10 || width10>32767 || height10>32767) return;
        const ULONG side=width10>height10 ? width10 : height10;
        for(ULONG i=0;i<frame.count;++i) {
            TP_FINGER& f=frame.fingers[i];
            // Leave malformed coordinates for the report validator to reject.
            if(f.x>65535u || f.y>65535u) continue;
            const ULONG x=TpSquareAxis(f.x,width10,side);
            const ULONG y=TpSquareAxis(f.y,height10,side);
            switch(gesture) {
                case 1: f.x=y;        f.y=65535u-x; break;
                case 2: f.x=65535u-x; f.y=65535u-y; break;
                case 3: f.x=65535u-y; f.y=x;        break;
                default:f.x=x;        f.y=y;        break;
            }
        }
    }
};
