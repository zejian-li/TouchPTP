#pragma once
// Include after the host's ULONG and BOOLEAN declarations.
// Coordinates are normalized to 0..65535. Count includes released contacts.
struct TP_FINGER {
    ULONG id, x, y;
    BOOLEAN down, confident;
};
struct TP_FRAME {
    ULONG count;
    TP_FINGER fingers[16];
    // Retain every raw bit for frame matching. Routing never assumes that
    // an unlabelled counter is in Precision Touchpad time units.
    ULONG scan;
    BOOLEAN hasScan, useSensorTime;
};
