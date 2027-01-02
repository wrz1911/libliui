#include "session_workspace.hpp"

#include <sys/mman.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstring>
#include <filesystem>
#include <fstream>

#include "session_store.hpp"

extern char **environ;

namespace jing::app {
namespace {

std::string trim_ws(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '\t')) {
        s.pop_back();
    }
    std::size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
    return s.substr(i);
}

std::vector<std::string> non_empty_lines(const std::string &s) {
    std::vector<std::string> out;
    std::size_t pos = 0;
    while (pos < s.size()) {
        std::size_t end = s.find('\n', pos);
        if (end == std::string::npos) end = s.size();
        std::string line = s.substr(pos, end - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!trim_ws(line).empty()) out.push_back(line);
        pos = end + 1;
    }
    return out;
}

struct GitOut {
    bool ok = false;
    int exit_code = -1;
    std::string out;
    std::string err;
};

// argv 直接 posix_spawn（不经 shell，杜绝路径/分支名注入）；stdout 走管道、stderr 走 memfd 防阻塞并保 stdout 纯净。
GitOut run_git(const std::filesystem::path &cwd,
               const std::vector<std::string> &tail,
               std::chrono::milliseconds timeout = std::chrono::milliseconds(20000)) {
    GitOut r;
    std::vector<std::string> full = {
        "git", "--no-pager",
        "-c", "core.fsmonitor=false",
        "-c", "core.hooksPath=/dev/null",
        "-c", "credential.helper=",
        "-c", "core.pager=cat",
        "-c", "commit.gpgsign=false",
    };
    if (!cwd.empty()) {
        full.push_back("-C");
        full.push_back(cwd.string());
    }
    for (const auto &t : tail) full.push_back(t);

    std::vector<char *> argv;
    argv.reserve(full.size() + 1);
    for (auto &s : full) argv.push_back(s.data());
    argv.push_back(nullptr);

    int out_pipe[2] = {-1, -1};
    if (::pipe2(out_pipe, O_CLOEXEC) != 0) {
        r.err = "pipe2 failed";
        return r;
    }
    const int raw_err_fd = ::memfd_create("jing-git-err", MFD_CLOEXEC);
    const int err_fd = raw_err_fd >= 0 ? ::fcntl(raw_err_fd, F_DUPFD_CLOEXEC, 10) : -1;
    if (raw_err_fd >= 0) ::close(raw_err_fd);
    if (err_fd < 0) {
        ::close(out_pipe[0]);
        ::close(out_pipe[1]);
        r.err = "cannot create stderr memfd";
        return r;
    }

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&actions, out_pipe[1], STDOUT_FILENO);
    posix_spawn_file_actions_adddup2(&actions, err_fd, STDERR_FILENO);
    posix_spawn_file_actions_addclose(&actions, out_pipe[0]);
    posix_spawn_file_actions_addclose(&actions, out_pipe[1]);
    posix_spawn_file_actions_addclose(&actions, err_fd);

    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP);
    posix_spawnattr_setpgroup(&attr, 0);

    pid_t pid = -1;
    const int rc = ::posix_spawnp(&pid, "git", &actions, &attr, argv.data(), environ);
    posix_spawnattr_destroy(&attr);
    posix_spawn_file_actions_destroy(&actions);
    ::close(out_pipe[1]);  // 只关父进程 stdout 写端；err_fd 父进程保留待子进程结束后读取
    if (rc != 0) {
        ::close(out_pipe[0]);
        ::close(err_fd);
        r.err = std::string("posix_spawn git failed: ") + std::strerror(rc);
        return r;
    }

    ::fcntl(out_pipe[0], F_SETFL, ::fcntl(out_pipe[0], F_GETFL, 0) | O_NONBLOCK);
    std::string out_buf;
    char buf[16384];
    bool pipe_open = true;
    bool child_done = false;
    int status = 0;
    bool timed_out = false;
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!child_done || pipe_open) {
        if (!child_done && ::waitpid(pid, &status, WNOHANG) == pid) {
            child_done = true;
        }
        if (pipe_open) {
            for (;;) {
                const ssize_t n = ::read(out_pipe[0], buf, sizeof(buf));
                if (n > 0) {
                    out_buf.append(buf, static_cast<std::size_t>(n));
                    continue;
                }
                if (n == 0) pipe_open = false;
                else if (errno != EAGAIN && errno != EINTR) pipe_open = false;
                break;
            }
        }
        if (!child_done && std::chrono::steady_clock::now() > deadline) {
            timed_out = true;
            ::kill(-pid, SIGKILL);
            ::kill(pid, SIGKILL);
            while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
            child_done = true;
            while (true) {
                const ssize_t n = ::read(out_pipe[0], buf, sizeof(buf));
                if (n <= 0) break;
                out_buf.append(buf, static_cast<std::size_t>(n));
            }
            pipe_open = false;
            break;
        }
        if (!child_done || pipe_open) {
            struct pollfd pfd{out_pipe[0], POLLIN, 0};
            ::poll(&pfd, 1, pipe_open ? 20 : 5);
        }
    }
    if (!child_done) {
        ::kill(-pid, SIGKILL);
        while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    }
    ::close(out_pipe[0]);

    // 子进程已完全退出，stderr 写入端已关闭；读取 memfd 全部内容：
    ::lseek(err_fd, 0, SEEK_SET);
    std::string err_buf;
    for (;;) {
        const ssize_t n = ::read(err_fd, buf, sizeof(buf));
        if (n <= 0) break;
        err_buf.append(buf, static_cast<std::size_t>(n));
    }
    ::close(err_fd);

    r.out = out_buf;
    r.err = err_buf;
    r.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    if (timed_out) {
        r.err = (r.err.empty() ? "" : r.err + "\n") + "git command timed out";
        r.exit_code = -1;
    }
    r.ok = (r.exit_code == 0);
    return r;
}

