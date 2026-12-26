#pragma once
// Intervals are controller work, never digitizer sampling intervals.
namespace PowerPolicy {
constexpr unsigned heartbeatMs=400;
constexpr unsigned directMs=1000;
constexpr unsigned retryMs=4000;
struct Need {
    bool routing, taskPending, sessionPaused, trayRecovery, disconnected, minimized;
};
constexpr unsigned choose(Need n) {
    if(n.routing || n.taskPending) return heartbeatMs;
    if(n.sessionPaused) return 0;
    if(n.trayRecovery) return heartbeatMs;
    if(n.disconnected) return retryMs;
    return n.minimized ? 0u : directMs;
}
struct Clock {
    unsigned interval=0;
    // arm replaces the same timer ID. Never reset a running heartbeat on
    // unrelated messages. The callback receives zero for disarm.
    template<typename Arm>
    bool set(unsigned requested,Arm arm) {
        if(interval==requested) return true;
        if(!arm(requested)) return false;
        interval=requested;
        return true;
    }
};
}
