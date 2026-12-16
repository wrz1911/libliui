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

#include "wl/drag.hpp"
#include "wl/protocols.hpp"

namespace libliui::wl {

    class Display;
    class SurfaceSink;

    // The regular clipboard (Ctrl+C / Ctrl+V) and Wayland drag-and-drop target
    // (text/uri-list, or a text MIME when no URI list is offered).
    class Clipboard {
    public:
        explicit Clipboard(Display &display);
        ~Clipboard();
        Clipboard(const Clipboard &) = delete;
        Clipboard &operator=(const Clipboard &) = delete;

        bool set_text(std::string text, uint32_t serial);
        bool set_png(std::string data, uint32_t serial);
        // Primary selection (middle-click selection), independent of the regular clipboard.
        bool set_primary_text(std::string text, uint32_t serial);
        // Reads the selection without blocking; fn receives "" when it holds no text.
        void get_text(std::move_only_function<void(std::string)> fn);
        void get_primary_text(std::move_only_function<void(std::string)> fn);
        // Starts an outbound drag offering one MIME type. The origin surface
        // must hold an implicit grab matching serial.
        bool start_drag(SurfaceSink *owner, wl_surface *surface,
                        std::string mime, std::string data, uint32_t serial);
        bool drag_source_active() const {
            return drag_source_ != nullptr;
        }

        // Listener plumbing.
        void data_offer(wl_data_offer *offer);
        void offer_mime(wl_data_offer *offer, const char *mime);
        void new_selection(wl_data_offer *offer);
        void primary_data_offer(zwp_primary_selection_offer_v1 *offer);
        void primary_offer_mime(zwp_primary_selection_offer_v1 *offer, const char *mime);
        void new_primary_selection(zwp_primary_selection_offer_v1 *offer);
        void primary_send(int fd);
        void primary_cancelled();
        void drag_enter(wl_data_offer *offer, uint32_t serial,
                        wl_surface *surface, float x, float y);
        void drag_motion(float x, float y);
        void drag_drop();
        void drag_leave();
        // A surface is going away: stop routing drag events to it and drop
        // pending drop deliveries.
        void detach(const SurfaceSink *sink);
        void drag_source_send(int fd);
        void drag_source_cancelled(wl_data_source *source);
        void drag_source_drop_performed(wl_data_source *source);
        void drag_source_finished(wl_data_source *source);
        void send(int fd);
        void cancelled();

    private:
        bool set_data(std::string data, std::span<const char *const> types, uint32_t serial);
        bool read_offer(wl_data_offer *offer, const char *mime,
                        std::move_only_function<void(std::string)> fn,
                        wl_data_offer *owned_dnd_offer = nullptr,
                        SurfaceSink *target = nullptr);
        bool read_primary_offer(zwp_primary_selection_offer_v1 *offer, const char *mime,
                                std::move_only_function<void(std::string)> fn);
        bool start_read(std::move_only_function<void(int)> request,
                        std::move_only_function<void(std::string)> fn,
                        wl_data_offer *owned_dnd_offer = nullptr,
                        SurfaceSink *target = nullptr);
        void start_send(int fd, std::shared_ptr<const std::string> bytes);
        void destroy_orphan_offers(wl_data_offer *keep);
        void finish_send(int fd);
        void finish_read(int fd, bool deliver);
        const char *accepted_drag_mime() const;
        void accept_drag();

        Display &display_;
        wl_data_device *device_ = nullptr;
        wl_data_source *source_ = nullptr;
        std::shared_ptr<const std::string> data_;
        wl_data_offer *selection_ = nullptr;
        wl_data_offer *drag_ = nullptr;
        uint32_t drag_serial_ = 0;
        wl_data_source *drag_source_ = nullptr;
        std::shared_ptr<const std::string> drag_source_data_;
        SurfaceSink *drag_source_owner_ = nullptr;
        wl_surface *drag_surface_ = nullptr;
        SurfaceSink *drag_target_ = nullptr;
        float drag_x_ = 0;
        float drag_y_ = 0;
        bool drag_notified_ = false;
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
            SurfaceSink *target = nullptr;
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