std::string git_err_msg(const GitOut &g, const std::string &prefix) {
    const std::string detail = !trim_ws(g.err).empty() ? trim_ws(g.err) : trim_ws(g.out);
    return detail.empty() ? prefix : (prefix + ": " + detail);
}

std::string sid_token(std::string_view sid) {
    std::uint32_t h = 2166136261u;
    for (unsigned char c : sid) {
        h ^= c;
        h *= 16777619u;
    }
    const char *hex = "0123456789abcdef";
    std::string out(8, '0');
    for (int i = 0; i < 8; ++i) {
        out[7 - i] = hex[h & 0xfu];
        h >>= 4;
    }
    return out;
}

bool valid_env_name(std::string_view name) {
    if (name.empty() || name == "." || name == "..") return false;
    for (unsigned char c : name) {
        if (!(std::isalnum(c) || c == '_' || c == '-' || c == '.')) return false;
    }
    return true;
}

std::optional<std::string> kv_get(SessionStore &store, const std::string &key) {
    auto v = store.app_setting(key);
    if (!v || v->empty()) return std::nullopt;
    return *v;
}

void kv_set(SessionStore &store, const std::string &key, const std::string &val) {
    (void)store.set_app_setting(key, val);
}

std::filesystem::path session_base_root(SessionStore &store, const std::string &sid) {
    if (const auto v = kv_get(store, "workspace_root:" + sid)) {
        return std::filesystem::path(*v);
    }
    if (const auto v = kv_get(store, "workspace_root")) {
        return std::filesystem::path(*v);
    }
    return {};
}

bool is_dir_existing(const std::filesystem::path &p) {
    std::error_code ec;
    return !p.empty() && std::filesystem::is_directory(p, ec);
}

} // namespace

