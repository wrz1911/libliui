#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "agent.hpp"
#include "libliui/core/application.hpp"
#include "libliui/core/color.hpp"
#include "libliui/core/input.hpp"
#include "libliui/core/window.hpp"
#include "libliui/ui/button.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/document.hpp"
#include "libliui/ui/label.hpp"
#include "libliui/ui/scroll_area.hpp"
#include "libliui/ui/text_field.hpp"
#include "libliui/ui/theme.hpp"
#include "libliui/unix/unix.hpp"

namespace {

using libliui::core::Canvas;
using libliui::core::KeyEvent;
using libliui::core::PointerButton;
using libliui::core::PointerEvent;
using libliui::core::PointerEventType;
using libliui::core::Rect;
using libliui::core::TextInputEvent;
using libliui::ui::TextRole;
using libliui::ui::Theme;
using libliui::ui::ThemeColor;

constexpr float window_width = 980.0f;
constexpr float window_height = 760.0f;
constexpr float margin = 28.0f;

Rect chat_rect() {
    return Rect{margin, 112.0f, window_width - margin * 2.0f, 486.0f};
}

Rect input_panel_rect() {
    return Rect{margin, 620.0f, window_width - margin * 2.0f, 112.0f};
}

Rect input_field_rect() {
    const Rect panel = input_panel_rect();
    return Rect{panel.x + 20.0f, panel.y + 20.0f, panel.width - 164.0f,
                44.0f};
}

Rect send_button_rect() {
    const Rect panel = input_panel_rect();
    return Rect{panel.x + panel.width - 124.0f, panel.y + 20.0f, 104.0f,
                44.0f};
}

Rect approval_panel_rect() {
    return Rect{180.0f, 200.0f, 620.0f, 280.0f};
}

Rect approval_allow_rect() {
    const Rect panel = approval_panel_rect();
    return Rect{panel.x + panel.width - 216.0f,
                panel.y + panel.height - 58.0f, 92.0f, 40.0f};
}

Rect approval_deny_rect() {
    const Rect panel = approval_panel_rect();
    return Rect{panel.x + panel.width - 112.0f,
                panel.y + panel.height - 58.0f, 88.0f, 40.0f};
}

bool contains(const Rect &rect, float x, float y) {
    return x >= rect.x && x < rect.x + rect.width && y >= rect.y &&
           y < rect.y + rect.height;
}

bool has_non_space(std::string_view text) {
    for (const char character : text) {
        if (!std::isspace(static_cast<unsigned char>(character))) {
            return true;
        }
    }
    return false;
}

std::string trim_copy(std::string_view text) {
    std::size_t begin = 0;
    while (begin < text.size() &&
           std::isspace(static_cast<unsigned char>(text[begin]))) {
        ++begin;
    }
    std::size_t end = text.size();
    while (end > begin &&
           std::isspace(static_cast<unsigned char>(text[end - 1]))) {
        --end;
    }
    return std::string(text.substr(begin, end - begin));
}

void erase_last_codepoint(std::string &value) {
    if (value.empty()) {
        return;
    }
    value.pop_back();
    while (!value.empty() &&
           (static_cast<unsigned char>(value.back()) & 0xC0u) == 0x80u) {
        value.pop_back();
    }
}

std::string env_or(const char *name) {
    const char *value = std::getenv(name);
    return value != nullptr ? std::string(value) : std::string();
}

std::string environment_text() {
    const auto description =
        libliui::native::environment_description();
    if (description) {
        return *description;
    }
    return "环境探测失败: " +
           std::string(description.error().message);
}

std::string build_system_prompt(const std::string &environment) {
    std::string prompt =
        "你是景（jing），一扇实现愿望的窗口。"
        "用户说出愿望，你理解它，并用原生工具在真实系统中完成能够完成的"
        "部分。\n\n"
        "你运行在原生的 Linux/UNIX 工具环境中。提供的 shell 工具有"
        " 权限要求，会由界面请求用户明确确认。命令通过当前用户的系统 shell"
        " 执行，输出、退出码和错误都会真实返回。不要编造命令结果；看到工具"
        "结果后再继续。优先使用系统中已有的工具，不需要 Node.js 或"
        " JavaScript 层。\n\n"
        "每次调用 shell 前，如果命令可能修改文件、启动进程或影响系统，"
        "先用自然语言说明意图。回答使用用户的语言；面对风险或权限不足时"
        "诚实说明，不要假装已经完成。\n\n"
        "当前环境：\n";
    prompt += environment;
    return prompt;
}

struct Entry {
    enum class Kind {
        user,
        assistant,
        tool,
        error,
    };

