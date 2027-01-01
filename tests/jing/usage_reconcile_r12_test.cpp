// R12 usage_ledger 汇总/导出 + DB-10 在线与备份对账专项测试（jing.usage_backup_r12）
#include "session_store.hpp"
#include "state_backup.hpp"

#include <sqlite3.h>
#include <chrono>
#include <stdexcept>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

static int failures = 0;
static void check(bool ok, const std::string &msg) {
    if (!ok) {
        std::printf("FAIL: %s\n", msg.c_str());
        std::fflush(stdout);
        ++failures;
    } else {
        std::printf("ok: %s\n", msg.c_str());
        std::fflush(stdout);
    }
}

static std::int64_t scalar_sql(const std::string &db_path, const std::string &sql) {
    sqlite3 *db = nullptr;
    if (sqlite3_open_v2(db_path.c_str(), &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK || !db) return -1;
    sqlite3_stmt *st = nullptr;
    std::int64_t v = -1;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &st, nullptr) == SQLITE_OK && st) {
        if (sqlite3_step(st) == SQLITE_ROW) v = sqlite3_column_int64(st, 0);
    }
    if (st) sqlite3_finalize(st);
    sqlite3_close(db);
    return v;
}

static std::size_t line_count(const std::string &p) {
    std::ifstream f(p);
    std::size_t n = 0;
    std::string line;
    while (std::getline(f, line)) if (!line.empty()) ++n;
    return n;
}

