// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui; see NOTICE.md, docs/PROVENANCE.md and licenses/lyren-MIT.txt.

#include "wl/clipboard.hpp"

#include <fcntl.h>
#include <signal.h>
#include <sys/epoll.h>
#include <unistd.h>

#include <cerrno>
#include <array>
#include <memory>
#include <ranges>
#include <string_view>

#include "core/loop.hpp"
#include "core/string_map.hpp"
#include "wl/display.hpp"
#include "wl/input.hpp"

namespace libliui::wl {

    namespace {
    } // namespace

    static Clipboard *self(void *data) {
        return static_cast<Clipboard *>(data);
    }
    static constexpr std::array text_types = {"text/plain;charset=utf-8", "UTF8_STRING", "text/plain"};

    static const wl_data_offer_listener offer_listener{
        .offer =
            [](void *d, wl_data_offer *o, const char *mime) {
                self(d)->offer_mime(o, mime);
            },
        .source_actions = [](void *, wl_data_offer *, uint32_t) {},
        .action = [](void *, wl_data_offer *, uint32_t) {},
    };

    static const wl_data_device_listener device_listener{
        .data_offer =
            [](void *d, wl_data_device *, wl_data_offer *o) {
                self(d)->data_offer(o);
            },
        .enter =
            [](void *d, wl_data_device *, uint32_t serial, wl_surface *surface,
               wl_fixed_t x, wl_fixed_t y, wl_data_offer *o) {
                self(d)->drag_enter(o, serial, surface,
                                    static_cast<float>(wl_fixed_to_double(x)),
                                    static_cast<float>(wl_fixed_to_double(y)));
            },
        .leave =
            [](void *d, wl_data_device *) {
                self(d)->drag_leave();
            },
        .motion =
            [](void *d, wl_data_device *, uint32_t, wl_fixed_t x,
               wl_fixed_t y) {
                self(d)->drag_motion(
                    static_cast<float>(wl_fixed_to_double(x)),
                    static_cast<float>(wl_fixed_to_double(y)));
            },
        .drop =
            [](void *d, wl_data_device *) {
                self(d)->drag_drop();
            },
        .selection =
            [](void *d, wl_data_device *, wl_data_offer *o) {
                self(d)->new_selection(o);
            },
    };

    static const wl_data_source_listener source_listener{
        .target = [](void *, wl_data_source *, const char *) {},
        .send =
            [](void *d, wl_data_source *, const char *, int32_t fd) {
                self(d)->send(fd);
            },
        .cancelled =
            [](void *d, wl_data_source *) {
                self(d)->cancelled();
            },
        .dnd_drop_performed = [](void *, wl_data_source *) {},
        .dnd_finished = [](void *, wl_data_source *) {},
        .action = [](void *, wl_data_source *, uint32_t) {},
    };

    static const wl_data_source_listener drag_source_listener{
        .target = [](void *, wl_data_source *, const char *) {},
        .send =
            [](void *d, wl_data_source *, const char *, int32_t fd) {
                self(d)->drag_source_send(fd);
            },
        .cancelled =
            [](void *d, wl_data_source *source) {
                self(d)->drag_source_cancelled(source);
            },
        .dnd_drop_performed =
            [](void *d, wl_data_source *source) {
                self(d)->drag_source_drop_performed(source);
            },
        .dnd_finished =
            [](void *d, wl_data_source *source) {
                self(d)->drag_source_finished(source);
            },
        .action = [](void *, wl_data_source *, uint32_t) {},
    };

    static const zwp_primary_selection_device_v1_listener primary_device_listener{
        .data_offer =
            [](void *d, zwp_primary_selection_device_v1 *, zwp_primary_selection_offer_v1 *o) {
                self(d)->primary_data_offer(o);
            },
        .selection =
            [](void *d, zwp_primary_selection_device_v1 *, zwp_primary_selection_offer_v1 *o) {
                self(d)->new_primary_selection(o);
            },
    };

    static const zwp_primary_selection_offer_v1_listener primary_offer_listener{
        .offer =
            [](void *d, zwp_primary_selection_offer_v1 *o, const char *mime) {
                self(d)->primary_offer_mime(o, mime);
            },
    };

