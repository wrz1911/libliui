#include "libliui/unix/unix.hpp"

int main() {
    const auto environment = libliui::native::environment_description();
    return environment && !environment->empty() ? 0 : 1;
}