WorkspaceOpResult session_workspace_info(SessionStore &store,
                                         std::string_view session_id,
                                         bool export_patch) {
    WorkspaceOpResult r;
    const std::string sid(session_id);
    if (sid.empty()) {
        r.error = "session_id 不能为空";
        return r;
    }
    const std::string mode = kv_get(store, "workspace_mode:" + sid).value_or("shared");
    const auto ws_root = kv_get(store, "workspace_root:" + sid)
                             .value_or(session_base_root(store, sid).string());
    r.data = {
        {"session_id", sid},
        {"mode", mode},
        {"workspace_root", ws_root},
    };

    std::optional<std::string> wt_path_opt = kv_get(store, "worktree_path:" + sid);
    if (!wt_path_opt && mode == "worktree") wt_path_opt = ws_root.empty() ? std::nullopt : std::optional<std::string>(ws_root);
    if (!wt_path_opt || wt_path_opt->empty()) {
        r.ok = true;
        r.data["worktree_exists"] = false;
        return r;
    }

    const std::filesystem::path wt_path(*wt_path_opt);
    r.data["worktree_path"] = wt_path.string();
    if (!is_dir_existing(wt_path)) {
        r.data["worktree_exists"] = false;
        r.data["warning"] = "worktree 目录当前不在磁盘上（可能已被外部移除）";
        r.ok = true;
        return r;
    }

    const auto base_commit = kv_get(store, "worktree_base:" + sid).value_or("HEAD");
    const auto branch_g = run_git(wt_path, {"rev-parse", "--abbrev-ref", "HEAD"});
    const auto head_g = run_git(wt_path, {"rev-parse", "HEAD"});
    const auto status_g = run_git(wt_path, {"status", "--porcelain", "--untracked-files=normal"});
    const auto untracked_g = run_git(wt_path, {"ls-files", "--others", "--exclude-standard"});
    const auto ahead_g = run_git(wt_path, {"rev-list", "--count", base_commit + "..HEAD"});

    const std::string branch = branch_g.ok ? trim_ws(branch_g.out) : kv_get(store, "worktree_branch:" + sid).value_or("");
    const std::string head_commit = head_g.ok ? trim_ws(head_g.out) : "";
    std::vector<std::string> dirty_files = status_g.ok ? non_empty_lines(status_g.out) : std::vector<std::string>{};
    std::vector<std::string> untracked_files = untracked_g.ok ? non_empty_lines(untracked_g.out) : std::vector<std::string>{};
    long long commits_ahead = 0;
    if (ahead_g.ok) {
        try { commits_ahead = std::stoll(trim_ws(ahead_g.out)); } catch (...) {}
    }

    r.data["branch"] = branch;
    r.data["base_commit"] = base_commit;
    r.data["head_commit"] = head_commit;
    r.data["commits_ahead"] = commits_ahead;
    r.data["dirty_files"] = dirty_files;
    r.data["untracked_files"] = untracked_files;
    r.data["dirty"] = !dirty_files.empty();
    r.data["worktree_exists"] = true;

    if (export_patch) {
        const auto diff_g = run_git(wt_path, {"diff", "--no-ext-diff", "--binary", base_commit});
        if (!diff_g.ok) {
            r.ok = false;
            r.error = git_err_msg(diff_g, "生成 worktree patch 失败");
            return r;
        }
        std::error_code ec;
        const std::filesystem::path exp_dir = store.root() / "exports";
        std::filesystem::create_directories(exp_dir, ec);
        const std::filesystem::path patch_path = exp_dir / (sid + "-worktree.patch");
        {
            std::ofstream ofs(patch_path, std::ios::binary | std::ios::trunc);
            if (!ofs) {
                r.ok = false;
                r.error = "写入 patch 文件失败: " + patch_path.string();
                return r;
            }
            ofs.write(diff_g.out.data(), static_cast<std::streamsize>(diff_g.out.size()));
        }
        r.data["patch_path"] = patch_path.string();
        r.data["patch_bytes"] = diff_g.out.size();
        r.data["patch_note"] = "patch 含已跟踪文件相对 base_commit 的已提交与未提交改动；untracked_files 列出的新文件未纳入 diff，需单独复制";
    }
    r.ok = true;
    return r;
}