    static const zwp_primary_selection_source_v1_listener primary_source_listener{
        .send =
            [](void *d, zwp_primary_selection_source_v1 *, const char *, int32_t fd) {
                self(d)->primary_send(fd);
            },
        .cancelled =
            [](void *d, zwp_primary_selection_source_v1 *) {
                self(d)->primary_cancelled();
            },
    };

    Clipboard::Clipboard(Display &display)
    : display_(display) {
        signal(SIGPIPE, SIG_IGN);
        if (display_.data_device_manager) {
            device_ = wl_data_device_manager_get_data_device(display_.data_device_manager,
                                                            display_.seat);
            wl_data_device_add_listener(device_, &device_listener, this);
        }
        if (display_.primary_selection && display_.seat) {
            primary_device_ = zwp_primary_selection_device_manager_v1_get_device(
                display_.primary_selection, display_.seat);
            zwp_primary_selection_device_v1_add_listener(primary_device_, &primary_device_listener,
                                                         this);
        }
    }

    Clipboard::~Clipboard() {
        for (auto &[fd, out] : sending_) {
            display_.loop.cancel(out.timer);
            display_.loop.unwatch(fd);
            close(fd);
        }
        sending_.clear();
        for (auto &[fd, in] : reading_) {
            display_.loop.cancel(in.timer);
            display_.loop.unwatch(fd);
            close(fd);
            if (in.dnd_offer) {
                wl_data_offer_destroy(in.dnd_offer);
            }
        }
        reading_.clear();
        if (source_) {
            wl_data_source_destroy(source_);
        }
        if (drag_source_) {
            wl_data_source_destroy(drag_source_);
        }
        drag_source_data_.reset();
        drag_source_owner_ = nullptr;
        for (auto &[offer, mime] : mimes_) {
            wl_data_offer_destroy(offer);
        }
        if (selection_ && !mimes_.contains(selection_)) {
            wl_data_offer_destroy(selection_);
        }
        if (drag_ && drag_ != selection_ && !mimes_.contains(drag_)) {
            wl_data_offer_destroy(drag_);
        }
        mimes_.clear();
        uri_offers_.clear();
        if (device_) {
            wl_data_device_release(device_);
        }
        if (primary_source_) {
            zwp_primary_selection_source_v1_destroy(primary_source_);
        }
        for (auto &[offer, mime] : primary_mimes_) {
            zwp_primary_selection_offer_v1_destroy(offer);
        }
        if (primary_selection_ && !primary_mimes_.contains(primary_selection_)) {
            zwp_primary_selection_offer_v1_destroy(primary_selection_);
        }
        primary_mimes_.clear();
        if (primary_device_) {
            zwp_primary_selection_device_v1_destroy(primary_device_);
        }
    }

    void Clipboard::data_offer(wl_data_offer *offer) {
        wl_data_offer_add_listener(offer, &offer_listener, this);
        mimes_.try_emplace(offer);
    }

    void Clipboard::destroy_orphan_offers(wl_data_offer *keep) {
        for (auto it = mimes_.begin(); it != mimes_.end();) {
            wl_data_offer *o = it->first;
            if (o != selection_ && o != drag_ && o != keep) {
                uri_offers_.erase(o);
                wl_data_offer_destroy(o);
                it = mimes_.erase(it);
            } else {
                ++it;
            }
        }
    }

    void Clipboard::offer_mime(wl_data_offer *offer, const char *mime) {
        if (!mime) {
            return;
        }
        auto &best = mimes_[offer];
        if (std::string_view(mime) == "text/uri-list") {
            uri_offers_.insert(offer);
            return;
        }
        for (const char *t : text_types) {
            if (best == t) {
                return;
            }
            if (std::string_view(mime) == t) {
                best = t;
                return;
            }
        }
    }

    void Clipboard::new_selection(wl_data_offer *offer) {
        if (selection_ && selection_ != offer) {
            mimes_.erase(selection_);
            uri_offers_.erase(selection_);
            wl_data_offer_destroy(selection_);
        }
        selection_ = offer;
        destroy_orphan_offers(offer);
    }