    Kind kind = Kind::assistant;
    std::string title;
    std::string text;
};

struct QueuedEvent {
    enum class Kind {
        agent,
        approval,
    };

    Kind kind = Kind::agent;
    jing::AgentEvent agent;
    std::string command;
};

struct DocumentBuilder {
    struct Paragraph {
        std::size_t run = 0;
        float spacing_before = 0.0f;
        float spacing_after = 0.0f;
    };

    std::vector<libliui::ui::DocumentRun> runs;
    std::vector<Paragraph> paragraphs;

    void add(std::string_view text, TextRole role, ThemeColor color,
             float before = 0.0f, float after = 0.0f) {
        std::size_t start = 0;
        for (;;) {
            const std::size_t end = text.find('\n', start);
            const std::string_view line =
                text.substr(start, end == std::string_view::npos
                                       ? std::string_view::npos
                                       : end - start);
            libliui::ui::DocumentRun run;
            run.text = line;
            run.role = role;
            run.color = color;
            runs.push_back(run);
            paragraphs.push_back(
                Paragraph{runs.size() - 1, before, after});
            before = 0.0f;
            if (end == std::string_view::npos) {
                break;
            }
            start = end + 1;
        }
    }

    libliui::ui::DocumentDesc make(
        std::vector<libliui::ui::DocumentBlock> &blocks) const {
        blocks.clear();
        blocks.reserve(paragraphs.size());
        for (const Paragraph &paragraph : paragraphs) {
            blocks.push_back(libliui::ui::DocumentBlock{
                .runs = std::span<const libliui::ui::DocumentRun>(
                    runs.data() + paragraph.run, 1),
                .spacing_before = paragraph.spacing_before,
                .spacing_after = paragraph.spacing_after,
            });
        }
        return libliui::ui::DocumentDesc{.blocks = blocks};
    }
};

class App {
public:
    App() = default;
    App(const App &) = delete;
    App &operator=(const App &) = delete;
    ~App() { shutdown(); }

    libliui::core::Application *application = nullptr;
    libliui::core::Window *window = nullptr;
    std::unique_ptr<jing::Agent> agent;
    std::string status;
    unsigned frame_count = 0;

    void set_input_text(std::string text) { input_ = std::move(text); }

    void enqueue_agent(const jing::AgentEvent &event) {
        {
            std::lock_guard lock(queue_mutex_);
            events_.push_back(QueuedEvent{
                .kind = QueuedEvent::Kind::agent, .agent = event});
        }
        wake_ui();
    }

    bool request_approval(std::string_view command) {
        if (shutting_down_.load()) {
            return false;
        }
        {
            std::lock_guard lock(approval_mutex_);
            approval_waiting_ = true;
            approval_granted_ = false;
        }
        {
            std::lock_guard lock(queue_mutex_);
            events_.push_back(QueuedEvent{
                .kind = QueuedEvent::Kind::approval,
                .command = std::string(command)});
        }
        wake_ui();
        std::unique_lock lock(approval_mutex_);
        approval_cv_.wait(lock, [&] {
            return !approval_waiting_ || shutting_down_.load();
        });
        return approval_granted_ && !shutting_down_.load();
    }