int main() {
    const auto base = std::filesystem::temp_directory_path() /
        ("jing-r12-recon-" + std::to_string(::getpid()) + "-" +
         std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(
             std::chrono::steady_clock::now().time_since_epoch()).count()));
    std::filesystem::create_directories(base / "state");
    std::filesystem::create_directories(base / "dest");

    int rc = 1;
    try {
        {
            auto s = jing::SessionStore::open((base / "state").string());
            if (!s.has_value()) {
                std::printf("FAIL: cannot open SessionStore: %s\n", s.error().c_str());
                return 1;
            }
            if (!s->create_new()) { std::printf("FAIL: create_new sid1\n"); return 1; }
            const std::string sid1 = s->current_id();
            if (!s->create_new()) { std::printf("FAIL: create_new sid2\n"); return 1; }
            const std::string sid2 = s->current_id();
            if (!s->switch_to(sid1)) { std::printf("FAIL: switch_to sid1\n"); return 1; }
            std::vector<jing::UsageLedgerRecord> recs;
            const std::uint64_t expected_p[] = {100, 200, 50, 300, 120, 80};
            const std::uint64_t expected_c[] = {20, 30, 15, 40, 25, 10};
            const char *kinds[] = {"main", "main", "summary", "main", "web_search", "web_fetch"};
            std::uint64_t sum_p = 0, sum_c = 0;
            for (int i = 0; i < 6; ++i) {
                jing::UsageLedgerRecord r;
                r.session_id = (i % 2 == 0) ? sid1 : sid2;
                r.kind = kinds[i];
                r.provider = "deepseek";
                r.model = "deepseek-flash";
                r.prompt_tokens = expected_p[i];
                r.completion_tokens = expected_c[i];
                r.cached_tokens = expected_p[i] / 2;
                r.total_tokens = expected_p[i] + expected_c[i];
                r.elapsed_ms = 100 + i;
                r.http_status = (i == 4 ? 503 : 200);
                r.ok = (i != 4);
                r.request_id = "req-" + std::to_string(i);
                r.ttfb_us = 15000 * (i + 1);
                r.total_us = 80000 * (i + 1);
                recs.push_back(r);
                sum_p += expected_p[i];
                sum_c += expected_c[i];
            }
            check(s->record_usage_ledger(recs), "record_usage_ledger writes 6 rows");

            const std::string payload(4096, 'B');
            const auto art = s->put_artifact(payload, "application/octet-stream");
            check(art.has_value() && !art->id.empty(), "put_artifact writes blob");
            const std::string aid = art.has_value() ? art->id : "";
            if (!aid.empty()) {
                sqlite3 *rw = nullptr;
                sqlite3_open(s->database_path().string().c_str(), &rw);
                const std::string isql = "INSERT OR IGNORE INTO artifact_refs(artifact_id, ref_kind, session_id, item_key, created_at) VALUES('" + aid + "','history','" + sid1 + "','test-r12',1);";
                sqlite3_exec(rw, isql.c_str(), nullptr, nullptr, nullptr);
                sqlite3_close(rw);
            }

            const auto sum_all = s->usage_ledger_summary();
            const auto &t = sum_all["totals"];
            check(sum_all.value("ok", false) && t["rows"] == 6 &&
                  t["prompt_tokens"].get<std::uint64_t>() == sum_p &&
                  t["completion_tokens"].get<std::uint64_t>() == sum_c,
                  "usage_ledger_summary totals match inserted sums");
            check(t["prompt_tokens"].get<std::uint64_t>() ==
                  static_cast<std::uint64_t>(scalar_sql(s->database_path().string(),
                      "SELECT SUM(prompt_tokens) FROM usage_ledger")),
                  "usage_ledger_summary prompt_tokens equals SQL SUM (zero error)");

            const auto sum_main = s->usage_ledger_summary({{"kind", "main"}});
            check(sum_main["totals"]["rows"].get<int>() == 3,
                  "usage_ledger_summary kind filter works");

            const auto j_exp = s->usage_ledger_export((base / "u.jsonl").string(), "jsonl");
            const auto c_exp = s->usage_ledger_export((base / "u.csv").string(), "csv");
            check(j_exp.value("ok", false) && j_exp.value("reconciled", false) &&
                  line_count((base / "u.jsonl").string()) == 6,
                  "usage_ledger_export JSONL reconciles row/token totals with DB");
            check(c_exp.value("ok", false) && c_exp.value("reconciled", false) &&
                  line_count((base / "u.csv").string()) == 7,
                  "usage_ledger_export CSV reconciles row/token totals with DB");

            const auto on_rec = s->reconcile_storage_integrity();
            if (!on_rec.value("ok", false)) {
                std::printf("online reconcile detail: %s\n", on_rec.dump().c_str());
            }
            check(on_rec.value("ok", false) && on_rec["user_version"] == 5,
                  "online reconcile_storage_integrity passes with user_version=5");
            if (on_rec["checked_ref_blobs"].get<int>() >= 1) {
                check(on_rec["bad_ref_blobs"] == 0, "all artifact_refs blobs exist with exact byte size");
            }

            const auto backup = jing::create_state_backup(base / "state", base / "dest", &(*s));
            check(backup.has_value() && backup->reconciled,
                  "create_state_backup auto-reconciles and returns reconciled=true");
            if (!backup.has_value()) {
                std::printf("backup error: %s\n", backup.error().c_str());
                throw std::runtime_error("backup failed");
            }
            const auto bpath = std::filesystem::path(backup->path);
            {
                std::ifstream mf(bpath / "manifest.json");
                nlohmann::json m;
                mf >> m;
                std::printf("R12 manifest versions: user_version=%d archive_user_version=%d\n",
                            m["user_version"].get<int>(), m.value("archive_user_version", -1));
                check(m["user_version"] == 5, "backup manifest records real main user_version=5 (not hardcoded 4)");
                check(m["archive_user_version"] == 4, "backup manifest archive_user_version matches real archive schema (4)");
            }
            check(jing::reconcile_state_backup(bpath).value("ok", false),
                  "reconcile_state_backup passes on clean backup");

            {
                sqlite3 *db = nullptr;
                sqlite3_open((bpath / "jing.sqlite3").string().c_str(), &db);
                const std::string sql = std::string("INSERT INTO events(session_id, seq, ts, channel, kind, title, text) VALUES('") +
                    sid1 + "', 999999, 1, 'conversation', 'user', 'x', 'tamper row');";
                char *errmsg = nullptr;
                const int erc = sqlite3_exec(db, sql.c_str(), nullptr, nullptr, &errmsg);
                if (erc != SQLITE_OK) std::printf("tamper insert failed: %s\n", errmsg ? errmsg : "?");
                if (errmsg) sqlite3_free(errmsg);
                sqlite3_close(db);
            }
            const auto bad1 = jing::reconcile_state_backup(bpath);
            check(!bad1.value("ok", true) && !bad1["mismatches"].empty(),
                  "tampered backup DB row is caught by reconcile_state_backup");

            std::filesystem::remove_all(bpath);
            const auto backup2 = jing::create_state_backup(base / "state", base / "dest", &(*s));
            check(backup2.has_value(), "second clean backup succeeds");
            if (backup2.has_value()) {
                const auto bpath2 = std::filesystem::path(backup2->path);
                {
                    std::ofstream extra(bpath2 / "blobs" / "rogue_blob_file", std::ios::binary);
                    extra << "rogue bytes";
                }
                const auto bad2 = jing::reconcile_state_backup(bpath2);
                check(!bad2.value("ok", true), "extra blob in backup is caught by reconcile_state_backup");
            }
            rc = 0;
        }
    } catch (const std::exception &e) {
        std::printf("EXCEPTION: %s\n", e.what());
        rc = 1;
    }
    std::error_code ec;
    std::filesystem::remove_all(base, ec);
    if (failures > 0) rc = 1;
    std::printf(rc == 0 ? "R12 usage/backup reconcile ALL PASSED\n" : "R12 usage/backup reconcile FAILED (%d)\n", failures);
    return rc;
}
