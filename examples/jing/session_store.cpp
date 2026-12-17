#include "session_store.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <unistd.h>

namespace jing {
namespace {

std::atomic<std::uint64_t> session_counter{0};

std::int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string new_session_id() {
    return std::to_string(now_ms()) + "-" +
           std::to_string(static_cast<long long>(::getpid())) + "-" +
           std::to_string(++session_counter);
}

std::string view_string(const nlohmann::json &value, const char *key) {
    if (!value.is_object() || !value.contains(key) ||
        !value[key].is_string()) {
        return {};
    }
    return value[key].get<std::string>();
}

std::string session_title_from(std::string_view text) {
    while (!text.empty() &&
           (static_cast<unsigned char>(text.front()) == ' ' ||
            static_cast<unsigned char>(text.front()) == '\t' ||
            static_cast<unsigned char>(text.front()) == '\n')) {
        text.remove_prefix(1);
    }
    std::string title;
    std::size_t count = 0;
    for (const char character : text) {
        if (character == '\n' || character == '\r') {
            break;
        }
        title.push_back(character);
        if ((static_cast<unsigned char>(character) & 0xC0u) != 0x80u) {
            ++count;
            if (count >= 24) {
                break;
            }
        }
    }
    while (!title.empty() && title.back() == ' ') {
        title.pop_back();
    }
    return title.empty() ? "新对话" : title;
}

std::string channel_name(Entry::Channel channel) {
    return channel == Entry::Channel::system ? "system" : "conversation";
}

std::string kind_name(Entry::Kind kind) {
    switch (kind) {
        case Entry::Kind::user:
            return "user";
        case Entry::Kind::assistant:
            return "assistant";
        case Entry::Kind::tool:
            return "tool";
        case Entry::Kind::error:
            return "error";
    }
    return "assistant";
}

Entry::Channel parse_channel(std::string_view value) {
    return value == "system" ? Entry::Channel::system
                             : Entry::Channel::conversation;
}

Entry::Kind parse_kind(std::string_view value) {
    if (value == "user") {
        return Entry::Kind::user;
    }
    if (value == "tool") {
        return Entry::Kind::tool;
    }
    if (value == "error") {
        return Entry::Kind::error;
    }
    return Entry::Kind::assistant;
}

bool write_text_atomic(const std::filesystem::path &path,
                       std::string_view text) {
    const std::filesystem::path temporary = path.string() + ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        if (!file) {
            return false;
        }
        file.write(text.data(), static_cast<std::streamsize>(text.size()));
        if (!file) {
            return false;
        }
    }
    std::error_code error;
    std::filesystem::rename(temporary, path, error);
    return !error;
}

std::string read_file(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return {};
    }
    return std::string((std::istreambuf_iterator<char>(file)),
                       std::istreambuf_iterator<char>());
}

} // namespace

std::expected<SessionStore, std::string>
SessionStore::open(std::string_view root) {
    SessionStore store;
    store.root_ = std::filesystem::path(std::string(root));
    store.sessions_dir_ = store.root_ / "sessions";
    std::error_code error;
    std::filesystem::create_directories(store.sessions_dir_, error);
    if (error) {
        return std::unexpected("不能创建会话目录: " + error.message());
    }
    store.reload_sessions();
    return store;
}

void SessionStore::reload_sessions() {
    summaries_.clear();
    std::error_code error;
    for (const auto &entry :
         std::filesystem::directory_iterator(sessions_dir_, error)) {
        if (error) {
            break;
        }
        if (entry.path().extension() != ".json") {
            continue;
        }
        const std::string filename = entry.path().filename().string();
        if (!filename.ends_with(".meta.json")) {
            continue;
        }
        try {
            const nlohmann::json meta =
                nlohmann::json::parse(read_file(entry.path()));
            SessionSummary summary;
            summary.id = view_string(meta, "id");
            summary.title = view_string(meta, "title");
            summary.created_at = meta.value("created_at", std::int64_t{0});
            summary.updated_at = meta.value("updated_at", std::int64_t{0});
            summary.entry_count =
                meta.value("entry_count", std::uint64_t{0});
            if (!summary.id.empty()) {
                summaries_.push_back(std::move(summary));
            }
        } catch (...) {
            continue;
        }
    }
    std::sort(summaries_.begin(), summaries_.end(),
              [](const SessionSummary &left,
                 const SessionSummary &right) {
                  return left.updated_at > right.updated_at;
              });
}

