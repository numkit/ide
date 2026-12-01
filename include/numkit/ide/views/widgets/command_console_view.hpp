#pragma once

#include <guikit/context.hpp>
#include <guikit/core/scrollbar.hpp>
#include <keel/array.h>
#include <keel/core.h>
#include <keel/function.h>
#include <keel/string.h>

namespace numkit::ide {

/// Callbacks dispatched by `CommandConsoleView` for REPL submission, Tab completion, interrupt, and clear.
struct CommandConsoleCallbacks {
    keel::Function<void(keel::StringRef command)> on_submit{};
    keel::Function<void(keel::StringRef input, keel::usize cursor)> on_complete{};
    keel::Function<void()> on_interrupt{};
    keel::Function<void()> on_clear{};
    keel::Function<void()> on_input_edited{};
};

/// Unified MATLAB-style Command Window surface combining read-only transcript output and live `>>` / `K>>` editing.
class CommandConsoleView {
public:
    void render(
        guikit::Context& ui,
        keel::StringRef transcript,
        keel::u64 transcript_rev,
        bool connected,
        bool busy,
        bool debug_paused,
        const CommandConsoleCallbacks& cb
    );

    /// Replaces the editable prompt buffer (e.g., from Tab completion) and places the caret at `cursor_pos`.
    void setInput(keel::StringRef text, keel::usize cursor_pos);

    /// Appends a submitted command to history (deduplicated against the latest entry).
    void pushHistory(keel::StringRef cmd);

    /// Requests scrolling to the live prompt line on the next paint.
    void scrollToBottom() noexcept { m_pendingScrollToBottom = true; }

    /// Requests keyboard focus back onto the console surface.
    void requestFocusNextFrame() noexcept { m_pendingFocus = true; }

    [[nodiscard]] keel::StringRef input() const noexcept { return m_input.as_ref(); }
    [[nodiscard]] keel::usize cursor() const noexcept { return m_cursor; }
    [[nodiscard]] guikit::Id widgetId() const noexcept { return m_widgetId; }
    [[nodiscard]] keel::f32 scrollY() const noexcept { return m_scrollY; }

private:
    struct LineSlice {
        keel::usize offset = 0u;
        keel::usize length = 0u;
    };

    struct TextPos {
        keel::usize line = 0u;
        keel::usize col = 0u;
    };

    void rebuildHistoryLines(keel::StringRef transcript);
    [[nodiscard]] keel::usize totalLineCount(bool show_prompt) const noexcept;
    [[nodiscard]] keel::StringRef promptPrefix(bool debug_paused) const noexcept;
    [[nodiscard]] keel::String lineTextCopy(keel::usize line_idx, bool show_prompt, bool debug_paused) const;

    [[nodiscard]] bool hasSelection() const noexcept;
    void clearSelection() noexcept;
    void normalizedSelection(TextPos& out_a, TextPos& out_b) const noexcept;
    [[nodiscard]] keel::String extractSelectedText(bool show_prompt, bool debug_paused) const;
    void deletePromptSelectionIfAny(keel::usize prompt_line_idx, keel::usize pfx_len);
    void setPromptCursor(keel::usize byte_pos, bool extend_selection, keel::usize prompt_line_idx, keel::usize pfx_len) noexcept;
    void insertIntoPrompt(keel::StringRef utf8, keel::usize prompt_line_idx, keel::usize pfx_len);

    [[nodiscard]] TextPos hitTestPoint(
        guikit::Vec2 pt,
        guikit::Rect text_rect,
        keel::f32 font_size,
        keel::f32 line_height,
        bool show_prompt,
        bool debug_paused,
        guikit::ICanvas* canvas
    ) const;

    keel::String m_cachedTranscript{};
    keel::Array<LineSlice> m_historyLines{};
    keel::u64 m_lastTranscriptRev = 0u;

    keel::String m_input{};
    keel::usize m_cursor = 0u;
    keel::Array<keel::String> m_history{};
    keel::usize m_historyIdx = 0u;
    keel::String m_historyDraft{};
    bool m_browsingHistory = false;

    bool m_hasSel = false;
    TextPos m_selAnchor{};
    TextPos m_selActive{};
    bool m_draggingSel = false;
    keel::f64 m_lastClickSec = -10.0;
    guikit::Vec2 m_lastClickPos{-1000.0f, -1000.0f};

    guikit::Id m_widgetId{guikit::Id::Null()};
    guikit::Rect m_lastBounds{};
    keel::f32 m_scrollY = 0.0f;
    guikit::ScrollbarState m_vscroll{};
    bool m_pendingScrollToBottom = false;
    bool m_pendingFocus = false;
    bool m_wasShowingPrompt = false;
    keel::u64 m_editRevision = 0u;
};

} // namespace numkit::ide
