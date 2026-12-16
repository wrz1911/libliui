#include <cstdio>
#include <string_view>

#include "core/system_appearance.hpp"

int main(int argc, char **argv) {
    bool require_portal = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--require-portal") {
            require_portal = true;
        }
    }
    const auto appearance = libliui::system::read_appearance();
    if (!appearance) {
        if (require_portal) {
            std::fprintf(stderr, "system appearance portal unavailable\n");
            return 1;
        }
        std::printf("SKIP: no system appearance portal\n");
        return 0;
    }
    std::printf("reduced-motion=%d contrast=%d\n", appearance->reduced_motion ? 1 : 0,
                appearance->high_contrast ? 1 : 0);
    return 0;
}