    void resolve_approval(bool allow) {
        {
            std::lock_guard lock(approval_mutex_);
            approval_granted_ = allow;
            approval_waiting_ = false;
        }
        approval_command_.reset();
        approval_cv_.notify_all();
        request_frame();
    }

    bool shutting_down() const noexcept { return shutting_down_.load(); }

    void send_wish() {
        if (busy_ || !agent) {
            return;
        }
        std::string wish = trim_copy(input_);
        if (wish.empty()) {
            return;
        }
        if (worker_.joinable()) {
            worker_.join();
        }
        input_.clear();
        busy_ = true;
        status = "景正在思考…";
        entries_.push_back(Entry{.kind = Entry::Kind::user,
                                 .title = "你",
                                 .text = wish});
        scroll_to_bottom_ = true;
        request_frame();
        worker_ = std::thread([this, wish = std::move(wish)] {
            try {
                (void)agent->run_turn(wish);
            } catch (const std::exception &error) {
                enqueue_agent(jing::AgentEvent{
                    .kind = jing::AgentEventKind::error,
                    .title = "景",
                    .text = std::string("内部错误: ") + error.what()});
                enqueue_agent(jing::AgentEvent{
                    .kind = jing::AgentEventKind::turn_finished,
                    .title = "景",
                    .text = {}});
            } catch (...) {
                enqueue_agent(jing::AgentEvent{
                    .kind = jing::AgentEventKind::error,
                    .title = "景",
                    .text = "内部错误"});
                enqueue_agent(jing::AgentEvent{
                    .kind = jing::AgentEventKind::turn_finished,
                    .title = "景",
                    .text = {}});
            }
        });
    }

    void shutdown() {
        shutting_down_.store(true);
        {
            std::lock_guard lock(approval_mutex_);
            approval_waiting_ = false;
            approval_granted_ = false;
        }
        approval_cv_.notify_all();
        if (agent) {
            agent->cancel();
        }
        if (worker_.joinable()) {
            worker_.join();
        }
    }

    void handle_pointer(const PointerEvent &event) {
        if (approval_command_) {
            if (event.type == PointerEventType::press &&
                event.button == PointerButton::left) {
                if (contains(approval_allow_rect(), event.x, event.y)) {
                    resolve_approval(true);
                } else if (contains(approval_deny_rect(), event.x,
                                    event.y)) {
                    resolve_approval(false);
                }
            }
            return;
        }
        if (event.type == PointerEventType::scroll &&
            contains(chat_rect(), event.x, event.y)) {
            scroll_ += event.scroll_y * 48.0f;
            request_frame();
            return;
        }
        if (event.type != PointerEventType::press ||
            event.button != PointerButton::left) {
            return;
        }
        if (contains(send_button_rect(), event.x, event.y)) {
            send_wish();
            return;
        }
        if (contains(input_field_rect(), event.x, event.y)) {
            set_input_focus(true);
            return;
        }
        set_input_focus(false);
    }

    void handle_key(const KeyEvent &event) {
        if (!event.pressed) {
            return;
        }
        if (approval_command_) {
            if (!event.repeat &&
                (event.keysym == XKB_KEY_Return ||
                 event.keysym == XKB_KEY_KP_Enter)) {
                resolve_approval(true);
            } else if (event.keysym == XKB_KEY_Escape) {
                resolve_approval(false);
            }
            return;
        }
        if (event.keysym == XKB_KEY_Return ||
            event.keysym == XKB_KEY_KP_Enter) {
            if (input_focused_ && !event.repeat) {
                send_wish();
            }
            return;
        }
        if (event.keysym == XKB_KEY_Escape && input_focused_) {
            set_input_focus(false);
        }
    }

    void handle_text(const TextInputEvent &event) {
        if (!input_focused_) {
            return;
        }
        if (!event.commit.empty()) {
            input_.append(event.commit);
        }
        for (std::uint32_t i = 0; i < event.delete_before; ++i) {
            erase_last_codepoint(input_);
        }
        for (std::uint32_t i = 0; i < event.delete_after; ++i) {
            if (!input_.empty()) {
                erase_last_codepoint(input_);
            }
        }
        request_frame();
    }

