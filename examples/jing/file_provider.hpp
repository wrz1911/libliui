#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/unix/file.hpp"

namespace jing {

using FileError = libliui::native::FileError;
using FileOpenOptions = libliui::native::FileOpenOptions;
using FileReadResult = libliui::native::FileReadResult;
using FileStat = libliui::native::FileStat;
using DirectoryEntry = libliui::native::DirectoryEntry;

class FileHandle {
public:
    virtual ~FileHandle() = default;

    [[nodiscard]] virtual std::expected<FileReadResult, FileError>
    read(std::uint64_t offset, std::uint32_t capacity) const = 0;

    [[nodiscard]] virtual std::expected<std::uint32_t, FileError>
    write(std::uint64_t offset,
          std::span<const std::uint8_t> bytes) const = 0;

    [[nodiscard]] virtual std::expected<void, FileError>
    truncate(std::uint64_t length) const = 0;

    [[nodiscard]] virtual std::expected<FileStat, FileError>
    stat() const = 0;

    [[nodiscard]] virtual std::expected<void, FileError>
    sync(bool data_only) const = 0;
};

struct DirectoryListing {
    std::vector<DirectoryEntry> entries;
    bool truncated = false;
};

// RAII cross-process lock on one canonical path, held while fs_edit's
// read-modify-write runs. Local uses flock(2) on a per-user lock file;
// Remote holds the equivalent lock inside libliui-unixd.
class FileEditLock {
public:
    virtual ~FileEditLock() = default;
};

class FileProvider {
public:
    virtual ~FileProvider() = default;

    [[nodiscard]] virtual std::expected<
        std::unique_ptr<FileHandle>, FileError>
    open(std::string_view path, FileOpenOptions options) const = 0;

    // Open an absolute path while anchoring resolution to the absolute root
    // directory with openat2(RESOLVE_BENEATH). The default is only for test
    // providers; Local/Remote override it with real fd-anchored opens.
    [[nodiscard]] virtual std::expected<
        std::unique_ptr<FileHandle>, FileError>
    open_beneath(std::string_view root, std::string_view path,
                 FileOpenOptions options) const {
        (void)root;
        return open(path, options);
    }

    [[nodiscard]] virtual std::expected<DirectoryListing, FileError>
    list(std::string_view path, std::uint32_t limit) const = 0;

    [[nodiscard]] virtual std::expected<std::string, FileError>
    canonical_path(std::string_view path) const = 0;

    // Atomically replace the file at `path`: write the new content into a
    // sibling temporary file, fsync it, optionally chmod it to `mode`
    // (st_mode bits, 0 keeps the default) and rename it over the target.
    // Readers never observe a truncated or partially written file; on
    // failure the target is unchanged and the temporary file is removed.
    [[nodiscard]] virtual std::expected<void, FileError>
    replace(std::string_view path, std::span<const std::uint8_t> data,
            std::uint32_t mode) const = 0;

    // TL-08：带期望版本末检的原子替换（本地实现贴 renameat 前做 fstatat 复核防覆盖竞态窗口）。
    virtual std::expected<void, FileError> replace_checked(
        std::string_view path, std::span<const std::uint8_t> data,
        std::uint32_t mode, const FileStat &expected) const {
        (void)expected;
        return replace(path, data, mode);
    }

    [[nodiscard]] virtual std::expected<void, FileError>
    replace_beneath(std::string_view root, std::string_view path,
                    std::span<const std::uint8_t> data,
                    std::uint32_t mode) const {
        (void)root;
        return replace(path, data, mode);
    }

    [[nodiscard]] virtual std::expected<void, FileError>
    replace_beneath_checked(std::string_view root, std::string_view path,
                            std::span<const std::uint8_t> data,
                            std::uint32_t mode, const FileStat &expected,
                            std::uint64_t expected_hash) const {
        (void)root;
        (void)expected;
        (void)expected_hash;
        return replace(path, data, mode);
    }

    // Cross-process exclusive lock keyed by the canonical path. Serializes
    // read-modify-write edits between processes (GUI, headless daemon,
    // another jing run) in addition to the in-process PathEditLock.
    [[nodiscard]] virtual
        std::expected<std::unique_ptr<FileEditLock>, FileError>
        lock_path(std::string_view canonical_path) const = 0;

    [[nodiscard]] virtual bool supports_watch() const noexcept {
        return true;
    }

    // False for --unix-socket providers: path guards configured on this
    // machine must not be applied to a path resolved on the remote host.
    [[nodiscard]] virtual bool uses_local_paths() const noexcept {
        return true;
    }

    // True when process_list/process_inspect/process_tree can observe the
    // provider's matching host. Remote providers return false so those tools
    // fail closed instead of reporting this machine's /proc.
    [[nodiscard]] virtual bool supports_local_processes() const noexcept {
        return true;
    }

    [[nodiscard]] virtual std::expected<std::string, FileError>
    process_request(std::string_view operation,
                    std::string_view arguments) const {
        (void)operation;
        (void)arguments;
        return std::unexpected(FileError{
            LIBLIUI_RESULT_UNSUPPORTED, 0,
            "file provider does not implement remote process observation"});
    }

