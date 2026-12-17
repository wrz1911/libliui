#include <cstdio>
#include <filesystem>
#include <string>
#include <unistd.h>

#include "session_store.hpp"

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
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() /
        ("libliui-jing-session-test-" +
         std::to_string(static_cast<long long>(::getpid())));
    std::error_code error;
    std::filesystem::remove_all(root, error);

    std::string first_id;
    {
        auto opened = jing::SessionStore::open(root.string());
        check(opened.has_value(), "open session store");
        if (!opened) {
            return 1;
        }
        jing::SessionStore store = std::move(*opened);
        check(store.create_new(), "create first session");
        first_id = store.current_id();
        check(store.append(jing::Entry::Channel::conversation,
                           jing::Entry::Kind::user, "你", "第一个愿望"),
              "append first user entry");
        check(store.current_title() == "第一个愿望",
              "first wish becomes the session title");
        check(store.append(jing::Entry::Channel::system,
                           jing::Entry::Kind::tool, "shell · 命令",
                           "printf hello"),
              "append system entry");
        check(store.append(jing::Entry::Channel::conversation,
                           jing::Entry::Kind::assistant, "景", "完成"),
              "append assistant entry");
        nlohmann::json history = nlohmann::json::array();
        history.push_back({{"role", "user"}, {"content", "第一个愿望"}});
        check(store.set_agent_history(history),
              "set Agent history");
        check(store.save_agent_history(), "save Agent history");
        check(store.sessions().size() == 1,
              "first session is listed");

        check(store.create_new(), "create second session");
        const std::string second_id = store.current_id();
        check(second_id != first_id, "second session has a new id");
        check(store.append(jing::Entry::Channel::conversation,
                           jing::Entry::Kind::user, "你", "第二个愿望"),
              "append second session entry");
        check(store.switch_to(first_id), "switch back to first session");
        check(store.entries().size() == 3,
              "first session entries restored");
        check(store.entries().front().channel ==
                  jing::Entry::Channel::conversation &&
                  store.entries()[1].channel ==
                      jing::Entry::Channel::system,
              "session channels restored");
        check(store.agent_history().size() == 1,
              "Agent history restored");
        check(store.sessions().size() == 2,
              "two sessions listed");
    }

    {
        auto reopened =
            jing::SessionStore::open(root.string());
        check(reopened.has_value(), "reopen session store");
        if (!reopened) {
            return 1;
        }
        jing::SessionStore store = std::move(*reopened);
        check(store.sessions().size() == 2,
              "sessions persist across reopen");
        check(store.switch_to(first_id),
              "switch to persisted session");
        check(store.entries().size() == 3,
              "persisted entries restored");
        check(store.current_title() == "第一个愿望",
              "persisted title restored");
        check(store.agent_history().size() == 1,
              "persisted Agent history restored");
    }

    std::filesystem::remove_all(root, error);
    return failures == 0 ? 0 : 1;
}
