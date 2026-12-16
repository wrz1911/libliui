// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui; see NOTICE.md, docs/PROVENANCE.md and licenses/lyren-MIT.txt.

#pragma once
#include <cstddef>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "wl/protocols.hpp"

namespace libliui::wl {

    class Display;

    // The regular clipboard (Ctrl+C / Ctrl+V) and Wayland drag-and-drop (text/uri-list).
    class Clipboard {
    public:
        explicit Clipboard(Display &display);
        ~Clipboard();
        Clipboard(const Clipboard &) = delete;
        Clipboard &operator=(const Clipboard &) = delete;

        // Called when files or URIs are dropped onto a window surface.
        std::move_only_function<void(std::vector<std::string>)> on_drop;

        bool set_text(std::string text, uint32_t serial);
        bool set_png(std::string data, uint32_t serial);
        // Primary selection (middle-click selection), independent of the regular clipboard.
        bool set_primary_text(std::string text, uint32_t serial);
        // Reads the selection without blocking; fn receives "" when it holds no text.
        void get_text(std::move_only_function<void(std::string)> fn);
        void get_primary_text(std::move_only_function<void(std::string)> fn);

        // Listener plumbing.
        void data_offer(wl_data_offer *offer);
        void offer_mime(wl_data_offer *offer, const char *mime);
        void new_selection(wl_data_offer *offer);
        void primary_data_offer(zwp_primary_selection_offer_v1 *offer);
        void primary_offer_mime(zwp_primary_selection_offer_v1 *offer, const char *mime);
        void new_primary_selection(zwp_primary_selection_offer_v1 *offer);
        void primary_send(int fd);
        void primary_cancelled();
        void drag_enter(wl_data_offer *offer, uint32_t serial);
        void drag_motion();
        void drag_drop();
        void drag_leave();
        void send(int fd);
        void cancelled();

    private:
        bool set_data(std::string data, std::span<const char *const> types, uint32_t serial);
        bool read_offer(wl_data_offer *offer, const char *mime, std::move_only_function<void(std::string)> fn, wl_data_offer *owned_dnd_offer = nullptr);
        bool read_primary_offer(zwp_primary_selection_offer_v1 *offer, const char *mime,
                                std::move_only_function<void(std::string)> fn);
        bool start_read(std::move_only_function<void(int)> request,
                        std::move_only_function<void(std::string)> fn,
                        wl_data_offer *owned_dnd_offer = nullptr);
        void start_send(int fd, std::shared_ptr<const std::string> bytes);
        void destroy_orphan_offers(wl_data_offer *keep);
        void finish_send(int fd);
        void finish_read(int fd, bool deliver);

        Display &display_;
        wl_data_device *device_ = nullptr;
        wl_data_source *source_ = nullptr;
        std::shared_ptr<const std::string> data_;
        wl_data_offer *selection_ = nullptr;
        wl_data_offer *drag_ = nullptr;
        uint32_t drag_serial_ = 0;
        zwp_primary_selection_device_v1 *primary_device_ = nullptr;
        zwp_primary_selection_source_v1 *primary_source_ = nullptr;
        std::shared_ptr<const std::string> primary_data_;
        zwp_primary_selection_offer_v1 *primary_selection_ = nullptr;
        std::unordered_map<zwp_primary_selection_offer_v1 *, std::string> primary_mimes_;
        std::unordered_map<wl_data_offer *, std::string> mimes_; // best text type each offer advertises
        std::unordered_set<wl_data_offer *> uri_offers_;         // offers advertising text/uri-list
        struct Incoming {
            std::string text;
            std::move_only_function<void(std::string)> done;
            wl_data_offer *dnd_offer = nullptr; // finished and destroyed when this DnD read completes or Clipboard destructs
            uint64_t timer = 0;
        };
        struct Outgoing {
            std::shared_ptr<const std::string> bytes;
            size_t offset = 0;
            uint64_t timer = 0;
            bool pending(int fd);
        };
        std::unordered_map<int, Outgoing> sending_;
        std::unordered_map<int, Incoming> reading_;
    };

} // namespace libliui::wl