    void handle_paste(std::string_view text) {
        if (!input_focused_) {
            return;
        }
        input_.append(text);
        request_frame();
    }

    void draw(Canvas &base, const Theme &theme) {
        const auto size = base.size();
        if (!size) {
            return;
        }
        libliui::ui::Canvas canvas(base, theme);
        (void)canvas.fill({0.0f, 0.0f, size->width, size->height}, 0.0f,
                          ThemeColor::bg);
        (void)canvas.fill_gradient({
                                        0.0f, 0.0f, size->width, 148.0f},
                                    0.0f, ThemeColor::surface,
                                    ThemeColor::bg);
        (void)canvas.draw_text(30.0f, 66.0f, "景", TextRole::display,
                               ThemeColor::text);
        (void)canvas.draw_text(30.0f, 94.0f, "实现愿望的窗口",
                               TextRole::caption,
                               ThemeColor::text_dim);
        if (!status.empty()) {
            libliui::ui::LabelDesc status_desc;
            status_desc.text = status;
            status_desc.role = TextRole::caption;
            status_desc.color = ThemeColor::text_dim;
            status_desc.align = libliui::ui::LabelAlign::right;
            (void)libliui::ui::draw_label(
                canvas, {380.0f, 50.0f, 572.0f, 24.0f}, status_desc);
        }

        const Rect chat = chat_rect();
        (void)canvas.fill(chat, 24.0f, ThemeColor::surface);
        (void)canvas.stroke(chat, 24.0f, 1.0f, ThemeColor::border);

        const Rect viewport{chat.x + 22.0f, chat.y + 18.0f,
                            chat.width - 44.0f, chat.height - 36.0f};
        DocumentBuilder builder;
        if (entries_.empty()) {
            builder.add("说出你的愿望，景会使用这台机器的原生工具完成它。",
                        TextRole::body, ThemeColor::text_dim);
        } else {
            for (const Entry &entry : entries_) {
                const ThemeColor title_color =
                    entry.kind == Entry::Kind::error
                        ? ThemeColor::danger
                        : entry.kind == Entry::Kind::tool
                              ? ThemeColor::text_dim
                              : ThemeColor::accent;
                const ThemeColor text_color =
                    entry.kind == Entry::Kind::tool
                        ? ThemeColor::text_dim
                        : ThemeColor::text;
                builder.add(entry.title, TextRole::label, title_color,
                            12.0f, 2.0f);
                builder.add(entry.text, TextRole::body, text_color,
                            0.0f, 8.0f);
            }
        }
        std::vector<libliui::ui::DocumentBlock> blocks;
        const libliui::ui::DocumentDesc document = builder.make(blocks);
        const auto layout =
            libliui::ui::measure_document(canvas, document,
                                          viewport.width);
        if (layout) {
            const float document_height =
                std::max(1.0f, layout->height);
            const float max_scroll =
                std::max(0.0f, document_height - viewport.height);
            if (scroll_to_bottom_) {
                scroll_ = max_scroll;
                scroll_to_bottom_ = false;
            }
            scroll_ = std::clamp(scroll_, 0.0f, max_scroll);
            libliui::ui::ScrollAreaDesc scroll;
            scroll.content_width = viewport.width;
            scroll.content_height = document_height;
            scroll.offset_y = scroll_;
            scroll.width = viewport.width;
            scroll.height = viewport.height;
            scroll.content =
                [&document, document_height](
                    libliui::ui::Canvas &content_canvas,
                    Rect content_rect) {
                    (void)libliui::ui::draw_document(
                        content_canvas,
                        Rect{content_rect.x, content_rect.y,
                             content_rect.width, document_height},
                        document);
                };
            (void)libliui::ui::draw_scroll_area(canvas, viewport, scroll);
        }

        const Rect panel = input_panel_rect();
        (void)canvas.fill(panel, 20.0f, ThemeColor::surface);
        (void)canvas.stroke(panel, 20.0f, 1.0f, ThemeColor::border);
        libliui::ui::TextFieldDesc field;
        field.value = input_;
        field.placeholder = "说出你的愿望…";
        field.state = input_focused_
                          ? libliui::ui::TextFieldState::focused
                          : libliui::ui::TextFieldState::none;
        field.height = 44.0f;
        (void)libliui::ui::draw_text_field(canvas, input_field_rect(),
                                            field);
        libliui::ui::ButtonDesc send;
        send.label = busy_ ? "思考中" : "发送";
        send.kind = libliui::ui::ButtonKind::primary;
        send.state = (busy_ || !has_non_space(input_))
                         ? libliui::ui::ButtonState::disabled
                         : libliui::ui::ButtonState::none;
        send.height = 44.0f;
        (void)libliui::ui::draw_button(canvas, send_button_rect(), send);
        (void)canvas.draw_text(panel.x + 20.0f, panel.y + panel.height - 15.0f,
                               "Enter 发送 · 工具调用由你确认",
                               TextRole::caption, ThemeColor::text_dim);

        if (approval_command_) {
            (void)canvas.base().fill_rect(
                Rect{0.0f, 0.0f, size->width, size->height},
                libliui::core::Color{0.0f, 0.0f, 0.0f, 0.58f}, 0.0f);
            const Rect dialog = approval_panel_rect();
            (void)canvas.fill(dialog, 20.0f, ThemeColor::elevated);
            (void)canvas.stroke(dialog, 20.0f, 1.0f, ThemeColor::border);
            (void)canvas.draw_text(dialog.x + 24.0f, dialog.y + 44.0f,
                                   "需要你的确认", TextRole::title,
                                   ThemeColor::text);
            (void)canvas.draw_text(
                dialog.x + 24.0f, dialog.y + 74.0f,
                "景想要在当前机器上执行下面的 shell 命令：",
                TextRole::body, ThemeColor::text_dim);
            DocumentBuilder command_builder;
            command_builder.add(*approval_command_, TextRole::body,
                                ThemeColor::text);
            std::vector<libliui::ui::DocumentBlock> command_blocks;
            const libliui::ui::DocumentDesc command_document =
                command_builder.make(command_blocks);
            (void)libliui::ui::draw_document(
                canvas,
                Rect{dialog.x + 24.0f, dialog.y + 92.0f,
                     dialog.width - 48.0f, 106.0f},
                command_document);
            libliui::ui::ButtonDesc allow;
            allow.label = "允许执行";
            allow.kind = libliui::ui::ButtonKind::primary;
            allow.height = 40.0f;
            (void)libliui::ui::draw_button(
                canvas, approval_allow_rect(), allow);
            libliui::ui::ButtonDesc deny;
            deny.label = "拒绝";
            deny.kind = libliui::ui::ButtonKind::secondary;
            deny.height = 40.0f;
            (void)libliui::ui::draw_button(
                canvas, approval_deny_rect(), deny);
            (void)canvas.draw_text(
                dialog.x + 24.0f, dialog.y + dialog.height - 18.0f,
                "Enter 允许执行 · Esc 拒绝", TextRole::caption,
                ThemeColor::text_dim);
        }
    }

private:
    void wake_ui() {
        if (application != nullptr) {
            (void)application->post(&App::drain_task, this);
        }
    }

