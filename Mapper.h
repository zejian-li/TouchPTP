#pragma once

// One complete frame from one touchscreen. IDs may include zero.
struct Finger {
    unsigned id;
    int x, y;
    bool down, confident;
};

struct Sample {
    unsigned slot;
    int x, y;
    bool down, confident;
};

class Mapper {
public:
    // Supply up to 64 distinct source contacts and space for 5 output samples.
    // The result includes lifts, ordered by slot along with the active contacts.
    // map(nullptr, 0, out) lifts everything. Invalid arguments leave state intact.
    int map(const Finger* input, int count, Sample* out) noexcept {
        if (count < 0 || count > maxFingers || (count && !input) || !out)
            return 0;

        Finger next[slotCount]{};
        unsigned ignored[maxFingers];
        int ignoredCount = 0;

        // A contact may claim only a slot that was empty at frame start.
        // This leaves room to report every lift, even during a five-finger swap.
        for (int i = 0; i < count; ++i) {
            const Finger& f = input[i];
            const int slot = findSlot(f.id);
            if (slot >= 0) {
                if (f.down)
                    next[slot] = f;
                else
                    slots_[slot].confident = f.confident;
                continue;
            }
            if (!f.down)
                continue;

            int freeSlot = -1;
            if (!isIgnored(f.id)) {
                for (int s = 0; s < slotCount; ++s) {
                    if (!slots_[s].down && !next[s].down) {
                        freeSlot = s;
                        break;
                    }
                }
            }
            // Never promote a held overflow finger to a fresh tap when a
            // slot opens. Its ID is forgotten only on an explicit or missing lift.
            if (freeSlot < 0)
                ignored[ignoredCount++] = f.id;
            else
                next[freeSlot] = f;
        }

        int written = 0;
        for (int s = 0; s < slotCount; ++s) {
            // A lift stays at the last in-contact position, even when the
            // source's up event supplies a different position or no position.
            const Finger& pos = next[s].down ? next[s] : slots_[s];
            if (pos.down) {
                out[written++] = {static_cast<unsigned>(s), pos.x, pos.y,
                                  next[s].down, pos.confident};
            }
            slots_[s] = next[s];
        }
        ignoredCount_ = ignoredCount;
        for (int i = 0; i < ignoredCount; ++i)
            ignored_[i] = ignored[i];
        return written;
    }

    int active() const noexcept {
        int result = 0;
        for (const Finger& f : slots_)
            result += f.down ? 1 : 0;
        return result;
    }

    // Discard all tracking state without emitting lifts.
    void reset() noexcept {
        for (Finger& f : slots_)
            f = {};
        ignoredCount_ = 0;
    }

private:
    static constexpr int slotCount = 5;
    static constexpr int maxFingers = 64;

    int findSlot(unsigned id) const noexcept {
        for (int s = 0; s < slotCount; ++s)
            if (slots_[s].down && slots_[s].id == id)
                return s;
        return -1;
    }

    bool isIgnored(unsigned id) const noexcept {
        for (int i = 0; i < ignoredCount_; ++i)
            if (ignored_[i] == id)
                return true;
        return false;
    }

    Finger slots_[slotCount]{};
    unsigned ignored_[maxFingers]{};
    int ignoredCount_ = 0;
};
