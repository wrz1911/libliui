#pragma once

#include <ctime>
#include <string>

#include "backup_agent.hpp"

namespace jing {

/*
 * Keep Git backup history bounded without rewriting commit hashes:
 *
 * - when the active bare repository reaches the configured commit count
 *   or oldest-commit age, move it into <repo>.archives/<timestamp>/ and
 *   initialize an empty active repository;
 * - update recorded backup targets from the active repository to the
 *   archive path;
 * - delete old archives only when every live backup they contain is an
 *   automatic one (origin auto/checkpoint); manual, Agent and pre-restore
 *   backups protect the whole archive;
 * - the newest live Git backup always protects its archive.
 *
 * The app settings git_history_retention_enabled,
 * git_history_rotation_max_commits, git_history_rotation_max_age_days and
 * git_history_archive_retention_days control the policy.
 */
[[nodiscard]] std::string
retain_git_history_json(SessionStore &store,
                        const BackupAgentConfig &config,
                        std::time_t now = 0);

} // namespace jing
