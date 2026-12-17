#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

#include "session_store.hpp"
#include "storage_capabilities.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

} // namespace

int main() {
    const char *home = std::getenv("HOME");
    if (home == nullptr) {
        std::puts("SKIP: HOME is not set");
        return 0;
    }
    const auto base = std::filesystem::path(home) / ".cache";
    const auto base_capabilities =
        jing::detect_storage_capabilities(base);
    if (!base_capabilities ||
        base_capabilities->fs_type != "btrfs") {
        std::puts("SKIP: HOME cache is not on btrfs");
        return 0;
    }
    std::error_code error;
    const std::filesystem::path fake_root =
        std::filesystem::temp_directory_path() /
        ("libliui-fake-btrfs-" +
         std::to_string(static_cast<long long>(::getpid())));
    const std::filesystem::path root =
        base / ("libliui-snapshot-test-" +
                std::to_string(static_cast<long long>(::getpid())));
    const std::filesystem::path fake =
        fake_root / "btrfs";
    std::filesystem::remove_all(root, error);
    std::filesystem::remove_all(fake_root, error);
    std::filesystem::create_directories(fake_root, error);
    {
        std::ofstream script(fake);
        script << "#!/bin/sh\n"
                  "if [ \"$1\" = subvolume ]; then\n"
                  "  if [ \"$2\" = show ]; then exit 0; fi\n"
                  "  if [ \"$2\" = snapshot ]; then\n"
                  "    mkdir -p \"$5\" || exit 1\n"
                  "    printf '%s\\n' \"$4\" > \"$5/source\"\n"
                  "    exit 0\n"
                  "  fi\n"
                  "  if [ \"$2\" = delete ]; then\n"
                  "    rm -rf \"$3\"\n"
                  "    exit 0\n"
                  "  fi\n"
                  "fi\n"
                  "exit 1\n";
    }
    std::filesystem::permissions(
        fake,
        std::filesystem::perms::owner_exec |
            std::filesystem::perms::owner_write |
            std::filesystem::perms::owner_read,
        std::filesystem::perm_options::add, error);
    const char *old_path = std::getenv("PATH");
    const std::string old_path_value =
        old_path != nullptr ? old_path : "";
    const std::string new_path =
        fake_root.string() + ":" + old_path_value;
    (void)::setenv("PATH", new_path.c_str(), 1);

    const std::filesystem::path snapshots =
        root.parent_path() /
        (root.filename().string() + ".snapshots");
    {
        auto opened = jing::SessionStore::open(root.string());
        check(opened.has_value(), "open session store for snapshot test");
        if (opened) {
            jing::SessionStore store = std::move(*opened);
            for (int index = 0; index < 4; ++index) {
                auto snapshot = store.automatic_snapshot(2);
                check(snapshot.has_value(),
                      "automatic snapshot call succeeds");
                check(snapshot && snapshot->has_value(),
                      "fake btrfs exposes snapshot support");
                if (snapshot && snapshot->has_value()) {
                    check(std::filesystem::is_directory(**snapshot),
                          "snapshot destination was created");
                }
            }
        }
    }
    std::size_t snapshot_count = 0;
    for (const auto &entry :
         std::filesystem::directory_iterator(snapshots, error)) {
        if (entry.is_directory(error) &&
            entry.path().filename().string().starts_with(
                "snapshot-")) {
            ++snapshot_count;
        }
    }
    check(snapshot_count == 2,
          "automatic snapshot retention keeps two entries");
    (void)::setenv("PATH", old_path_value.c_str(), 1);
    std::filesystem::remove_all(root, error);
    std::filesystem::remove_all(snapshots, error);
    std::filesystem::remove_all(fake_root, error);
    return failures == 0 ? 0 : 1;
}
