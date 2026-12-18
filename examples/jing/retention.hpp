#pragma once

#include <ctime>
#include <string>
#include <vector>

namespace jing {

struct SnapshotRetentionEntry {
    std::string name;
    std::time_t timestamp = 0;
};

/*
 * Select auto/pre-restore btrfs snapshot names outside the time-bucket
 * retention policy. Manual and Agent-created snapshots are never selected.
 *
 * auto: one per hour for 24h, one per day for 14d, one per ISO week for
 * 8 weeks, one per month for 6 months.
 * pre-restore: one per day for 7 days; the newest pre-restore is kept.
 */
[[nodiscard]] std::vector<std::string>
snapshot_retention_candidates(
    const std::vector<SnapshotRetentionEntry> &snapshots,
    std::time_t now);

} // namespace jing
