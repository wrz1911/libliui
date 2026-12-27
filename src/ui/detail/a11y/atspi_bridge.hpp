#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "ui/accessibility.hpp"

struct sd_bus;
struct sd_event;
struct sd_event_source;

namespace libliui::ui::a11y {

struct AtspiBridgeOps;
struct BridgeSnapshot;
struct BridgeEvent {
    enum class Kind {
        focus,
        state_changed,
        children_changed,
        property_changed,
        announcement,
        cache_added,
        cache_removed,
        cache_ready,
    };

    Kind kind = Kind::focus;
    std::string path;
    std::string minor;
    std::int32_t detail1 = 0;
    std::int32_t detail2 = 0;
    std::string child_path;
    std::string text_value;
    std::uint32_t uint_value = 0;
    double double_value = 0.0;
    // Cache AddAccessible events carry a snapshot reference and node index.
    std::shared_ptr<const BridgeSnapshot> cache_snapshot;
    std::size_t cache_index = 0;
};

struct ValueRequest {
    std::uint64_t id = 0;
    double value = 0.0; // normalized to the slider's [0, 1] range
};

struct TextSelectionRequest {
    std::uint64_t id = 0;
    std::size_t caret = 0; // UTF-8 byte offsets into the node text
    std::size_t anchor = 0;
};

struct TextScrollRequest {
    std::uint64_t id = 0;
    std::size_t start = 0; // UTF-8 byte offsets into the node text
    std::size_t end = 0;
    std::uint32_t type = 0; // AtspiScrollType values for non-point requests
    bool to_point = false;
    std::int32_t x = 0; // target point in window coordinates for to_point
    std::int32_t y = 0;
};

struct ActionRequest {
    std::uint64_t id = 0;
    std::size_t index = 0;
    std::string name;
};

// Publishes an accessibility snapshot on the AT-SPI accessibility bus.
// The D-Bus event loop runs on a private thread; update() may be called from
// the UI thread with the latest flat node snapshot. The bridge exposes the
// Accessible/Application/Socket interfaces, the application Cache interface,
// node Component and Action
// interfaces, Value for nodes with numeric semantics, and Text for nodes with
// textual semantics (queries plus queued caret/selection requests). It emits focus,
// state-changed, children-changed, and property-change signals.
// Non-zero node ids use stable i<hex> object paths; id-0 nodes use
// content-derived l<hex> paths.
class AtspiBridge {
public:
    AtspiBridge();
    ~AtspiBridge();
    AtspiBridge(const AtspiBridge &) = delete;
    AtspiBridge &operator=(const AtspiBridge &) = delete;

    // Connects to the accessibility bus and registers the application root.
    // Returns false when no accessibility bus is available or setup fails.
    bool start(std::string *error = nullptr, std::string application_name = "libliui");
    void stop();
    void update(const std::vector<AccessibleNode> &nodes);
    // Sets the polite-announcement coalescing window (must be > 0).
    void set_announce_window_ms(std::uint32_t milliseconds) {
        announce_window_ms_ = milliseconds;
    }
    // Queues an AT-SPI Announcement for node_id (0 = application root).
    // Returns OK, INVALID_STATE when not running / no snapshot, or
    // INVALID_ARGUMENT for a bad message, politeness or unknown node.
    libliui_result request_announcement(std::uint64_t node_id,
                                        std::string_view message,
                                        std::uint32_t politeness,
                                        std::string *error = nullptr);
    // Returns and drains ids queued by AT-SPI DoAction. The returned ids are
    // Ui control ids and should be applied on the UI thread.
    std::vector<std::uint64_t> take_activation_requests();
    // Returns and drains explicit named action requests.
    std::vector<ActionRequest> take_action_requests();
    // Returns and drains normalized values queued by AT-SPI Value.CurrentValue.
    std::vector<ValueRequest> take_value_requests();
    // Returns and drains text caret/selection requests queued by AT-SPI Text.
    std::vector<TextSelectionRequest> take_text_selection_requests();
    // Returns and drains text scroll requests queued by AT-SPI Text.
    std::vector<TextScrollRequest> take_text_scroll_requests();
    // Pollable eventfd; readable while activation requests are queued.
    int activation_fd() const {
        return activation_fd_;
    }
    // Pollable eventfd; readable while value requests are queued.
    int value_fd() const {
        return value_fd_;
    }
    // Pollable eventfd; readable while text selection requests are queued.
    int text_selection_fd() const {
        return text_selection_fd_;
    }
    // Pollable eventfd; readable while text scroll requests are queued.
    int text_scroll_fd() const {
        return text_scroll_fd_;
    }

    bool running() const {
        return running_.load();
    }
    bool registered() const {
        return registered_.load();
    }
    const std::string &bus_name() const {
        return bus_name_;
    }
    const std::string &bus_address() const {
        return bus_address_;
    }

private:
    friend struct AtspiBridgeOps;
    static void thread_main(AtspiBridge *bridge);
    void flush_announcements();
    void schedule_announcement_timer(std::uint64_t now_ms);
    void emit_announcement(const std::string &path, const std::string &message,
                           std::int32_t politeness);

    sd_bus *bus_ = nullptr;
    sd_event *event_ = nullptr;
    sd_event_source *wake_source_ = nullptr;
    int wake_fd_ = -1;
    int activation_fd_ = -1;
    int value_fd_ = -1;
    int text_selection_fd_ = -1;
    int text_scroll_fd_ = -1;
    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> registered_{false};
    std::atomic<bool> stopping_{false};
    std::string bus_name_;
    std::string bus_address_;
    std::string application_name_;
    int application_id_ = 0;
    mutable std::mutex snapshot_mutex_;
    std::shared_ptr<const BridgeSnapshot> snapshot_;
    std::mutex event_mutex_;
    std::vector<BridgeEvent> pending_events_;
    struct PendingAnnouncement {
        std::string path;
        std::string message;
        std::int32_t politeness = 1;
    };
    std::vector<PendingAnnouncement> pending_announcements_;
    struct QueuedAnnouncement {
        std::string message;
        std::uint64_t due_ms = 0;
    };
    // Bridge-thread only: polite announcements keyed by target path.
    std::vector<std::pair<std::string, QueuedAnnouncement>>
        queued_announcements_;
    sd_event_source *announce_timer_ = nullptr;
    std::uint32_t announce_window_ms_ = 100;
    std::mutex activation_mutex_;
    std::vector<std::uint64_t> pending_activations_;
    std::mutex action_mutex_;
    std::vector<ActionRequest> pending_actions_;
    std::mutex value_mutex_;
    std::vector<ValueRequest> pending_values_;
    std::mutex text_selection_mutex_;
    std::vector<TextSelectionRequest> pending_text_selections_;
    std::mutex text_scroll_mutex_;
    std::vector<TextScrollRequest> pending_text_scrolls_;
    bool cache_ready_sent_ = false;
};

} // namespace libliui::ui::a11y
