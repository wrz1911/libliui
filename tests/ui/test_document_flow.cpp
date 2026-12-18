#include <cstdio>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/ui/document_flow.hpp"

namespace {

int failures = 0;

void check(bool condition, std::string_view message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "document_flow test: %s\n",
                     std::string(message).c_str());
    }
}

template <typename T>
void expect_ok(const std::expected<T, libliui::ui::Error> &value,
               std::string_view message) {
    check(value.has_value(), message);
}

} // namespace

int main() {
    using libliui::ui::DocumentFlow;
    using libliui::ui::DocumentFlowHit;

    auto created = DocumentFlow::create();
    check(created.has_value(), "create flow");
    if (!created) {
        return 1;
    }
    DocumentFlow flow = std::move(*created);
    const std::vector<float> base_heights{20.0f, 30.0f, 40.0f};
    std::uint32_t measure_calls = 0;
    std::uint32_t position_calls = 0;
    float last_position_width = 0.0f;
    expect_ok(
        flow.set_callbacks(
            [&](std::uint32_t entry, float width)
                -> std::expected<float, libliui::ui::Error> {
                ++measure_calls;
                if (entry >= base_heights.size()) {
                    return std::unexpected(libliui::ui::make_error(
                        LIBLIUI_RESULT_INVALID_ARGUMENT));
                }
                return base_heights[entry] +
                       (width < 100.0f ? 10.0f : 0.0f);
            },
            [&](std::uint32_t entry, float width, float x,
                float y) -> std::expected<DocumentFlowHit,
                                          libliui::ui::Error> {
                ++position_calls;
                last_position_width = width;
                DocumentFlowHit hit;
                hit.hit = x >= 0.0f && y >= 0.0f;
                hit.block = entry;
                hit.byte_offset = static_cast<std::uint32_t>(y / 5.0f);
                return hit;
            }),
        "set flow callbacks");
    expect_ok(flow.update(3, 100.0f), "initial update");
    auto metrics = flow.metrics();
    check(metrics && metrics->entry_count == 3 &&
              metrics->stale_count == 0 && metrics->width == 100.0f &&
              metrics->total_height == 90.0f &&
              metrics->viewport_height == 0.0f &&
              metrics->scroll == 0.0f &&
              metrics->max_scroll == 90.0f,
          "initial metrics");
    check(measure_calls == 3, "new entries measured synchronously");
    auto entry0 = flow.entry_metrics(0);
    check(entry0 && entry0->height == 20.0f &&
              entry0->offset == 0.0f && entry0->fresh,
          "entry 0 metrics");

    measure_calls = 0;
    expect_ok(flow.update(3, 50.0f), "width update");
    metrics = flow.metrics();
    check(metrics && metrics->entry_count == 3 &&
              metrics->stale_count == 3 && metrics->width == 50.0f &&
              metrics->total_height == 90.0f && measure_calls == 0,
          "width change uses old heights as estimates");
    expect_ok(flow.set_viewport_height(50.0f), "set viewport");
    expect_ok(flow.ensure_visible(), "measure visible prefix");
    metrics = flow.metrics();
    check(metrics && metrics->stale_count == 1 &&
              metrics->total_height == 110.0f &&
              measure_calls == 2,
          "visible prefix measured synchronously");
    auto pending = flow.advance_background(0);
    check(pending && !*pending && measure_calls == 3,
          "background budget measures the rest");
    metrics = flow.metrics();
    check(metrics && metrics->total_height == 120.0f &&
              metrics->max_scroll == 70.0f,
          "measured total after background fill");

    expect_ok(flow.set_scroll(100.0f), "set scroll clamps high");
    metrics = flow.metrics();
    check(metrics && metrics->scroll == 70.0f,
          "high scroll clamps to max");
    expect_ok(flow.scroll_by(-1000.0f), "scroll by clamps low");
    metrics = flow.metrics();
    check(metrics && metrics->scroll == 0.0f, "low scroll clamps");
    expect_ok(flow.scroll_to_bottom(), "scroll to bottom");
    metrics = flow.metrics();
    check(metrics && metrics->scroll == 70.0f,
          "scroll to bottom uses max");
    expect_ok(flow.set_scroll(0.0f), "reset scroll for hit testing");

    auto position = flow.position_at(5.0f, 10.0f);
    check(position && position->hit && position->entry == 0 &&
              position->block == 0 && position->byte_offset == 2,
          "position maps through entry offset");
    check(position_calls == 1 && last_position_width == 50.0f,
          "position callback receives the current width");
    position = flow.position_at(5.0f, 60.0f);
    check(position && !position->hit,
          "position outside the viewport misses");
    expect_ok(flow.set_scroll(20.0f), "scroll for position");
    position = flow.position_at(5.0f, 10.0f);
    check(position && position->hit && position->entry == 1 &&
              position->block == 1 && position->byte_offset == 0,
          "position applies scroll offset");
    expect_ok(flow.set_scroll(0.0f), "reset scroll for selection");
    expect_ok(flow.set_viewport_height(100.0f), "selection viewport");

    auto selected = flow.selection_begin(5.0f, 10.0f);
    check(selected && *selected, "selection begin hits");
    auto selection = flow.selection();
    check(selection && selection->active && selection->dragging &&
              selection->anchor_entry == 0 &&
              selection->anchor_block == 0 &&
              selection->anchor_byte == 2 &&
              selection->cursor_entry == 0 &&
              selection->cursor_byte == 2,
          "selection begins at the hit position");
    selected = flow.selection_extend(5.0f, 80.0f);
    check(selected && *selected, "selection extends across entries");
    selection = flow.selection();
    check(selection && selection->active && selection->dragging &&
              selection->cursor_entry == 2 &&
              selection->cursor_block == 2 &&
              selection->cursor_byte == 2,
          "selection cursor maps to the third entry");
    expect_ok(flow.selection_end(), "selection end");
    selection = flow.selection();
    check(selection && selection->active && !selection->dragging,
          "selection end stops dragging");
    selected = flow.selection_extend(5.0f, 100.0f);
    selection = flow.selection();
    check(selected && !*selected && selection &&
              selection->cursor_entry == 2,
          "extend is ignored after drag end");
    selected = flow.selection_begin(-1.0f, 10.0f);
    selection = flow.selection();
    check(selected && !*selected && selection && !selection->active,
          "selection begin misses and clears");

    const auto selection_restarted = flow.selection_begin(5.0f, 10.0f);
    const auto selection_extended =
        flow.selection_extend(5.0f, 30.0f);
    check(selection_restarted && *selection_restarted &&
              selection_extended && *selection_extended,
          "selection restarts before callback replacement");
    expect_ok(flow.invalidate(0, 2), "invalidate entries");
    metrics = flow.metrics();
    selection = flow.selection();
    check(metrics && metrics->stale_count == 2 && selection &&
              !selection->active,
          "invalidation clears intersecting selection");
    expect_ok(flow.set_callbacks(
                  [&](std::uint32_t entry, float)
                      -> std::expected<float, libliui::ui::Error> {
                      return base_heights[entry] + 10.0f;
                  },
                  [&](std::uint32_t entry, float, float,
                      float) -> std::expected<DocumentFlowHit,
                                              libliui::ui::Error> {
                      DocumentFlowHit hit;
                      hit.hit = true;
                      hit.block = entry;
                      return hit;
                  }),
              "replace callbacks");
    metrics = flow.metrics();
    selection = flow.selection();
    check(metrics && metrics->stale_count == 3 && selection &&
              !selection->active,
          "callback replacement invalidates layout and clears selection");
    expect_ok(flow.update(1, 50.0f), "truncate entries");
    metrics = flow.metrics();
    check(metrics && metrics->entry_count == 1 &&
              metrics->total_height == 30.0f &&
              metrics->stale_count == 1,
          "truncation recomputes total and stale prefix");
    pending = flow.advance_background(1000);
    metrics = flow.metrics();
    check(pending && !*pending && metrics &&
              metrics->total_height == 30.0f,
          "removed entries are not remeasured");

    auto invalid = flow.update(1, 0.0f);
    check(!invalid.has_value(), "non-positive width rejected");
    const auto invalid_entry = flow.entry_metrics(9);
    check(!invalid_entry.has_value(),
          "out-of-range entry metrics rejected");
    expect_ok(flow.clear(), "clear flow");
    metrics = flow.metrics();
    selection = flow.selection();
    check(metrics && metrics->entry_count == 0 &&
              metrics->total_height == 0.0f && metrics->scroll == 0.0f &&
              metrics->viewport_height == 100.0f && selection &&
              !selection->active,
          "clear resets content and selection but keeps viewport");

    auto failing = DocumentFlow::create();
    check(failing.has_value(), "create failing flow");
    if (failing) {
        expect_ok(
            failing->set_callbacks(
                [](std::uint32_t entry, float)
                    -> std::expected<float, libliui::ui::Error> {
                    if (entry == 1) {
                        return std::unexpected(libliui::ui::make_error(
                            LIBLIUI_RESULT_INVALID_ARGUMENT));
                    }
                    return 10.0f;
                },
                [](std::uint32_t, float, float,
                   float) -> std::expected<DocumentFlowHit,
                                           libliui::ui::Error> {
                    DocumentFlowHit hit;
                    hit.hit = true;
                    return hit;
                }),
            "set failing callbacks");
        const auto update = failing->update(2, 100.0f);
        const auto failed_metrics = failing->metrics();
        check(!update.has_value() && failed_metrics &&
                  failed_metrics->entry_count == 0 &&
                  failed_metrics->total_height == 0.0f,
              "measurement error leaves flow unchanged");
    }

    {
        constexpr std::uint32_t entry_count = 100;
        auto make_anchor_flow = [entry_count](
                                    DocumentFlow &anchored,
                                    std::vector<std::uint32_t> &calls)
            -> bool {
            calls.assign(entry_count, 0);
            const auto callbacks = anchored.set_callbacks(
                [&calls](std::uint32_t entry, float width)
                    -> std::expected<float,
                                     libliui::ui::Error> {
                    ++calls[entry];
                    if (entry < 50) {
                        return width < 150.0f ? 10.0f : 20.0f;
                    }
                    return width < 150.0f ? 20.0f : 30.0f;
                },
                [](std::uint32_t entry, float, float,
                   float y) -> std::expected<DocumentFlowHit,
                                             libliui::ui::Error> {
                    DocumentFlowHit hit;
                    hit.hit = y >= 0.0f;
                    hit.block = entry;
                    hit.byte_offset =
                        static_cast<std::uint32_t>(y / 5.0f);
                    return hit;
                });
            return callbacks.has_value();
        };

        auto anchored_created = DocumentFlow::create();
        check(anchored_created.has_value(),
              "create anchored flow");
        if (anchored_created) {
            DocumentFlow &anchored = *anchored_created;
            std::vector<std::uint32_t> calls;
            check(make_anchor_flow(anchored, calls),
                  "anchored callbacks");
            expect_ok(anchored.update(entry_count, 100.0f),
                      "anchor initial update");
            expect_ok(anchored.set_viewport_height(100.0f),
                      "anchor viewport");
            expect_ok(anchored.set_scroll(805.0f),
                      "anchor initial scroll");
            expect_ok(anchored.update_anchored(entry_count, 200.0f),
                      "anchored width update");
            expect_ok(anchored.ensure_visible(),
                      "anchored ensure visible");
            auto anchored_metrics = anchored.metrics();
            check(anchored_metrics &&
                      anchored_metrics->scroll == 805.0f &&
                      anchored_metrics->stale_count == 96 &&
                      anchored_metrics->total_height == 1540.0f,
                  "anchored visible prefix is local");
            bool above_unmeasured = true;
            for (std::uint32_t entry = 0; entry < 65; ++entry) {
                above_unmeasured =
                    above_unmeasured && calls[entry] == 1;
            }
            check(above_unmeasured, "entries above anchor untouched");
            for (std::uint32_t entry = 65; entry <= 68; ++entry) {
                check(calls[entry] == 2,
                      "anchor and visible followers measured");
            }

            auto position = anchored.position_at(5.0f, 5.0f);
            check(position && position->hit &&
                      position->entry == 65,
                  "anchored hit test uses local visible region");
            check(calls[0] == 1, "hit test did not measure above anchor");

            auto pending = anchored.advance_background(0);
            check(pending && *pending && calls[0] == 2,
                  "background measures one entry");
            anchored_metrics = anchored.metrics();
            check(anchored_metrics &&
                      anchored_metrics->scroll == 815.0f,
                  "background entry above anchor preserves viewport offset");

            pending = anchored.advance_background(1000);
            anchored_metrics = anchored.metrics();
            check(pending && !*pending && anchored_metrics &&
                      anchored_metrics->scroll == 1455.0f &&
                      anchored_metrics->total_height == 2500.0f,
                  "anchored background preserves offset");
            const auto anchor_entry = anchored.entry_metrics(65);
            check(anchor_entry && anchor_entry->offset == 1450.0f &&
                      anchor_entry->fresh,
                  "anchor entry offset after full measurement");
        }

        auto cleared_created = DocumentFlow::create();
        check(cleared_created.has_value(),
              "create cleared-anchor flow");
        if (cleared_created) {
            DocumentFlow &cleared = *cleared_created;
            std::vector<std::uint32_t> calls;
            check(make_anchor_flow(cleared, calls),
                  "cleared callbacks");
            expect_ok(cleared.update(entry_count, 100.0f),
                      "cleared initial update");
            expect_ok(cleared.set_viewport_height(100.0f),
                      "cleared viewport");
            expect_ok(cleared.set_scroll(805.0f),
                      "cleared initial scroll");
            expect_ok(cleared.update_anchored(entry_count, 200.0f),
                      "cleared anchored update");
            expect_ok(cleared.ensure_visible(),
                      "cleared ensure visible");
            expect_ok(cleared.clear_scroll_anchor(),
                      "clear scroll anchor");
            expect_ok(cleared.advance_background(1000),
                      "cleared background");
            const auto cleared_metrics = cleared.metrics();
            check(cleared_metrics && cleared_metrics->scroll == 805.0f,
                  "cleared anchor does not auto-adjust scroll");
        }
    }

    return failures == 0 ? 0 : 1;
}