    void Clipboard::primary_data_offer(zwp_primary_selection_offer_v1 *offer) {
        zwp_primary_selection_offer_v1_add_listener(offer, &primary_offer_listener, this);
        primary_mimes_.try_emplace(offer);
    }

    void Clipboard::primary_offer_mime(zwp_primary_selection_offer_v1 *offer, const char *mime) {
        if (!mime) {
            return;
        }
        auto &best = primary_mimes_[offer];
        for (const char *t : text_types) {
            if (best == t) {
                return;
            }
            if (std::string_view(mime) == t) {
                best = t;
                return;
            }
        }
    }

    void Clipboard::new_primary_selection(zwp_primary_selection_offer_v1 *offer) {
        if (primary_selection_ && primary_selection_ != offer) {
            primary_mimes_.erase(primary_selection_);
            zwp_primary_selection_offer_v1_destroy(primary_selection_);
        }
        primary_selection_ = offer;
        if (offer) {
            primary_mimes_.try_emplace(offer);
        }
        for (auto it = primary_mimes_.begin(); it != primary_mimes_.end();) {
            if (it->first != offer) {
                zwp_primary_selection_offer_v1_destroy(it->first);
                it = primary_mimes_.erase(it);
            } else {
                ++it;
            }
        }
    }

    const char *Clipboard::accepted_drag_mime() const {
        if (!drag_ || drag_target_ == nullptr ||
            !drag_target_->accepts_drop()) {
            return nullptr;
        }
        if (uri_offers_.contains(drag_)) {
            return "text/uri-list";
        }
        const auto mime = mimes_.find(drag_);
        if (mime != mimes_.end() && !mime->second.empty()) {
            return mime->second.c_str();
        }
        return nullptr;
    }

