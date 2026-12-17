#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <unistd.h>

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
    const std::filesystem::path directory =
        std::filesystem::temp_directory_path() /
        ("libliui-jing-storage-test-" +
         std::to_string(static_cast<long long>(::getpid())));
    std::error_code error;
    std::filesystem::remove_all(directory, error);
    std::filesystem::create_directories(directory, error);
    const auto capabilities =
        jing::detect_storage_capabilities(directory);
    check(capabilities.has_value(), "filesystem capability detection");
    if (capabilities) {
        check(!capabilities->fs_type.empty(),
              "filesystem type is reported");
        check(capabilities->snapshot_supported
                  ? !capabilities->snapshot_kind.empty()
                  : capabilities->snapshot_kind.empty(),
              "snapshot capability and kind agree");
    }
    if (capabilities && capabilities->snapshot_supported) {
        const auto snapshot =
            jing::create_storage_snapshot(
                directory, directory.string() + ".snapshot");
        check(snapshot.has_value(),
              "supported filesystem creates snapshot");
        check(std::filesystem::exists(
                  directory.string() + ".snapshot"),
              "snapshot destination exists");
        std::filesystem::remove_all(
            directory.string() + ".snapshot", error);
    } else if (capabilities) {
        const auto snapshot = jing::create_storage_snapshot(
            directory, directory.string() + ".snapshot");
        check(!snapshot.has_value(),
              "unsupported filesystem rejects snapshot");
    }
    {
        const std::filesystem::path source = directory / "source";
        const std::filesystem::path destination = directory / "copy";
        {
            std::ofstream file(source);
            file << "reflink-or-copy";
        }
        const auto copied =
            jing::copy_file_reflink(source, destination);
        check(copied.has_value(), "file copy with reflink fallback");
        if (copied) {
            std::ifstream file(destination);
            const std::string content(
                (std::istreambuf_iterator<char>(file)),
                std::istreambuf_iterator<char>());
            check(content == "reflink-or-copy",
                  "reflink fallback preserves file content");
        }
    }
    std::filesystem::remove_all(directory, error);
    return failures == 0 ? 0 : 1;
}
