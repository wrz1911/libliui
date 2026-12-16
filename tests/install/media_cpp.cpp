#include "libliui/media/metadata.hpp"

int main() {
    const auto metadata =
        libliui::media::read_metadata("/nonexistent/libliui-smoke");
    return metadata.has_value() ? 1 : 0;
}
