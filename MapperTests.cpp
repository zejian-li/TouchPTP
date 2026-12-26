#include "Mapper.h"
#include <cstdio>
#include <cstdlib>

namespace {
void check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "MapperTests failed at line %d\n", line);
        std::abort();
    }
}
#define CHECK(test) check((test), __LINE__)

bool matches(const Sample& s, unsigned slot, int x, int y, bool down, bool confidence) {
    return s.slot == slot && s.x == x && s.y == y && s.down == down &&
           s.confident == confidence;
}

void reorderAndRelease() {
    Mapper m;
    Sample out[5]{};
    CHECK(m.active() == 0);
    CHECK(m.map(nullptr, 0, out) == 0);

    Finger first[] = {{0, 10, 11, true, true}, {77, 20, 21, true, false}};
    CHECK(m.map(first, 2, out) == 2);
    CHECK(matches(out[0], 0, 10, 11, true, true));
    CHECK(matches(out[1], 1, 20, 21, true, false));

    Finger moved[] = {{77, 22, 23, true, true}, {0, 12, 13, true, false}};
    CHECK(m.map(moved, 2, out) == 2);
    CHECK(matches(out[0], 0, 12, 13, true, false));
    CHECK(matches(out[1], 1, 22, 23, true, true));
    CHECK(m.active() == 2);

    // ID 0 disappears, ID 77 explicitly lifts, and an unknown up is ignored.
    Finger mixed[] = {{42, 30, 31, true, true}, {77, 80, 90, false, false},
                      {99, 1, 1, false, true}};
    CHECK(m.map(mixed, 3, out) == 3);
    CHECK(matches(out[0], 0, 12, 13, false, false));
    CHECK(matches(out[1], 1, 22, 23, false, false));
    CHECK(matches(out[2], 2, 30, 31, true, true));
    CHECK(m.active() == 1);
    CHECK(m.map(mixed, 3, out) == 1);
    CHECK(matches(out[0], 2, 30, 31, true, true));
    CHECK(m.map(nullptr, 0, out) == 1);
    CHECK(matches(out[0], 2, 30, 31, false, true));
    CHECK(m.map(nullptr, 0, out) == 0);
    CHECK(m.active() == 0);
}

void saturationAndReset() {
    Mapper m;
    Sample out[5]{};
    Finger f[64]{};
    for (int i = 0; i < 64; ++i)
        f[i] = {static_cast<unsigned>(i), i + 1, i + 2, true, true};
    CHECK(m.map(f, 64, out) == 5);
    CHECK(m.active() == 5);
    CHECK(m.map(f + 1, 63, out) == 5);
    CHECK(matches(out[0], 0, 1, 2, false, true));
    CHECK(m.map(f + 1, 63, out) == 4);
    CHECK(m.active() == 4);
    f[63].down = false;
    CHECK(m.map(f + 1, 63, out) == 4);
    f[63].down = true;
    CHECK(m.map(f + 1, 63, out) == 5);
    CHECK(matches(out[0], 0, 64, 65, true, true));
    CHECK(m.active() == 5);
    m.reset();
    CHECK(m.active() == 0);
    CHECK(m.map(f + 20, 1, out) == 1);
    CHECK(matches(out[0], 0, 21, 22, true, true));
}

void simultaneousTurnover() {
    Mapper m;
    Sample out[5]{};
    Finger old[5]{}, fresh[64]{};
    for (int i = 0; i < 5; ++i)
        old[i] = {static_cast<unsigned>(i), 10 + i, 20 + i, true, true};
    for (int i = 0; i < 64; ++i)
        fresh[i] = {static_cast<unsigned>(100 + i), 50 + i, 60 + i, true, true};
    CHECK(m.map(old, 5, out) == 5);
    CHECK(m.map(fresh, 64, out) == 5);
    CHECK(m.active() == 0);
    for (int i = 0; i < 5; ++i)
        CHECK(matches(out[i], static_cast<unsigned>(i), 10 + i, 20 + i, false, true));
    CHECK(m.map(fresh, 64, out) == 0);
    CHECK(m.map(fresh, 63, out) == 0);
    CHECK(m.map(fresh, 64, out) == 1);
    CHECK(matches(out[0], 0, 113, 123, true, true));
    CHECK(m.map(nullptr, 1, out) == 0);
    CHECK(m.map(fresh, 65, out) == 0);
    CHECK(m.map(fresh, -1, out) == 0);
    CHECK(m.map(fresh, 1, nullptr) == 0);
    CHECK(m.active() == 1);
    CHECK(m.map(nullptr, 0, out) == 1);
    CHECK(m.map(fresh, 64, out) == 5);
}
} // namespace

int main() {
    reorderAndRelease();
    saturationAndReset();
    simultaneousTurnover();
    std::puts("MapperTests passed");
    return 0;
}
