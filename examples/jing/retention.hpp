#pragma once

#include <ctime>
#include <cstdint>
#include <string>
#include <vector>

namespace jing {

struct SnapshotRetentionEntry {
    std::string name;
    std::time_t timestamp = 0;
};

struct StateBackupRetentionEntry {
    std::uint64_t id = 0;
    std::time_t timestamp = 0;
    std::string origin;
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

/*
 * State backup retention: keep the newest backup unconditionally, keep
 * all backups from the last 24h, then one per day for 14d, one per ISO
 * week for 8 weeks and one per month for 6 months. Older entries are
 * candidates.
 *
 * Unlike btrfs snapshots, all state backup origins are eligible: manual
 * state exports otherwise have no automatic pruning path. The caller must
 * additionally protect the newest backup and verify paths before deleting.
 */
[[nodiscard]] std::vector<std::uint64_t>
state_backup_retention_candidates(
    const std::vector<StateBackupRetentionEntry> &backups,
    std::time_t now);

} // namespace jing