void SessionStore::update_current_summary() {
    if (current_id_.empty()) {
        return;
    }
    auto found = std::find_if(
        summaries_.begin(), summaries_.end(),
        [&](const SessionSummary &summary) {
            return summary.id == current_id_;
        });
    if (found == summaries_.end()) {
        SessionSummary summary;
        summary.id = current_id_;
        summary.title = current_title_;
        summary.created_at = created_at_;
        summary.updated_at = updated_at_;
        summary.entry_count = entries_.size();
        summaries_.push_back(std::move(summary));
    } else {
        found->title = current_title_;
        found->updated_at = updated_at_;
        found->entry_count = entries_.size();
    }
    std::sort(summaries_.begin(), summaries_.end(),
              [](const SessionSummary &left,
                 const SessionSummary &right) {
                  return left.updated_at > right.updated_at;
              });
}

bool SessionStore::write_meta() {
    if (current_id_.empty()) {
        return false;
    }
    nlohmann::json meta;
    meta["id"] = current_id_;
    meta["title"] = current_title_;
    meta["created_at"] = created_at_;
    meta["updated_at"] = updated_at_;
    meta["entry_count"] = entries_.size();
    return write_text_atomic(
        sessions_dir_ / (current_id_ + ".meta.json"), meta.dump());
}

bool SessionStore::write_history() {
    if (current_id_.empty()) {
        return false;
    }
    return write_text_atomic(
        sessions_dir_ / (current_id_ + ".agent.json"), history_.dump());
}

bool SessionStore::create_new() {
    current_id_ = new_session_id();
    current_title_ = "新对话";
    created_at_ = now_ms();
    updated_at_ = created_at_;
    entries_.clear();
    history_ = nlohmann::json::array();
    next_entry_id_ = 1;
    if (!write_meta()) {
        current_id_.clear();
        return false;
    }
    update_current_summary();
    return true;
}

bool SessionStore::load_current(std::string_view id) {
    auto found = std::find_if(
        summaries_.begin(), summaries_.end(),
        [&](const SessionSummary &summary) { return summary.id == id; });
    if (found == summaries_.end()) {
        return false;
    }
    std::vector<Entry> entries;
    std::ifstream file(sessions_dir_ /
                           (found->id + ".jsonl"),
                       std::ios::binary);
    std::string line;
    while (std::getline(file, line)) {
        if (line.empty()) {
            continue;
        }
        try {
            const nlohmann::json value = nlohmann::json::parse(line);
            Entry entry;
            entry.channel =
                parse_channel(view_string(value, "channel"));
            entry.kind = parse_kind(view_string(value, "kind"));
            entry.id =
                value.value("id", std::uint64_t{entries.size() + 1});
            entry.title = view_string(value, "title");
            entry.text = view_string(value, "text");
            entries.push_back(std::move(entry));
        } catch (...) {
            continue;
        }
    }
    std::uint64_t max_id = 0;
    for (const Entry &entry : entries) {
        max_id = std::max(max_id, entry.id);
    }
    nlohmann::json history = nlohmann::json::array();
    const std::string history_text =
        read_file(sessions_dir_ / (found->id + ".agent.json"));
    if (!history_text.empty()) {
        try {
            const nlohmann::json parsed =
                nlohmann::json::parse(history_text);
            if (parsed.is_array()) {
                history = parsed;
            }
        } catch (...) {
        }
    }
    current_id_ = found->id;
    current_title_ = found->title;
    created_at_ = found->created_at;
    updated_at_ = found->updated_at;
    entries_ = std::move(entries);
    history_ = std::move(history);
    next_entry_id_ = max_id + 1;
    return true;
}

bool SessionStore::switch_to(std::string_view id) {
    return load_current(id);
}

bool SessionStore::append(Entry::Channel channel, Entry::Kind kind,
                          std::string title, std::string text) {
    if (current_id_.empty()) {
        return false;
    }
    Entry entry;
    entry.id = next_entry_id_++;
    entry.channel = channel;
    entry.kind = kind;
    entry.title = std::move(title);
    entry.text = std::move(text);
    if (current_title_ == "新对话" &&
        kind == Entry::Kind::user &&
        !entry.text.empty()) {
        current_title_ = session_title_from(entry.text);
    }
    entries_.push_back(std::move(entry));
    updated_at_ = now_ms();
    if (!write_meta()) {
        return false;
    }
    const Entry &saved = entries_.back();
    nlohmann::json line;
    line["id"] = saved.id;
    line["channel"] = channel_name(saved.channel);
    line["kind"] = kind_name(saved.kind);
    line["title"] = saved.title;
    line["text"] = saved.text;
    {
        std::ofstream file(sessions_dir_ / (current_id_ + ".jsonl"),
                           std::ios::binary | std::ios::app);
        if (!file) {
            return false;
        }
        file << line.dump() << '\n';
        if (!file) {
            return false;
        }
    }
    update_current_summary();
    return true;
}

bool SessionStore::set_agent_history(nlohmann::json history) {
    if (!history.is_array()) {
        return false;
    }
    history_ = std::move(history);
    return true;
}

bool SessionStore::save_agent_history() {
    return write_history();
}

} // namespace jing
