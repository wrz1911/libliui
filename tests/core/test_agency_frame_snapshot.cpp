#include <cstdint>
#include <cstdio>

#include "agency_frame_snapshot.hpp"

int main() {
    libliui_example::AgencyFrameSnapshot snapshot;
    if (snapshot.frame_generation() != 0) {
        std::fputs("fresh snapshot generation must start at zero\n",
                   stderr);
        return 1;
    }
    const std::uint8_t pixels[4] = {1, 2, 3, 4};
    snapshot.set_frame(pixels, 1, 1);
    if (snapshot.frame_generation() != 1 || !snapshot.has_frame()) {
        std::fputs("set_frame must publish generation one\n", stderr);
        return 1;
    }
    snapshot.set_frame(pixels, 1, 1);
    if (snapshot.frame_generation() != 2) {
        std::fputs("each accepted capture must bump generation\n",
                   stderr);
        return 1;
    }
    snapshot.set_frame(nullptr, 1, 1);
    snapshot.set_frame(pixels, 0, 1);
    if (snapshot.frame_generation() != 2) {
        std::fputs("rejected capture must not bump generation\n",
                   stderr);
        return 1;
    }
    std::puts("agency frame snapshot test passed");
    return 0;
}
