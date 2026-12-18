#pragma once

#include <cstdint>
#include <string>
#include <sys/types.h>

namespace jing {

inline constexpr std::int64_t kBackupHelperAuthCacheSeconds = 1800;

inline std::string backup_helper_socket_name(uid_t uid) {
    return "libliui-jing-backup-" +
           std::to_string(static_cast<unsigned long long>(uid));
}

} // namespace jing