WorkspaceOpResult session_workspace_enable_worktree(
    SessionStore &store, std::string_view session_id,
    std::optional<std::string> source_repo,
    std::optional<std::string> base_ref,
    bool include_uncommitted,
    const std::vector<std::string> &env_links) {
    WorkspaceOpResult r;
    const std::string sid(session_id);
    if (sid.empty()) {
        r.error = "session_id 不能为空";
        return r;
    }
    for (const auto &name : env_links) {
        if (!valid_env_name(name)) {
            r.error = "env_links 只接受简单目录/文件名（字母数字及 _ - .，禁止路径分隔符与 ..）: " + name;
            return r;
        }
    }

    // 已绑定且目录仍存在 -> 幂等复用并补齐显式请求的 env_links：
    if (const auto existing_wt = kv_get(store, "worktree_path:" + sid)) {
        if (is_dir_existing(*existing_wt)) {
            if (source_repo && !source_repo->empty()) {
                if (const auto cur_src = kv_get(store, "worktree_source_repo:" + sid)) {
                    std::error_code rec;
                    const auto new_abs = std::filesystem::weakly_canonical(std::filesystem::absolute(*source_repo, rec), rec).string();
                    const auto old_abs = std::filesystem::weakly_canonical(std::filesystem::absolute(*cur_src, rec), rec).string();
                    if (!new_abs.empty() && !old_abs.empty() && new_abs != old_abs) {
                        r.error = "该会话已绑定源仓库 " + *cur_src + " 的 worktree，不能静默改用不同 source_repo；请先 cleanup 后重建";
                        return r;
                    }
                }
            }
            if (const auto src_repo_opt = kv_get(store, "worktree_source_repo:" + sid)) {
                for (const auto &name : env_links) {
                    const auto sdir = std::filesystem::path(*src_repo_opt) / name;
                    const auto dpath = std::filesystem::path(*existing_wt) / name;
                    std::error_code sec, dec;
                    if (std::filesystem::exists(sdir, sec) && !std::filesystem::exists(dpath, dec)) {
                        std::filesystem::create_symlink(sdir, dpath, dec);
                    }
                }
            }
            kv_set(store, "workspace_mode:" + sid, "worktree");
            kv_set(store, "workspace_root:" + sid, *existing_wt);
            auto info = session_workspace_info(store, sid, false);
            info.data["reused"] = true;
            return info;
        }
    }

    // 解析源仓库（显式 source_repo 优先，其次会话当前 workspace_root）：
    std::filesystem::path src_path;
    if (source_repo && !source_repo->empty()) {
        src_path = std::filesystem::path(*source_repo);
    } else {
        src_path = session_base_root(store, sid);
    }
    if (src_path.empty()) {
        r.error = "未指定源仓库路径，且会话未配置 workspace_root";
        return r;
    }
    std::error_code ec;
    src_path = std::filesystem::absolute(src_path, ec).lexically_normal();
    if (!is_dir_existing(src_path)) {
        r.error = "源仓库目录不存在: " + src_path.string();
        return r;
    }
    const auto top_g = run_git(src_path, {"rev-parse", "--show-toplevel"});
    if (!top_g.ok || trim_ws(top_g.out).empty()) {
        r.error = git_err_msg(top_g, "源目录不是 git 仓库");
        return r;
    }
    const std::filesystem::path repo_root = std::filesystem::path(trim_ws(top_g.out)).lexically_normal();

    const std::string ref = (base_ref && !base_ref->empty()) ? *base_ref : "HEAD";
    const auto base_g = run_git(repo_root, {"rev-parse", "--verify", ref + "^{commit}"});
    if (!base_g.ok) {
        r.error = git_err_msg(base_g, "无效的 base_ref: " + ref);
        return r;
    }
    const std::string base_commit = trim_ws(base_g.out);

    const auto dirty_g = run_git(repo_root, {"status", "--porcelain", "--untracked-files=normal"});
    const std::vector<std::string> base_dirty_files = dirty_g.ok ? non_empty_lines(dirty_g.out) : std::vector<std::string>{};

    const std::string token = sid_token(sid);
    const std::string repo_name = repo_root.filename().string().empty() ? "repo" : repo_root.filename().string();
    const std::filesystem::path wt_parent = repo_root.parent_path() / ".jing-worktrees";
    const std::filesystem::path wt_path = wt_parent / (repo_name + "-" + token);
    const std::string branch = "jing/session-" + token;
    std::filesystem::create_directories(wt_parent, ec);

    const auto add_g = run_git(repo_root, {"worktree", "add", "-b", branch, wt_path.string(), base_commit});
    if (!add_g.ok) {
        r.error = git_err_msg(add_g, "git worktree add 失败");
        return r;
    }

    std::vector<std::string> linked_env, skipped_env;
    if (include_uncommitted && !base_dirty_files.empty()) {
        const auto patch_g = run_git(repo_root, {"diff", "--no-ext-diff", "--binary", "HEAD"});
        if (!patch_g.ok) {
            r.error = git_err_msg(patch_g, "读取源未提交 diff 失败（worktree 已创建于 " + wt_path.string() + "）");
            r.data["worktree_path"] = wt_path.string();
            return r;
        }
        if (!patch_g.out.empty()) {
            std::error_code pec;
            const auto tmp_patch = store.root() / "exports" / (sid + "-include-uncommitted.tmp.patch");
            std::filesystem::create_directories(tmp_patch.parent_path(), pec);
            {
                std::ofstream ofs(tmp_patch, std::ios::binary | std::ios::trunc);
                ofs.write(patch_g.out.data(), static_cast<std::streamsize>(patch_g.out.size()));
            }
            const auto ap = run_git(wt_path, {"apply", "--whitespace=nowarn", tmp_patch.string()});
            std::filesystem::remove(tmp_patch, pec);
            if (!ap.ok) {
                r.error = git_err_msg(ap, "未提交改动带入 worktree 失败（worktree 已保留在 " + wt_path.string() + "，未静默忽略）");
                r.data["worktree_path"] = wt_path.string();
                r.data["worktree_created_but_uncommitted_failed"] = true;
                return r;
            }
        }
    }

    for (const auto &name : env_links) {
        const auto sdir = repo_root / name;
        const auto dpath = wt_path / name;
        std::error_code sec, dec;
        if (!std::filesystem::exists(sdir, sec)) {
            skipped_env.push_back(name + " (源不存在)");
            continue;
        }
        if (std::filesystem::exists(dpath, dec)) {
            skipped_env.push_back(name + " (目标已存在)");
            continue;
        }
        std::filesystem::create_symlink(sdir, dpath, dec);
        if (dec) skipped_env.push_back(name + " (软链失败: " + dec.message() + ")");
        else linked_env.push_back(name);
    }

    kv_set(store, "workspace_mode:" + sid, "worktree");
    kv_set(store, "worktree_path:" + sid, wt_path.string());
    kv_set(store, "worktree_branch:" + sid, branch);
    kv_set(store, "worktree_base:" + sid, base_commit);
    kv_set(store, "worktree_source_repo:" + sid, repo_root.string());
    kv_set(store, "workspace_root:" + sid, wt_path.string());

    auto info = session_workspace_info(store, sid, false);
    if (!info.ok) return info;
    info.data["reused"] = false;
    info.data["source_repo"] = repo_root.string();
    info.data["base_ref"] = ref;
    info.data["base_dirty"] = !base_dirty_files.empty();
    info.data["base_dirty_files"] = base_dirty_files;
    info.data["include_uncommitted"] = include_uncommitted;
    info.data["linked_env"] = linked_env;
    info.data["skipped_env"] = skipped_env;
    return info;
}