    static void LIBLIUI_CALL drain_task(void *userdata) {
        static_cast<App *>(userdata)->drain_events();
    }

    void drain_events() {
        std::deque<QueuedEvent> events;
        {
            std::lock_guard lock(queue_mutex_);
            events.swap(events_);
        }
        for (QueuedEvent &queued : events) {
            if (queued.kind == QueuedEvent::Kind::approval) {
                approval_command_ = std::move(queued.command);
                status = "等待你的确认";
                set_input_focus(false);
                continue;
            }
            const jing::AgentEvent &event = queued.agent;
            switch (event.kind) {
                case jing::AgentEventKind::assistant_message:
                    entries_.push_back(Entry{.kind = Entry::Kind::assistant,
                                             .title = "景",
                                             .text = event.text});
                    status = "待命";
                    break;
                case jing::AgentEventKind::tool_call:
                    entries_.push_back(Entry{
                        .kind = Entry::Kind::tool,
                        .title = event.title + " · 命令",
                        .text = event.text});
                    status = "等待工具结果";
                    break;
                case jing::AgentEventKind::tool_result:
                    entries_.push_back(Entry{
                        .kind = Entry::Kind::tool,
                        .title = event.title + " · 结果",
                        .text = event.text});
                    status = "景正在思考…";
                    break;
                case jing::AgentEventKind::error:
                    entries_.push_back(Entry{.kind = Entry::Kind::error,
                                             .title = "注意",
                                             .text = event.text});
                    status = "出错";
                    break;
                case jing::AgentEventKind::turn_finished:
                    busy_ = false;
                    status = "待命";
                    break;
            }
            scroll_to_bottom_ = true;
        }
        request_frame();
    }

