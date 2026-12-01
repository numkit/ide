#include <numkit/ide/views/widgets/debug_drawer.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/display/text.hpp>
#include <guikit/fields/input_field.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/surfaces/card.hpp>

namespace numkit::ide {

void DebugDrawer::addWatch(keel::StringRef expr) {
    const keel::StringRef trimmed = expr.trim_left().trim_right();
    if (trimmed.empty()) {
        return;
    }
    for (keel::usize i = 0u; i < m_watches.size(); ++i) {
        if (m_watches[i] == trimmed) {
            return;
        }
    }
    m_watches.push_back(keel::String::from(trimmed));
}

void DebugDrawer::render(guikit::Context& ui, EngineSession& session) {
    const bool paused = session.isDebugPaused();
    if (!paused && m_watches.empty()) {
        return;
    }

    const DebugStateResponse& dbg = session.debugState();

    if (auto dbg_row = guikit::Row(ui, {
        .gap = 6.0f,
        .height = 140.0f
    })) {
        // Call Stack (left)
        if (auto stack_card = guikit::Card(ui, {
            .gap = 4.0f,
            .padding = guikit::Padding::All(6.0f),
            .width = guikit::SizeMode::Stretch,
            .height = guikit::SizeMode::Stretch,
            .surface = guikit::SurfaceRole::Flat
        })) {
            guikit::Text(ui, "Call Stack", {.role = guikit::TextRole::LabelMedium});
            const guikit::TableColumn scols[] = {
                {.title = "Function", .width = 0.0f, .flex = 1.5f, .minWidth = 80.0f},
                {.title = "Line", .width = 64.0f, .minWidth = 48.0f, .align = guikit::Align::End},
            };
            guikit::TableOptions sopts;
            sopts.totalRows = paused ? dbg.frames.size() : 0u;
            sopts.size = guikit::UiSize::Xs;
            sopts.stickyHeader = true;
            sopts.emptyText = "(not paused)";
            if (auto stbl = guikit::Table(ui, m_stackTableState, scols, sopts)) {
                while (auto row = stbl.NextRow()) {
                    const keel::usize fidx = row.RowIndex();
                    const WireStackFrame& wf = dbg.frames[fidx];
                    const bool active_frame = (fidx == dbg.selected_depth);
                    stbl.TextCellAt(0u, active_frame ? ui.Format("> {}", wf.function_name) : wf.function_name.as_ref(), {});
                    stbl.TextCellAt(1u, ui.Format("{}", wf.line), {});
                    if (row.Clicked()) {
                        (void)session.debugSelectFrame(keel::as<keel::u32>(fidx));
                    }
                }
            }
        }

        // Watch Expressions (right)
        if (auto watch_card = guikit::Card(ui, {
            .gap = 4.0f,
            .padding = guikit::Padding::All(6.0f),
            .width = guikit::SizeMode::Stretch,
            .height = guikit::SizeMode::Stretch,
            .surface = guikit::SurfaceRole::Flat
        })) {
            if (auto w_add = guikit::Row(ui, {.gap = 4.0f, .align = guikit::Alignment::Center})) {
                guikit::Text(ui, "Watches", {.role = guikit::TextRole::LabelMedium});
                const guikit::Response wr = guikit::InputField(ui, m_newWatchBuf, {
                    .placeholder = "Add watch expr...",
                    .size = guikit::UiSize::Xs,
                    .width = guikit::SizeMode::Stretch
                });
                const bool add_click = guikit::Button(ui, {
                    .icon = guikit::Icon::Plus(),
                    .square = true,
                    .disabled = m_newWatchBuf.empty(),
                    .size = guikit::UiSize::Xs
                });
                if ((wr.submitted || add_click) && !m_newWatchBuf.empty()) {
                    addWatch(m_newWatchBuf.as_ref());
                    m_newWatchBuf.clear();
                    if (paused) {
                        (void)session.debugSelectFrame(dbg.selected_depth);
                    }
                }
            }

            const guikit::TableColumn wcols[] = {
                {.title = "Expr", .width = 110.0f, .minWidth = 64.0f},
                {.title = "Value", .width = 0.0f, .flex = 1.6f, .minWidth = 80.0f},
            };
            guikit::TableOptions wopts;
            wopts.totalRows = m_watches.size();
            wopts.size = guikit::UiSize::Xs;
            wopts.stickyHeader = true;
            if (auto wtbl = guikit::Table(ui, m_watchTableState, wcols, wopts)) {
                while (auto row = wtbl.NextRow()) {
                    const keel::usize wi = row.RowIndex();
                    const keel::StringRef expr_s = m_watches[wi].as_ref();
                    keel::StringRef val_s = "-";
                    if (paused) {
                        for (keel::usize k = 0u; k < dbg.watches.size(); ++k) {
                            if (dbg.watches[k].expr == expr_s) {
                                val_s = dbg.watches[k].value.as_ref();
                                break;
                            }
                        }
                    }
                    wtbl.TextCellAt(0u, expr_s, {});
                    wtbl.TextCellAt(1u, val_s, {});
                }
            }
        }
    }
}

} // namespace numkit::ide
