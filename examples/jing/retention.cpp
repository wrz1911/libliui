#include "retention.hpp"

#include <algorithm>
#include <ctime>
#include <string>
#include <string_view>
#include <unordered_set>

namespace jing {
namespace {

std::string local_bucket(std::time_t timestamp,
                         const char *format) {
    std::tm local{};
    ::localtime_r(&timestamp, &local);
    char buffer[32];
    if (std::strftime(buffer, sizeof(buffer), format,
                      &local) == 0) {
        return {};
    }
    return buffer;
}

bool starts_with(std::string_view value, std::string_view prefix) {
    return value.size() >= prefix.size() &&
           value.substr(0, prefix.size()) == prefix;
}

} // namespace

std::vector<std::string>
snapshot_retention_candidates(
    const std::vector<SnapshotRetentionEntry> &snapshots,
    std::time_t now) {
    std::vector<SnapshotRetentionEntry> sorted = snapshots;
    std::sort(sorted.begin(), sorted.end(),
              [](const auto &left, const auto &right) {
                  if (left.timestamp != right.timestamp) {
                      return left.timestamp > right.timestamp;
                  }
                  return left.name > right.name;
              });
    std::unordered_set<std::string> kept_auto;
    std::unordered_set<std::string> kept_pre;
    std::vector<std::string> candidates;
    bool saw_pre = false;
    for (const auto &snapshot : sorted) {
        const bool auto_snapshot =
            starts_with(snapshot.name, "jing-auto-");
        const bool pre_restore =
            starts_with(snapshot.name, "jing-pre-restore-");
        if (!auto_snapshot && !pre_restore) {
            continue;
        }
        const double age = std::max(
            0.0, std::difftime(now, snapshot.timestamp));
        if (pre_restore) {
            if (!saw_pre) {
                saw_pre = true;
                if (age <= 7.0 * 86400.0) {
                    kept_pre.insert(local_bucket(
                        snapshot.timestamp, "%Y%m%d"));
                }
                continue;
            }
            if (age <= 7.0 * 86400.0) {
                const std::string bucket =
                    local_bucket(snapshot.timestamp, "%Y%m%d");
                if (kept_pre.insert(bucket).second) {
                    continue;
                }
            }
            candidates.push_back(snapshot.name);
            continue;
        }
        std::string bucket;
        if (age <= 86400.0) {
            bucket = local_bucket(snapshot.timestamp, "%Y%m%d%H");
        } else if (age <= 14.0 * 86400.0) {
            bucket = local_bucket(snapshot.timestamp, "%Y%m%d");
        } else if (age <= 56.0 * 86400.0) {
            bucket = local_bucket(snapshot.timestamp, "%G%V");
        } else if (age <= 183.0 * 86400.0) {
            bucket = local_bucket(snapshot.timestamp, "%Y%m");
        }
        if (!bucket.empty() && kept_auto.insert(bucket).second) {
            continue;
        }
        candidates.push_back(snapshot.name);
    }
    return candidates;
}

std::vector<std::uint64_t>
state_backup_retention_candidates(
    const std::vector<StateBackupRetentionEntry> &backups,
    std::time_t now) {
    std::vector<StateBackupRetentionEntry> sorted = backups;
    std::sort(sorted.begin(), sorted.end(),
              [](const auto &left, const auto &right) {
                  if (left.timestamp != right.timestamp) {
                      return left.timestamp > right.timestamp;
                  }
                  return left.id > right.id;
              });
    std::unordered_set<std::string> kept;
    std::vector<std::uint64_t> candidates;
    bool newest = true;
    for (const auto &backup : sorted) {
        const double age = std::max(
            0.0, std::difftime(now, backup.timestamp));
        std::string bucket;
        if (age <= 86400.0) {
            bucket = local_bucket(backup.timestamp, "%Y%m%d%H");
        } else if (age <= 14.0 * 86400.0) {
            bucket = local_bucket(backup.timestamp, "%Y%m%d");
        } else if (age <= 56.0 * 86400.0) {
            bucket = local_bucket(backup.timestamp, "%G%V");
        } else if (age <= 183.0 * 86400.0) {
            bucket = local_bucket(backup.timestamp, "%Y%m");
        }
        if (newest) {
            newest = false;
            if (!bucket.empty()) {
                kept.insert(bucket);
            }
            continue;
        }
        if (!bucket.empty() && kept.insert(bucket).second) {
            continue;
        }
        candidates.push_back(backup.id);
    }
    return candidates;
}

} // namespace jing