    void request_frame() {
        if (window != nullptr) {
            (void)window->request_frame();
        }
    }

    void set_input_focus(bool focused) {
        input_focused_ = focused;
        if (window != nullptr) {
            libliui::core::TextInputState state;
            state.enabled = focused;
            if (focused) {
                const Rect field = input_field_rect();
                state.x = static_cast<std::int32_t>(field.x);
                state.y = static_cast<std::int32_t>(field.y);
                state.w = static_cast<std::int32_t>(field.width);
                state.h = static_cast<std::int32_t>(field.height);
            }
            (void)window->set_text_input(state);
        }
        request_frame();
    }

    std::vector<Entry> entries_;
    std::string input_;
    bool input_focused_ = false;
    bool busy_ = false;
    float scroll_ = 0.0f;
    bool scroll_to_bottom_ = false;
    std::optional<std::string> approval_command_;
    std::thread worker_;

    std::mutex queue_mutex_;
    std::deque<QueuedEvent> events_;
    std::mutex approval_mutex_;
    std::condition_variable approval_cv_;
    bool approval_waiting_ = false;
    bool approval_granted_ = false;
    std::atomic_bool shutting_down_{false};
};

} // namespace

int main(int argc, char **argv) {
    unsigned quit_after_ms = 0;
    std::optional<std::string> initial_wish;
    std::string model;
    std::string endpoint;
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument(argv[i]);
        if (argument == "--quit-after-ms" && i + 1 < argc) {
            char *end = nullptr;
            const unsigned long value =
                std::strtoul(argv[++i], &end, 10);
            if (end == argv[i] || *end != '\0' || value > 600000ul) {
                std::fprintf(stderr, "invalid --quit-after-ms value\n");
                return 2;
            }
            quit_after_ms = static_cast<unsigned>(value);
            continue;
        }
        if (argument == "--wish" && i + 1 < argc) {
            initial_wish = std::string(argv[++i]);
            continue;
        }
        if (argument == "--model" && i + 1 < argc) {
            model = std::string(argv[++i]);
            continue;
        }
        if (argument == "--endpoint" && i + 1 < argc) {
            endpoint = std::string(argv[++i]);
            continue;
        }
        if (argument == "--help") {
            std::fprintf(stderr,
                         "usage: %s [--quit-after-ms N] [--wish TEXT] "
                         "[--model NAME] [--endpoint URL]\n",
                         argv[0]);
            return 0;
        }
        std::fprintf(stderr, "unknown argument: %.*s\n",
                     static_cast<int>(argument.size()), argument.data());
        return 2;
    }

    const std::string environment = environment_text();
    jing::AgentSettings settings;
    settings.endpoint = endpoint.empty()
                            ? (env_or("JING_ENDPOINT").empty()
                                   ? settings.endpoint
                                   : env_or("JING_ENDPOINT"))
                            : endpoint;
    settings.model = model.empty()
                         ? (env_or("JING_MODEL").empty()
                                ? settings.model
                                : env_or("JING_MODEL"))
                         : model;
    settings.api_key = env_or("JING_API_KEY");
    if (settings.api_key.empty()) {
        settings.api_key = env_or("DEEPSEEK_API_KEY");
    }
    settings.system_prompt = build_system_prompt(environment);

    auto application =
        libliui::core::Application::create(
            libliui::core::Backend::Wayland);
    if (!application) {
        std::fprintf(stderr, "application_create failed\n");
        return 1;
    }
    auto theme = Theme::create(libliui::ui::ThemeKind::dark);
    if (!theme) {
        std::fprintf(stderr, "theme_create failed\n");
        return 1;
    }

    App app;
    app.application = &*application;
    app.status = "模型 " + settings.model +
                 (settings.api_key.empty()
                      ? " · 未配置 JING_API_KEY"
                      : " · 待命");
    app.agent = std::make_unique<jing::Agent>(
        settings,
        [settings, &app](const nlohmann::json &request)
            -> std::expected<nlohmann::json, std::string> {
            if (app.shutting_down()) {
                return std::unexpected(std::string("已取消"));
            }
            return jing::perform_openai(settings, request);
        },
        [&app](std::string_view command) {
            return app.request_approval(command);
        },
        [&app](const jing::AgentEvent &event) {
            app.enqueue_agent(event);
        });

    std::optional<libliui::core::Window> window;
    libliui::core::Window::Callbacks callbacks{
        .frame =
            [&](Canvas &canvas) {
                ++app.frame_count;
                app.draw(canvas, *theme);
            },
        .close =
            [&] {
                app.shutdown();
                (void)application->stop();
            },
        .pointer =
            [&](const PointerEvent &event) {
                app.handle_pointer(event);
            },
        .touch = {},
        .tablet = {},
        .tablet_pad = {},
        .drag = {},
        .drag_source = {},
        .pointer_constraint = {},
        .key =
            [&](const KeyEvent &event) {
                app.handle_key(event);
            },
        .focus = {},
        .text_input =
            [&](const TextInputEvent &event) {
                app.handle_text(event);
            },
        .paste =
            [&](const libliui::core::PasteEvent &event) {
                app.handle_paste(event.text);
            },
        .state = {},
    };
    auto created = libliui::core::Window::create(
        *application,
        libliui::core::Window::Options{
            .width = static_cast<std::uint32_t>(window_width),
            .height = static_cast<std::uint32_t>(window_height),
            .title = "景 · 实现愿望的窗口",
        },
        std::move(callbacks));
    if (!created) {
        std::fprintf(stderr, "window_create failed\n");
        return 1;
    }
    window = std::move(*created);
    app.window = &*window;
    (void)window->set_min_size(static_cast<std::uint32_t>(window_width),
                               static_cast<std::uint32_t>(window_height));
    (void)window->request_frame();
    if (initial_wish) {
        app.set_input_text(*initial_wish);
        app.send_wish();
    }

    std::optional<std::jthread> quit_thread;
    if (quit_after_ms != 0) {
        quit_thread.emplace([&application, quit_after_ms](
                                std::stop_token stop) {
            const auto deadline =
                std::chrono::steady_clock::now() +
                std::chrono::milliseconds(quit_after_ms);
            while (!stop.stop_requested()) {
                if (std::chrono::steady_clock::now() >= deadline) {
                    (void)application->stop();
                    return;
                }
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(25));
            }
        });
    }
    const auto run_result = application->run();
    app.shutdown();
    app.window = nullptr;
    if (quit_thread) {
        quit_thread->request_stop();
        quit_thread->join();
    }
    if (!run_result) {
        std::fprintf(stderr, "application_run failed\n");
        return 1;
    }
    if (app.frame_count == 0) {
        std::fprintf(stderr, "jing rendered no frames\n");
        return 1;
    }
    return 0;
}
