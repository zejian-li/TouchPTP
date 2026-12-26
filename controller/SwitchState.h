#pragma once
// No Windows dependencies. Activation is always an explicit request.
// First successful driver activation per launch gets a confirmation countdown.
struct SwitchState {
    enum class Mode {Direct, Surface, Confirm, Driver};
    Mode mode = Mode::Direct;
    bool verified = false;
    unsigned long long deadline = 0;
    bool on() const { return mode != Mode::Direct; }
    bool kernel() const { return mode==Mode::Confirm || mode==Mode::Driver; }
    void direct() { mode=Mode::Direct; deadline=0; }
    void surface() { mode=Mode::Surface; deadline=0; }
    void activated(unsigned long long now) {
        mode = verified ? Mode::Driver : Mode::Confirm;
        deadline = verified ? 0 : now+15000;
    }
    int seconds(unsigned long long now) const {
        if(mode!=Mode::Confirm || now>=deadline) return 0;
        return static_cast<int>((deadline-now+999)/1000);
    }
    bool timedOut(unsigned long long now) const {
        return mode==Mode::Confirm && !seconds(now);
    }
    bool confirm(unsigned long long now, unsigned long long frames, bool independent=false) {
        if(mode!=Mode::Confirm || (!frames && !independent) || timedOut(now)) return false;
        verified=true; mode=Mode::Driver; deadline=0; return true;
    }
    void reset() { verified=false; direct(); }
};