    // R8：原生非阻塞 inotify 远端订阅接口（RemoteFileProvider 实现；其它 provider 默认不支持）。
    [[nodiscard]] virtual std::expected<std::shared_ptr<void>, FileError>
    watch_open(std::string_view path, bool recursive, std::size_t &out_watches) const {
        (void)path; (void)recursive; (void)out_watches;
        return std::unexpected(FileError{LIBLIUI_RESULT_UNSUPPORTED, 0,
                                         "watch_open not supported by provider"});
    }
    [[nodiscard]] virtual std::expected<std::string, FileError>
    watch_poll(const std::shared_ptr<void> &ctx, std::uint32_t wait_ms,
               std::uint32_t max_events) const {
        (void)ctx; (void)wait_ms; (void)max_events;
        return std::unexpected(FileError{LIBLIUI_RESULT_UNSUPPORTED, 0,
                                         "watch_poll not supported by provider"});
    }
    virtual void watch_close(const std::shared_ptr<void> &ctx) const {
        (void)ctx;
    }
};

class LocalFileProvider final : public FileProvider {
public:
    [[nodiscard]] std::expected<std::unique_ptr<FileHandle>, FileError>
    open(std::string_view path, FileOpenOptions options) const override;

    [[nodiscard]] std::expected<std::unique_ptr<FileHandle>, FileError>
    open_beneath(std::string_view root, std::string_view path,
                 FileOpenOptions options) const override;

    [[nodiscard]] std::expected<DirectoryListing, FileError>
    list(std::string_view path, std::uint32_t limit) const override;

    [[nodiscard]] std::expected<std::string, FileError>
    canonical_path(std::string_view path) const override;

    [[nodiscard]] std::expected<void, FileError>
    replace(std::string_view path, std::span<const std::uint8_t> data,
            std::uint32_t mode) const override;
    std::expected<void, FileError> replace_checked(
        std::string_view path, std::span<const std::uint8_t> data,
        std::uint32_t mode, const FileStat &expected) const override;

    [[nodiscard]] std::expected<void, FileError>
    replace_beneath(std::string_view root, std::string_view path,
                    std::span<const std::uint8_t> data,
                    std::uint32_t mode) const override;

    [[nodiscard]] std::expected<void, FileError>
    replace_beneath_checked(std::string_view root, std::string_view path,
                            std::span<const std::uint8_t> data,
                            std::uint32_t mode, const FileStat &expected,
                            std::uint64_t expected_hash) const override;

    [[nodiscard]] std::expected<std::unique_ptr<FileEditLock>, FileError>
    lock_path(std::string_view canonical_path) const override;
};

class RemoteFileProvider final : public FileProvider {
public:
    explicit RemoteFileProvider(std::string socket_path);

    [[nodiscard]] std::expected<std::unique_ptr<FileHandle>, FileError>
    open(std::string_view path, FileOpenOptions options) const override;

    [[nodiscard]] std::expected<std::unique_ptr<FileHandle>, FileError>
    open_beneath(std::string_view root, std::string_view path,
                 FileOpenOptions options) const override;

    [[nodiscard]] std::expected<DirectoryListing, FileError>
    list(std::string_view path, std::uint32_t limit) const override;

    [[nodiscard]] std::expected<std::string, FileError>
    canonical_path(std::string_view path) const override;

    [[nodiscard]] std::expected<void, FileError>
    replace(std::string_view path, std::span<const std::uint8_t> data,
            std::uint32_t mode) const override;

    [[nodiscard]] std::expected<void, FileError>
    replace_checked(std::string_view path, std::span<const std::uint8_t> data,
                    std::uint32_t mode, const FileStat &expected) const override;

    [[nodiscard]] std::expected<void, FileError>
    replace_beneath(std::string_view root, std::string_view path,
                    std::span<const std::uint8_t> data,
                    std::uint32_t mode) const override;

    [[nodiscard]] std::expected<void, FileError>
    replace_beneath_checked(std::string_view root, std::string_view path,
                            std::span<const std::uint8_t> data,
                            std::uint32_t mode, const FileStat &expected,
                            std::uint64_t expected_hash) const override;

    [[nodiscard]] std::expected<std::unique_ptr<FileEditLock>, FileError>
    lock_path(std::string_view canonical_path) const override;

    [[nodiscard]] std::expected<std::string, FileError>
    process_request(std::string_view operation,
                    std::string_view arguments) const override;

    [[nodiscard]] bool supports_watch() const noexcept override {
        return true; // R8：unixd 原生非阻塞 inotify fs.watch 单次订阅
    }

    [[nodiscard]] std::expected<std::shared_ptr<void>, FileError>
    watch_open(std::string_view path, bool recursive, std::size_t &out_watches) const override;
    [[nodiscard]] std::expected<std::string, FileError>
    watch_poll(const std::shared_ptr<void> &ctx, std::uint32_t wait_ms,
               std::uint32_t max_events) const override;
    void watch_close(const std::shared_ptr<void> &ctx) const override;

    [[nodiscard]] bool uses_local_paths() const noexcept override {
        return false;
    }

    [[nodiscard]] bool supports_local_processes() const noexcept override {
        return false;
    }

private:
    std::string socket_path_;
    std::shared_ptr<void> pool_; // shared_ptr<RemotePool>（定义在 .cpp，避免暴露内部类型）
};

} // namespace jing
