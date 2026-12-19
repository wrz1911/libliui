#pragma once

#include <cstdint>
#include <utility>

#include "libliui/ui_agency/projection.h"

namespace libliui::ui_agency {

/*
 * Opt-in automatic Ui -> World projection. Construct once with a live Ui and
 * projection; every subsequent Ui::end() exports the public accessibility
 * snapshot and syncs it without a per-frame libliui_ui_agency_sync() call.
 *
 * This helper covers node synchronization only. World action routing still goes
 * through the host's action handler and libliui_ui_agency_dispatch_action_args.
 *
 * The callback borrows the projection pointer. Destroy this attachment before
 * destroying the projection; detach() also restores the Ui observer immediately.
 * The Ui must outlive this object. Ui is a template parameter so this header
 * does not depend on the internal Ui definition; callers include their Ui
 * header before instantiating it.
 */
template <typename Ui>
class AutoProjection {
public:
    AutoProjection(Ui &ui, libliui_ui_agency *projection)
    : ui_(projection == nullptr ? nullptr : &ui) {
        if (projection != nullptr) {
            ui_->set_accessibility_observer(
                [projection](const libliui_ui_a11y_node *nodes,
                             std::uint32_t node_count) {
                    (void)libliui_ui_agency_sync(projection, nodes,
                                                 node_count);
                });
        }
    }

    ~AutoProjection() {
        detach();
    }

    AutoProjection(const AutoProjection &) = delete;
    AutoProjection &operator=(const AutoProjection &) = delete;

    AutoProjection(AutoProjection &&other) noexcept
    : ui_(std::exchange(other.ui_, nullptr)) {}

    AutoProjection &operator=(AutoProjection &&other) noexcept {
        if (this != &other) {
            detach();
            ui_ = std::exchange(other.ui_, nullptr);
        }
        return *this;
    }

    [[nodiscard]] bool attached() const noexcept {
        return ui_ != nullptr;
    }

    void detach() noexcept {
        if (ui_ != nullptr) {
            ui_->set_accessibility_observer(
                typename Ui::AccessibilityObserver{});
            ui_ = nullptr;
        }
    }

private:
    Ui *ui_ = nullptr;
};

} // namespace libliui::ui_agency