    void Clipboard::accept_drag() {
        if (!drag_) {
            return;
        }
        const char *mime = accepted_drag_mime();
        wl_data_offer_accept(drag_, drag_serial_, mime);
        if (mime != nullptr &&
            wl_proxy_get_version(reinterpret_cast<wl_proxy *>(drag_)) >= 3) {
            wl_data_offer_set_actions(
                drag_, WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY,
                WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
        }
    }

    void Clipboard::drag_enter(wl_data_offer *offer, uint32_t serial,
                               wl_surface *surface, float x, float y) {
        drag_leave();
        if (offer == nullptr) {
            return;
        }
        drag_ = offer;
        destroy_orphan_offers(offer);
        drag_serial_ = serial;
        drag_surface_ = surface;
        drag_target_ = surface != nullptr
                           ? static_cast<SurfaceSink *>(
                                 wl_surface_get_user_data(surface))
                           : nullptr;
        drag_x_ = x;
        drag_y_ = y;
        drag_notified_ = false;
        accept_drag();
        const char *mime = accepted_drag_mime();
        if (drag_target_ != nullptr && mime != nullptr) {
            DragEvent event;
            event.type = DragEvent::Type::enter;
            event.x = x;
            event.y = y;
            event.serial = serial;
            event.mime = mime;
            drag_target_->on_drag(event);
            drag_notified_ = true;
        }
    }

    void Clipboard::drag_motion(float x, float y) {
        if (!drag_) {
            return;
        }
        drag_x_ = x;
        drag_y_ = y;
        accept_drag();
        if (!drag_notified_ || drag_target_ == nullptr) {
            return;
        }
        const char *mime = accepted_drag_mime();
        if (mime == nullptr) {
            return;
        }
        DragEvent event;
        event.type = DragEvent::Type::motion;
        event.x = x;
        event.y = y;
        event.mime = mime;
        drag_target_->on_drag(event);
    }

    void Clipboard::drag_drop() {
        const char *accepted = accepted_drag_mime();
        const std::string mime = accepted != nullptr ? accepted : std::string{};
        SurfaceSink *target = drag_target_;
        const bool notified = drag_notified_;
        const float x = drag_x_;
        const float y = drag_y_;
        wl_data_offer *offer = std::exchange(drag_, nullptr);
        if (!offer) {
            return;
        }

        drag_target_ = nullptr;
        drag_surface_ = nullptr;
        drag_notified_ = false;
        mimes_.erase(offer);
        uri_offers_.erase(offer);
        if (target == nullptr || !notified || mime.empty()) {
            wl_data_offer_destroy(offer);
            return;
        }
        read_offer(
            offer, mime.c_str(),
            [target, x, y, mime](std::string payload) {
                DragEvent event;
                event.type = DragEvent::Type::drop;
                event.x = x;
                event.y = y;
                event.mime = mime;
                event.text = std::move(payload);
                target->on_drag(event);
            },
            offer, target);
    }

    void Clipboard::drag_leave() {
        if (drag_target_ != nullptr && drag_notified_) {
            DragEvent event;
            event.type = DragEvent::Type::leave;
            event.x = drag_x_;
            event.y = drag_y_;
            drag_target_->on_drag(event);
        }
        drag_target_ = nullptr;
        drag_surface_ = nullptr;
        drag_notified_ = false;
        if (!drag_) {
            return;
        }
        mimes_.erase(drag_);
        uri_offers_.erase(drag_);
        wl_data_offer_destroy(drag_);
        drag_ = nullptr;
    }

    void Clipboard::detach(const SurfaceSink *sink) {
        if (drag_source_owner_ == sink) {
            if (drag_source_) {
                wl_data_source_destroy(drag_source_);
                drag_source_ = nullptr;
            }
            drag_source_data_.reset();
            drag_source_owner_ = nullptr;
        }
        if (drag_target_ == sink) {
            drag_target_ = nullptr;
            drag_surface_ = nullptr;
            drag_notified_ = false;
        }
        for (auto &[fd, incoming] : reading_) {
            (void)fd;
            if (incoming.target == sink) {
                incoming.target = nullptr;
                incoming.done = {};
            }
        }
    }

    bool Clipboard::start_drag(SurfaceSink *owner, wl_surface *surface,
                               std::string mime, std::string data,
                               uint32_t serial) {
        if (!device_ || !display_.data_device_manager || owner == nullptr ||
            surface == nullptr || mime.empty() || serial == 0 ||
            drag_source_ != nullptr || mime.find('\0') != std::string::npos) {
            return false;
        }
        drag_source_ = wl_data_device_manager_create_data_source(
            display_.data_device_manager);
        if (drag_source_ == nullptr) {
            return false;
        }
        wl_data_source_add_listener(drag_source_, &drag_source_listener, this);
        drag_source_data_ =
            std::make_shared<const std::string>(std::move(data));
        drag_source_owner_ = owner;
        wl_data_source_offer(drag_source_, mime.c_str());
        if (wl_proxy_get_version(reinterpret_cast<wl_proxy *>(drag_source_)) >= 3) {
            wl_data_source_set_actions(
                drag_source_, WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
        }
        wl_data_device_start_drag(device_, drag_source_, surface, nullptr,
                                  serial);
        if (wl_display_flush(display_.display) < 0 && errno != EAGAIN) {
            drag_source_cancelled(drag_source_);
            return false;
        }
        return true;
    }

    void Clipboard::drag_source_send(int fd) {
        start_send(fd, drag_source_data_);
    }

    void Clipboard::drag_source_cancelled(wl_data_source *source) {
        if (source == nullptr || source != drag_source_) {
            return;
        }
        SurfaceSink *owner = drag_source_owner_;
        wl_data_source_destroy(source);
        drag_source_ = nullptr;
        drag_source_data_.reset();
        drag_source_owner_ = nullptr;
        if (owner != nullptr) {
            DragSourceEvent event;
            event.type = DragSourceEvent::Type::cancelled;
            owner->on_drag_source(event);
        }
    }

    void Clipboard::drag_source_drop_performed(wl_data_source *source) {
        if (source == nullptr || source != drag_source_ ||
            drag_source_owner_ == nullptr) {
            return;
        }
        DragSourceEvent event;
        event.type = DragSourceEvent::Type::drop_performed;
        drag_source_owner_->on_drag_source(event);
    }

    void Clipboard::drag_source_finished(wl_data_source *source) {
        if (source == nullptr || source != drag_source_) {
            return;
        }
        SurfaceSink *owner = drag_source_owner_;
        wl_data_source_destroy(source);
        drag_source_ = nullptr;
        drag_source_data_.reset();
        drag_source_owner_ = nullptr;
        if (owner != nullptr) {
            DragSourceEvent event;
            event.type = DragSourceEvent::Type::finished;
            owner->on_drag_source(event);
        }
    }

    bool Clipboard::set_text(std::string text, uint32_t serial) {
        return set_data(std::move(text), text_types, serial);
    }

    bool Clipboard::set_png(std::string data, uint32_t serial) {
        static constexpr std::array types{"image/png"};
        return set_data(std::move(data), types, serial);
    }

    bool Clipboard::set_primary_text(std::string text, uint32_t serial) {
        if (!primary_device_ || !display_.primary_selection || !serial) {
            return false;
        }
        if (primary_source_) {
            zwp_primary_selection_source_v1_destroy(primary_source_);
        }
        primary_data_ = std::make_shared<const std::string>(std::move(text));
        primary_source_ = zwp_primary_selection_device_manager_v1_create_source(
            display_.primary_selection);
        zwp_primary_selection_source_v1_add_listener(primary_source_, &primary_source_listener, this);
        for (const char *type : text_types) {
            zwp_primary_selection_source_v1_offer(primary_source_, type);
        }
        zwp_primary_selection_device_v1_set_selection(primary_device_, primary_source_, serial);
        return wl_display_flush(display_.display) >= 0 || errno == EAGAIN;
    }

    bool Clipboard::set_data(std::string data, std::span<const char *const> types, uint32_t serial) {
        if (!device_ || !serial) {
            return false;
        }
        if (source_) {
            wl_data_source_destroy(source_);
        }
        data_ = std::make_shared<const std::string>(std::move(data));
        source_ = wl_data_device_manager_create_data_source(display_.data_device_manager);
        wl_data_source_add_listener(source_, &source_listener, this);
        for (const char *type : types) {
            wl_data_source_offer(source_, type);
        }
        wl_data_device_set_selection(device_, source_, serial);
        return wl_display_flush(display_.display) >= 0 || errno == EAGAIN;
    }

    bool Clipboard::Outgoing::pending(int fd) {
        while (offset < bytes->size()) {
            const ssize_t n = write(fd, bytes->data() + offset, bytes->size() - offset);
            if (n > 0) {
                offset += static_cast<size_t>(n);
            } else if (n < 0 && errno == EINTR) {
                continue;
            } else {
                return n < 0 && errno == EAGAIN;
            }
        }
        return false;
    }

    void Clipboard::finish_send(int fd) {
        auto it = sending_.find(fd);
        if (it == sending_.end()) {
            return;
        }
        display_.loop.cancel(it->second.timer);
        sending_.erase(it);
        display_.loop.unwatch(fd);
        close(fd);
    }

    void Clipboard::start_send(int fd, std::shared_ptr<const std::string> bytes) {
        if (!bytes) {
            close(fd);
            return;
        }
        const int flags = fcntl(fd, F_GETFL, 0);
        if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
            close(fd);
            return;
        }
        Outgoing out{std::move(bytes)};
        if (!out.pending(fd)) {
            close(fd);
            return;
        }
        out.timer = display_.loop.after(10s, [this, fd] {
            finish_send(fd);
        });
        sending_.emplace(fd, std::move(out));
        display_.loop.watch(fd, EPOLLOUT, [this, fd](uint32_t events) {
            auto it = sending_.find(fd);
            if (it != sending_.end() && !(events & (EPOLLERR | EPOLLHUP)) && it->second.pending(fd)) {
                return;
            }
            finish_send(fd);
        });
    }

    void Clipboard::send(int fd) {
        start_send(fd, data_);
    }

    void Clipboard::primary_send(int fd) {
        start_send(fd, primary_data_);
    }

    void Clipboard::cancelled() {
        wl_data_source_destroy(source_);
        source_ = nullptr;
        data_.reset();
    }

    void Clipboard::primary_cancelled() {
        if (primary_source_ == nullptr) {
            return;
        }
        zwp_primary_selection_source_v1_destroy(primary_source_);
        primary_source_ = nullptr;
        primary_data_.reset();
    }

    void Clipboard::get_text(std::move_only_function<void(std::string)> fn) {
        auto mime = selection_ ? mimes_.find(selection_) : mimes_.end();
        if (mime == mimes_.end() || mime->second.empty()) {
            fn({});
            return;
        }
        read_offer(selection_, mime->second.c_str(), std::move(fn));
    }

    void Clipboard::get_primary_text(std::move_only_function<void(std::string)> fn) {
        auto mime = primary_selection_ ? primary_mimes_.find(primary_selection_)
                                       : primary_mimes_.end();
        if (mime == primary_mimes_.end() || mime->second.empty()) {
            fn({});
            return;
        }
        read_primary_offer(primary_selection_, mime->second.c_str(), std::move(fn));
    }

    void Clipboard::finish_read(int fd, bool deliver) {
        auto it = reading_.find(fd);
        if (it == reading_.end()) {
            return;
        }
        auto incoming = std::move(it->second);
        reading_.erase(it);
        display_.loop.cancel(incoming.timer);
        display_.loop.unwatch(fd);
        close(fd);
        if (incoming.dnd_offer) {
            if (deliver && wl_proxy_get_version(reinterpret_cast<wl_proxy *>(incoming.dnd_offer)) >= 3) {
                wl_data_offer_finish(incoming.dnd_offer);
            }
            wl_data_offer_destroy(incoming.dnd_offer);
            wl_display_flush(display_.display);
        }
        if (incoming.done) {
            incoming.done(deliver ? std::move(incoming.text) : std::string{});
        }
    }

    bool Clipboard::start_read(std::move_only_function<void(int)> request,
                               std::move_only_function<void(std::string)> fn,
                               wl_data_offer *owned_dnd_offer,
                               SurfaceSink *target) {
        std::array<int, 2> fds;
        if (pipe2(fds.data(), O_CLOEXEC | O_NONBLOCK) < 0) {
            if (owned_dnd_offer) {
                wl_data_offer_destroy(owned_dnd_offer);
                wl_display_flush(display_.display);
            }
            if (fn) {
                fn({});
            }
            return false;
        }
        request(fds[1]);
        close(fds[1]);
        wl_display_flush(display_.display);
        // The owner may be this very process, so read from the loop instead of blocking.
        int rfd = fds[0];
        auto timer = display_.loop.after(10s, [this, rfd] {
            finish_read(rfd, false);
        });
        reading_[rfd] = {{}, std::move(fn), owned_dnd_offer, timer, target};
        display_.loop.watch(rfd, EPOLLIN, [this, rfd](uint32_t) {
            static constexpr size_t max_paste_bytes = 4u << 20;
            auto it = reading_.find(rfd);
            if (it == reading_.end()) {
                return;
            }
            std::array<char, 4096> chunk;
            ssize_t n = 0;
            bool overflow = false;
            for (;;) {
                n = read(rfd, chunk.data(), chunk.size());
                if (n > 0) {
                    const size_t room = max_paste_bytes - std::min(it->second.text.size(), max_paste_bytes);
                    it->second.text.append(chunk.data(), std::min(static_cast<size_t>(n), room));
                    if (static_cast<size_t>(n) > room) {
                        overflow = true;
                        break;
                    }
                    continue;
                }
                if (n < 0 && errno == EINTR) {
                    continue;
                }
                break;
            }
            if (!overflow && n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                return;
            }
            finish_read(rfd, true);
        });
        return true;
    }

    bool Clipboard::read_offer(wl_data_offer *offer, const char *mime,
                               std::move_only_function<void(std::string)> fn,
                               wl_data_offer *owned_dnd_offer,
                               SurfaceSink *target) {
        const std::string requested = mime;
        return start_read(
            [offer, requested](int fd) {
                wl_data_offer_receive(offer, requested.c_str(), fd);
            },
            std::move(fn), owned_dnd_offer, target);
    }

    bool Clipboard::read_primary_offer(zwp_primary_selection_offer_v1 *offer, const char *mime,
                                       std::move_only_function<void(std::string)> fn) {
        const std::string requested = mime;
        return start_read(
            [offer, requested](int fd) {
                zwp_primary_selection_offer_v1_receive(offer, requested.c_str(), fd);
            },
            std::move(fn));
    }

} // namespace libliui::wl