WorkspaceOpResult session_workspace_set_shared(
    SessionStore &store, std::string_view session_id,
    std::optional<std::string> workspace_root) {
    WorkspaceOpResult r;
    const std::string sid(session_id);
    if (sid.empty()) {
        r.error = "session_id 不能为空";
        return r;
    }
    const auto src_repo = kv_get(store, "worktree_source_repo:" + sid);
    std::string new_root;
    if (workspace_root && !workspace_root->empty()) {
        std::error_code ec;
        new_root = std::filesystem::absolute(std::filesystem::path(*workspace_root), ec).lexically_normal().string();
    } else if (src_repo && is_dir_existing(*src_repo)) {
        new_root = *src_repo;
    } else {
        new_root = session_base_root(store, sid).string();
    }
    kv_set(store, "workspace_mode:" + sid, "shared");
    if (!new_root.empty()) kv_set(store, "workspace_root:" + sid, new_root);
    return session_workspace_info(store, sid, false);
}

WorkspaceOpResult session_workspace_cleanup(
    SessionStore &store, std::string_view session_id, bool force) {
    WorkspaceOpResult r;
    const std::string sid(session_id);
    const auto wt_path_opt = kv_get(store, "worktree_path:" + sid);
    if (!wt_path_opt || wt_path_opt->empty()) {
        r.error = "该会话未绑定 worktree，无需清理";
        return r;
    }
    const std::filesystem::path wt_path(*wt_path_opt);
    const std::string branch = kv_get(store, "worktree_branch:" + sid).value_or("");
    std::filesystem::path source_repo;
    if (const auto s = kv_get(store, "worktree_source_repo:" + sid)) source_repo = *s;

    if (!is_dir_existing(wt_path)) {
        kv_set(store, "workspace_mode:" + sid, "shared");
        kv_set(store, "worktree_path:" + sid, "");
        kv_set(store, "worktree_branch:" + sid, "");
        if (!source_repo.empty() && is_dir_existing(source_repo)) {
            kv_set(store, "workspace_root:" + sid, source_repo.string());
        }
        r.ok = true;
        r.data = {{"cleaned", true}, {"already_missing", true}, {"session_id", sid}, {"workspace_mode", "shared"}};
        return r;
    }

    const auto status_g = run_git(wt_path, {"status", "--porcelain", "--untracked-files=normal"});
    const std::vector<std::string> dirty_files = status_g.ok ? non_empty_lines(status_g.out) : std::vector<std::string>{"(无法读取 git status)"};

    long long unmerged_count = 0;
    bool unmerged_known = false;
    const auto head_g = run_git(wt_path, {"rev-parse", "HEAD"});
    if (head_g.ok && !source_repo.empty()) {
        const std::string head = trim_ws(head_g.out);
        // head 已被源仓库当前分支包含则不算未合并工作：
        const auto anc = run_git(source_repo, {"merge-base", "--is-ancestor", head, "HEAD"});
        unmerged_known = true;
        if (!anc.ok) {
            const auto base_kv = kv_get(store, "worktree_base:" + sid).value_or("HEAD");
            const auto cnt_g = run_git(wt_path, {"rev-list", "--count", base_kv + "..HEAD"});
            if (cnt_g.ok) {
                try { unmerged_count = std::stoll(trim_ws(cnt_g.out)); } catch (...) { unmerged_count = 1; }
            } else {
                unmerged_count = 1;
            }
        }
    }

    if (!force && (!dirty_files.empty() || (unmerged_known && unmerged_count > 0))) {
        // 保护性拒绝属于原语正常业务结果（cleaned=false），返回完整明细供调用方/模型决策：
        r.ok = true;
        r.data = {
            {"ok", true},
            {"cleaned", false},
            {"refused", true},
            {"reason", "dirty_or_unmerged"},
            {"message", "worktree 存在未提交改动或未合并提交，未执行删除；确认放弃请显式传 force=true"},
            {"session_id", sid},
            {"worktree_path", wt_path.string()},
            {"dirty_files", dirty_files},
            {"unmerged_count", unmerged_count},
        };
        return r;
    }

    bool removed = false;
    std::string remove_warning;
    if (!source_repo.empty()) {
        const auto rm_g = run_git(source_repo, {"worktree", "remove", "--force", wt_path.string()});
        removed = rm_g.ok || !is_dir_existing(wt_path);
        if (!removed) {
            remove_warning = git_err_msg(rm_g, "git worktree remove 失败");
            (void)run_git(source_repo, {"worktree", "prune"});
        }
        if (!branch.empty() && branch.starts_with("jing/session-")) {
            (void)run_git(source_repo, {"branch", "-D", branch});
        }
    } else {
        std::error_code ec;
        std::filesystem::remove_all(wt_path, ec);
        removed = !ec;
    }

    kv_set(store, "workspace_mode:" + sid, "shared");
    kv_set(store, "worktree_path:" + sid, "");
    kv_set(store, "worktree_branch:" + sid, "");
    std::string restored_root = kv_get(store, "workspace_root:" + sid).value_or("");
    if (restored_root == wt_path.string() || restored_root.empty()) {
        if (!source_repo.empty() && is_dir_existing(source_repo)) {
            kv_set(store, "workspace_root:" + sid, source_repo.string());
            restored_root = source_repo.string();
        }
    }

    r.ok = removed;
    if (!removed) {
        r.error = remove_warning.empty() ? "worktree 目录清理未完成" : remove_warning;
    }
    r.data = {
        {"cleaned", removed},
        {"session_id", sid},
        {"worktree_path", wt_path.string()},
        {"worktree_exists_after", is_dir_existing(wt_path)},
        {"workspace_mode", "shared"},
        {"workspace_root", restored_root},
        {"branch_deleted_name", branch},
    };
    return r;
}

} // namespace jing::app
