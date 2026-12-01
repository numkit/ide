#include <numkit/ide/views/widgets/command_console_view.hpp>

#include <guikit/display/canvas_widget.hpp>
#include <guikit/fields/text_area.hpp>
#include <guikit/overlays/context_menu.hpp>
#include <keel/math.h>

namespace numkit::ide {

namespace {

inline constexpr keel::f32 kPadX = 10.0f;
inline constexpr keel::f32 kPadY = 8.0f;
inline constexpr keel::usize kMaxHistoryEntries = 250u;

[[nodiscard]] bool isUtf8Continuation(char ch) noexcept {
    return (keel::as<keel::u8>(ch) & keel::u8(0xC0u)) == keel::u8(0x80u);
}

[[nodiscard]] keel::usize prevUtf8Pos(keel::StringRef s, keel::usize pos) noexcept {
    if (pos == 0u) return 0u;
    keel::usize p = keel::min(pos, s.size()) - 1u;
    while (p > 0u && isUtf8Continuation(s[p])) {
        --p;
    }
    return p;
}

[[nodiscard]] keel::usize nextUtf8Pos(keel::StringRef s, keel::usize pos) noexcept {
    if (pos >= s.size()) return s.size();
    keel::usize p = pos + 1u;
    while (p < s.size() && isUtf8Continuation(s[p])) {
        ++p;
    }
    return p;
}

[[nodiscard]] bool isWordChar(char ch) noexcept {
    return (ch >= 'a' && ch <= 'z') ||
           (ch >= 'A' && ch <= 'Z') ||
           (ch >= '0' && ch <= '9') ||
           ch == '_' ||
           keel::as<keel::u8>(ch) >= keel::u8(0x80u);
}

[[nodiscard]] keel::usize prevWordPos(keel::StringRef s, keel::usize pos) noexcept {
    keel::usize p = keel::min(pos, s.size());
    while (p > 0u && !isWordChar(s[prevUtf8Pos(s, p)])) {
        p = prevUtf8Pos(s, p);
    }
    while (p > 0u && isWordChar(s[prevUtf8Pos(s, p)])) {
        p = prevUtf8Pos(s, p);
    }
    return p;
}

[[nodiscard]] keel::usize nextWordPos(keel::StringRef s, keel::usize pos) noexcept {
    keel::usize p = keel::min(pos, s.size());
    while (p < s.size() && isWordChar(s[p])) {
        p = nextUtf8Pos(s, p);
    }
    while (p < s.size() && !isWordChar(s[p])) {
        p = nextUtf8Pos(s, p);
    }
    return p;
}

[[nodiscard]] keel::f32 measureMonoWidth(
    guikit::ICanvas* canvas,
    keel::StringRef text,
    keel::f32 font_size
) noexcept {
    if (text.empty()) return 0.0f;
    if (canvas != nullptr) {
        return canvas->MeasureTextStyled(text, font_size, guikit::FontStyle::Monospace).x;
    }
    return keel::as<keel::f32>(text.size()) * font_size * 0.6f;
}

[[nodiscard]] keel::usize hitTestByteCol(
    guikit::ICanvas* canvas,
    keel::StringRef line,
    keel::f32 local_x,
    keel::f32 font_size
) noexcept {
    if (local_x <= 0.0f || line.empty()) {
        return 0u;
    }
    keel::usize p = 0u;
    keel::f32 prev_x = 0.0f;
    while (p < line.size()) {
        const keel::usize next_p = nextUtf8Pos(line, p);
        const keel::f32 cur_x = measureMonoWidth(canvas, line.substr(0u, next_p), font_size);
        if (local_x < (prev_x + cur_x) * 0.5f) {
            return p;
        }
        prev_x = cur_x;
        p = next_p;
    }
    return line.size();
}

void drawHighlightedSpanRange(
    guikit::ICanvas& canvas,
    keel::StringRef text,
    keel::usize line_idx,
    keel::f32 start_x,
    keel::f32 y,
    keel::f32 line_height,
    keel::f32 font_size,
    const guikit::SyntaxConfig& syntax,
    const guikit::UiTheme& theme,
    guikit::Color fallback_color,
    keel::Array<guikit::TextSpan>& spans
) {
    if (text.empty()) return;
    spans.clear();
    guikit::detail::TextArea::HighlightLine(text, line_idx, syntax, spans, theme);
    if (spans.empty()) {
        const keel::f32 w = measureMonoWidth(&canvas, text, font_size);
        canvas.DrawTextBoxStyled(
            text,
            guikit::Rect(start_x, y, keel::max(1.0f, w + 4.0f), line_height),
            font_size,
            fallback_color,
            guikit::FontStyle::Monospace,
            0.0f,
            0.5f
        );
        return;
    }

    auto draw_piece = [&](keel::usize seg_start, keel::usize seg_len, guikit::Color color) {
        if (seg_len == 0u) return;
        const keel::StringRef seg = text.substr(seg_start, seg_len);
        const keel::f32 x = start_x + measureMonoWidth(&canvas, text.substr(0u, seg_start), font_size);
        const keel::f32 w = measureMonoWidth(&canvas, seg, font_size);
        canvas.DrawTextBoxStyled(
            seg,
            guikit::Rect(x, y, keel::max(1.0f, w + 2.0f), line_height),
            font_size,
            color,
            guikit::FontStyle::Monospace,
            0.0f,
            0.5f
        );
    };

    keel::usize cur_col = 0u;
    for (keel::usize s = 0u; s < spans.size(); ++s) {
        const guikit::TextSpan& sp = spans[s];
        const keel::usize sp_start = keel::min<keel::usize>(sp.startCol, text.size());
        const keel::usize sp_end = keel::min<keel::usize>(sp_start + sp.length, text.size());
        if (sp_end <= cur_col) continue;
        const keel::usize clip_start = keel::max(sp_start, cur_col);
        if (clip_start > cur_col) {
            draw_piece(cur_col, clip_start - cur_col, fallback_color);
        }
        if (sp_end > clip_start) {
            draw_piece(clip_start, sp_end - clip_start, sp.color);
            cur_col = sp_end;
        }
    }
    if (cur_col < text.size()) {
        draw_piece(cur_col, text.size() - cur_col, fallback_color);
    }
}

} // namespace

void CommandConsoleView::rebuildHistoryLines(keel::StringRef transcript) {
    m_cachedTranscript = keel::String::from(transcript);
    m_historyLines.clear();

    const keel::StringRef s = m_cachedTranscript.as_ref();
    if (s.empty()) {
        return;
    }

    keel::usize line_start = 0u;
    for (keel::usize i = 0u; i < s.size(); ++i) {
        if (s[i] == '\n') {
            keel::usize len = i - line_start;
            if (len > 0u && s[line_start + len - 1u] == '\r') {
                --len;
            }
            m_historyLines.push_back(LineSlice{.offset = line_start, .length = len});
            line_start = i + 1u;
        }
    }
    if (line_start < s.size()) {
        keel::usize len = s.size() - line_start;
        if (len > 0u && s[line_start + len - 1u] == '\r') {
            --len;
        }
        m_historyLines.push_back(LineSlice{.offset = line_start, .length = len});
    }
}

keel::usize CommandConsoleView::totalLineCount(bool show_prompt) const noexcept {
    return m_historyLines.size() + (show_prompt ? 1u : 0u);
}

keel::StringRef CommandConsoleView::promptPrefix(bool debug_paused) const noexcept {
    return debug_paused ? keel::StringRef("K>> ") : keel::StringRef(">> ");
}

keel::String CommandConsoleView::lineTextCopy(
    keel::usize line_idx,
    bool show_prompt,
    bool debug_paused
) const {
    if (line_idx < m_historyLines.size()) {
        const LineSlice sl = m_historyLines[line_idx];
        return keel::String::from(m_cachedTranscript.as_ref().substr(sl.offset, sl.length));
    }
    if (show_prompt && line_idx == m_historyLines.size()) {
        keel::String out = keel::String::from(promptPrefix(debug_paused));
        out.append(m_input.as_ref());
        return out;
    }
    return {};
}

bool CommandConsoleView::hasSelection() const noexcept {
    return m_hasSel && (m_selAnchor.line != m_selActive.line || m_selAnchor.col != m_selActive.col);
}

void CommandConsoleView::clearSelection() noexcept {
    m_hasSel = false;
    m_selAnchor = {};
    m_selActive = {};
}

void CommandConsoleView::normalizedSelection(TextPos& out_a, TextPos& out_b) const noexcept {
    if (m_selAnchor.line < m_selActive.line ||
        (m_selAnchor.line == m_selActive.line && m_selAnchor.col <= m_selActive.col)) {
        out_a = m_selAnchor;
        out_b = m_selActive;
    } else {
        out_a = m_selActive;
        out_b = m_selAnchor;
    }
}

keel::String CommandConsoleView::extractSelectedText(bool show_prompt, bool debug_paused) const {
    if (!hasSelection()) return {};
    TextPos a{};
    TextPos b{};
    normalizedSelection(a, b);
    const keel::usize n_lines = totalLineCount(show_prompt);
    if (n_lines == 0u) return {};
    a.line = keel::min(a.line, n_lines - 1u);
    b.line = keel::min(b.line, n_lines - 1u);

    keel::String out;
    for (keel::usize li = a.line; li <= b.line; ++li) {
        const keel::String line = lineTextCopy(li, show_prompt, debug_paused);
        const keel::usize c0 = (li == a.line) ? keel::min(a.col, line.size()) : 0u;
        const keel::usize c1 = (li == b.line) ? keel::min(b.col, line.size()) : line.size();
        if (c1 > c0) {
            out.append(line.as_ref().substr(c0, c1 - c0));
        }
        if (li < b.line) {
            out.append("\n");
        }
    }
    return out;
}

void CommandConsoleView::deletePromptSelectionIfAny(keel::usize prompt_line_idx, keel::usize pfx_len) {
    if (!hasSelection()) return;
    TextPos a{};
    TextPos b{};
    normalizedSelection(a, b);
    clearSelection();

    if (a.line == prompt_line_idx && b.line == prompt_line_idx) {
        const keel::usize i0 = (a.col > pfx_len) ? keel::min(a.col - pfx_len, m_input.size()) : 0u;
        const keel::usize i1 = (b.col > pfx_len) ? keel::min(b.col - pfx_len, m_input.size()) : 0u;
        if (i1 > i0) {
            keel::String next = keel::String::from(m_input.as_ref().substr(0u, i0));
            next.append(m_input.as_ref().substr(i1));
            m_input = keel::move(next);
            m_cursor = i0;
            ++m_editRevision;
        }
    }
}

void CommandConsoleView::setPromptCursor(
    keel::usize byte_pos,
    bool extend_selection,
    keel::usize prompt_line_idx,
    keel::usize pfx_len
) noexcept {
    const keel::usize clamped = keel::min(byte_pos, m_input.size());
    if (extend_selection) {
        if (!m_hasSel || m_selAnchor.line != prompt_line_idx) {
            m_hasSel = true;
            m_selAnchor = TextPos{.line = prompt_line_idx, .col = pfx_len + m_cursor};
        }
        m_cursor = clamped;
        m_selActive = TextPos{.line = prompt_line_idx, .col = pfx_len + m_cursor};
    } else {
        clearSelection();
        m_cursor = clamped;
    }
}

void CommandConsoleView::insertIntoPrompt(
    keel::StringRef utf8,
    keel::usize prompt_line_idx,
    keel::usize pfx_len
) {
    if (utf8.empty()) return;
    deletePromptSelectionIfAny(prompt_line_idx, pfx_len);
    const keel::usize pos = keel::min(m_cursor, m_input.size());
    keel::String next;
    next.reserve(m_input.size() + utf8.size());
    next.append(m_input.as_ref().substr(0u, pos));
    next.append(utf8);
    next.append(m_input.as_ref().substr(pos));
    m_input = keel::move(next);
    m_cursor = pos + utf8.size();
    m_browsingHistory = false;
    ++m_editRevision;
}

void CommandConsoleView::setInput(keel::StringRef text, keel::usize cursor_pos) {
    m_input = keel::String::from(text);
    m_cursor = keel::min(cursor_pos, m_input.size());
    clearSelection();
    m_browsingHistory = false;
    m_pendingScrollToBottom = true;
    ++m_editRevision;
}

void CommandConsoleView::pushHistory(keel::StringRef cmd) {
    if (cmd.empty()) return;
    if (m_history.empty() || m_history.back() != cmd) {
        m_history.push_back(keel::String::from(cmd));
        if (m_history.size() > kMaxHistoryEntries) {
            m_history.erase(0u);
        }
    }
    m_historyIdx = m_history.size();
    m_browsingHistory = false;
    m_historyDraft.clear();
}

CommandConsoleView::TextPos CommandConsoleView::hitTestPoint(
    guikit::Vec2 pt,
    guikit::Rect text_rect,
    keel::f32 font_size,
    keel::f32 line_height,
    bool show_prompt,
    bool debug_paused,
    guikit::ICanvas* canvas
) const {
    const keel::usize n_lines = totalLineCount(show_prompt);
    if (n_lines == 0u) {
        return TextPos{0u, 0u};
    }
    const keel::f32 rel_y = (pt.y - text_rect.y) + m_scrollY;
    keel::usize line_idx = 0u;
    if (rel_y <= 0.0f) {
        line_idx = 0u;
    } else {
        line_idx = keel::min(keel::as<keel::usize>(keel::floor(rel_y / line_height)), n_lines - 1u);
    }
    const keel::String line = lineTextCopy(line_idx, show_prompt, debug_paused);
    const keel::usize col = hitTestByteCol(canvas, line.as_ref(), pt.x - text_rect.x, font_size);
    return TextPos{.line = line_idx, .col = col};
}

void CommandConsoleView::render(
    guikit::Context& ui,
    keel::StringRef transcript,
    keel::u64 transcript_rev,
    bool connected,
    bool busy,
    bool debug_paused,
    const CommandConsoleCallbacks& cb
) {
    if (m_lastTranscriptRev != transcript_rev || (m_cachedTranscript.empty() && !transcript.empty())) {
        m_lastTranscriptRev = transcript_rev;
        rebuildHistoryLines(transcript);
        m_pendingScrollToBottom = true;
    }

    const bool show_prompt = connected && (!busy || debug_paused || !m_input.empty());
    if (show_prompt && !m_wasShowingPrompt) {
        m_pendingScrollToBottom = true;
    }
    m_wasShowingPrompt = show_prompt;

    const keel::usize prompt_line_idx = m_historyLines.size();
    const keel::StringRef pfx = promptPrefix(debug_paused);
    const keel::usize pfx_len = pfx.size();

    const guikit::UiTheme& theme_pre = ui.GetTheme();
    const keel::f32 font_size = theme_pre.GetTypography(guikit::TextRole::CodeSmall).fontSize;
    const keel::f32 line_height = keel::ceil(font_size * 1.48f);
    const guikit::ScrollbarMetrics sb_metrics = theme_pre.GetScrollbar(guikit::UiSize::Sm);
    const keel::f32 sb_reserve = sb_metrics.trackWidth + sb_metrics.margin * 2.0f + 2.0f;

    const keel::usize n_lines = totalLineCount(show_prompt);
    const keel::f32 content_h = keel::as<keel::f32>(n_lines) * line_height + kPadY * 2.0f;

    // Pre-snap scrollY to bottom before paint so new output shows immediately on the same frame
    if (m_pendingScrollToBottom && m_lastBounds.h > 4.0f) {
        const keel::f32 max_scroll = keel::max(0.0f, content_h - m_lastBounds.h);
        m_scrollY = max_scroll;
        m_pendingScrollToBottom = false;
    }

    if (m_pendingFocus && m_widgetId.IsValid()) {
        ui.RequestFocus(m_widgetId, guikit::FocusReason::Keyboard);
        m_pendingFocus = false;
    }

    const bool pre_focused = m_widgetId.IsValid() && ui.IsFocused(m_widgetId);
    const bool caret_vis = pre_focused && ui.IsCursorVisible();
    const keel::u64 scroll_bits = keel::as<keel::u64>(keel::max(0.0f, m_scrollY) * 16.0f);
    const keel::u64 sel_hash = m_hasSel
        ? ((keel::as<keel::u64>(m_selAnchor.line) << 32u) ^
           keel::as<keel::u64>(m_selAnchor.col) ^
           (keel::as<keel::u64>(m_selActive.line) << 16u) ^
           (keel::as<keel::u64>(m_selActive.col) * 2654435761ULL) ^ 0xA5A5A5A5ULL)
        : 0ULL;
    const keel::u64 flags_hash =
        (show_prompt ? 1ULL : 0ULL) |
        (debug_paused ? 2ULL : 0ULL) |
        (caret_vis ? 4ULL : 0ULL) |
        (m_vscroll.dragging ? 8ULL : 0ULL) |
        (m_vscroll.hovered ? 16ULL : 0ULL) |
        (keel::as<keel::u64>(m_vscroll.hoveredPart) << 5u) |
        (keel::as<keel::u64>(m_vscroll.pressedPart) << 8u);

    CommandConsoleView* self = this;
    const keel::u64 content_hash =
        (m_lastTranscriptRev * 1315423911ULL) ^
        (m_editRevision * 2654435761ULL) ^
        (keel::as<keel::u64>(m_cursor) * 11400714819323198485ULL) ^
        (scroll_bits * 0x9E3779B97F4A7C15ULL) ^
        sel_hash ^
        (flags_hash * 0x517CC1B727220A95ULL);

    const guikit::Response res = guikit::CanvasWidget(
        ui,
        {
            .intrinsicSize = {320.0f, 160.0f},
            .focusable = true,
            .clip = true,
            .cursor = guikit::CursorType::Text,
            .contentHash = content_hash,
            .alwaysDirty = false,
            .size = guikit::UiSize::Sm,
            .width = guikit::SizeMode::Stretch,
            .height = guikit::SizeMode::Stretch
        },
        [self, show_prompt, debug_paused, font_size, line_height, sb_metrics, sb_reserve](
            guikit::ICanvas& canvas,
            guikit::Rect bounds,
            const guikit::Response& state,
            const guikit::UiTheme& theme
        ) {
            const guikit::ThemePalette& pal = theme.palette;
            const bool focused_now = state.focused || (state.ctx != nullptr && state.ctx->IsFocused(state.id));
            const guikit::Color bg = (theme.syntax.editorBg.a > 0u) ? theme.syntax.editorBg : pal.inputBackground;
            const guikit::Color border_col = focused_now ? pal.accent : pal.border;
            const keel::f32 corner_r = theme.GetMetrics(guikit::UiSize::Sm).cornerRadius;
            canvas.DrawRoundRect(bounds, corner_r, bg, border_col, 1.0f);

            const keel::usize total_lines = self->totalLineCount(show_prompt);
            const keel::f32 total_h = keel::as<keel::f32>(total_lines) * line_height + kPadY * 2.0f;
            const guikit::ScrollbarGeometry vgeom = guikit::Scrollbar::ComputeVertical(
                bounds,
                total_h,
                self->m_scrollY,
                sb_metrics,
                theme.scrollbarStyle
            );

            const keel::f32 right_inset = vgeom.visible ? sb_reserve : kPadX;
            const guikit::Rect text_rect(
                bounds.x + kPadX,
                bounds.y + kPadY,
                keel::max(1.0f, bounds.w - kPadX - right_inset),
                keel::max(1.0f, bounds.h - kPadY * 2.0f)
            );

            canvas.PushClip(guikit::Rect(bounds.x + 1.0f, bounds.y + 1.0f, keel::max(0.0f, bounds.w - 2.0f), keel::max(0.0f, bounds.h - 2.0f)));

            if (total_lines == 0u) {
                canvas.DrawTextBoxStyled(
                    "Engine disconnected...",
                    guikit::Rect(text_rect.x, text_rect.y, text_rect.w, line_height),
                    font_size,
                    pal.textMuted,
                    guikit::FontStyle::Monospace,
                    0.0f,
                    0.5f
                );
                canvas.PopClip();
                return;
            }

            const keel::f32 clamped_scroll = keel::clamp(self->m_scrollY, 0.0f, vgeom.maxScroll);
            const keel::usize first_vis = keel::as<keel::usize>(keel::max(0.0f, keel::floor(clamped_scroll / line_height)));
            const keel::usize vis_count = keel::as<keel::usize>(keel::ceil(text_rect.h / line_height)) + 2u;
            const keel::usize end_vis = keel::min(total_lines, first_vis + vis_count);

            const guikit::SyntaxConfig matlab_syntax = guikit::SyntaxConfig::Matlab();
            const guikit::Color prompt_col = debug_paused
                ? theme.GetVariant(guikit::UiVariant::Warning).text
                : pal.accent;
            const guikit::Color err_col = theme.GetVariant(guikit::UiVariant::Danger).text;
            const guikit::Color sel_bg = (theme.syntax.selectionBg.a > 0u)
                ? theme.syntax.selectionBg
                : pal.accent.WithAlphaF(0.28f);

            const bool draw_sel = self->hasSelection();
            TextPos sel_a{};
            TextPos sel_b{};
            if (draw_sel) {
                self->normalizedSelection(sel_a, sel_b);
            }

            keel::Array<guikit::TextSpan> spans;
            spans.reserve(32u);

            for (keel::usize li = first_vis; li < end_vis; ++li) {
                const keel::f32 y = text_rect.y + keel::as<keel::f32>(li) * line_height - clamped_scroll;
                const bool is_live_prompt = (show_prompt && li == self->m_historyLines.size());

                // Selection highlight band
                if (draw_sel && li >= sel_a.line && li <= sel_b.line) {
                    const keel::String full_line = self->lineTextCopy(li, show_prompt, debug_paused);
                    const keel::usize c0 = (li == sel_a.line) ? keel::min(sel_a.col, full_line.size()) : 0u;
                    const keel::usize c1 = (li == sel_b.line) ? keel::min(sel_b.col, full_line.size()) : full_line.size();
                    const keel::f32 x0 = text_rect.x + measureMonoWidth(&canvas, full_line.as_ref().substr(0u, c0), font_size);
                    keel::f32 x1 = text_rect.x + measureMonoWidth(&canvas, full_line.as_ref().substr(0u, c1), font_size);
                    if (li < sel_b.line && c1 == full_line.size()) {
                        x1 = keel::max(x1 + 6.0f, x0 + 6.0f);
                    }
                    if (x1 > x0) {
                        canvas.DrawRoundRect(guikit::Rect(x0, y + 1.0f, x1 - x0, line_height - 2.0f), 2.0f, sel_bg);
                    }
                }

                if (is_live_prompt) {
                    const keel::StringRef live_pfx = self->promptPrefix(debug_paused);
                    const keel::f32 pfx_w = measureMonoWidth(&canvas, live_pfx, font_size);
                    canvas.DrawTextBoxStyled(
                        live_pfx,
                        guikit::Rect(text_rect.x, y, keel::max(1.0f, pfx_w + 2.0f), line_height),
                        font_size,
                        prompt_col,
                        guikit::FontStyle::Monospace,
                        0.0f,
                        0.5f
                    );

                    const keel::f32 code_x = text_rect.x + pfx_w;
                    if (!self->m_input.empty()) {
                        drawHighlightedSpanRange(
                            canvas,
                            self->m_input.as_ref(),
                            li,
                            code_x,
                            y,
                            line_height,
                            font_size,
                            matlab_syntax,
                            theme,
                            pal.textPrimary,
                            spans
                        );
                    }

                    // Blinking caret on live prompt line
                    if (focused_now && state.ctx != nullptr && state.ctx->IsCursorVisible()) {
                        const keel::usize safe_cur = keel::min(self->m_cursor, self->m_input.size());
                        const keel::f32 caret_x = code_x + measureMonoWidth(
                            &canvas,
                            self->m_input.as_ref().substr(0u, safe_cur),
                            font_size
                        );
                        canvas.DrawRect(guikit::Rect(caret_x, y + 2.0f, 2.0f, line_height - 4.0f), pal.accent);
                    }
                } else {
                    const LineSlice sl = self->m_historyLines[li];
                    const keel::StringRef line_ref = self->m_cachedTranscript.as_ref().substr(sl.offset, sl.length);
                    if (line_ref.empty()) continue;

                    if (line_ref.starts_with(">> ") || line_ref.starts_with("K>> ")) {
                        const bool is_k = line_ref.starts_with("K>> ");
                        const keel::usize hist_pfx_len = is_k ? 4u : 3u;
                        const keel::StringRef hp = line_ref.substr(0u, hist_pfx_len);
                        const keel::StringRef rest = line_ref.substr(hist_pfx_len);
                        const keel::f32 pw = measureMonoWidth(&canvas, hp, font_size);
                        canvas.DrawTextBoxStyled(
                            hp,
                            guikit::Rect(text_rect.x, y, keel::max(1.0f, pw + 2.0f), line_height),
                            font_size,
                            is_k ? theme.GetVariant(guikit::UiVariant::Warning).text : pal.accent,
                            guikit::FontStyle::Monospace,
                            0.0f,
                            0.5f
                        );
                        drawHighlightedSpanRange(
                            canvas,
                            rest,
                            li,
                            text_rect.x + pw,
                            y,
                            line_height,
                            font_size,
                            matlab_syntax,
                            theme,
                            pal.textPrimary,
                            spans
                        );
                    } else if (line_ref.starts_with("Error:") || line_ref.starts_with("^C ")) {
                        const keel::f32 tw = measureMonoWidth(&canvas, line_ref, font_size);
                        canvas.DrawTextBoxStyled(
                            line_ref,
                            guikit::Rect(text_rect.x, y, keel::max(1.0f, tw + 4.0f), line_height),
                            font_size,
                            err_col,
                            guikit::FontStyle::Monospace,
                            0.0f,
                            0.5f
                        );
                    } else {
                        const keel::f32 tw = measureMonoWidth(&canvas, line_ref, font_size);
                        canvas.DrawTextBoxStyled(
                            line_ref,
                            guikit::Rect(text_rect.x, y, keel::max(1.0f, tw + 4.0f), line_height),
                            font_size,
                            pal.textPrimary,
                            guikit::FontStyle::Monospace,
                            0.0f,
                            0.5f
                        );
                    }
                }
            }

            if (vgeom.visible) {
                guikit::Scrollbar::DrawVertical(canvas, vgeom, self->m_vscroll, sb_metrics, theme);
            }

            canvas.PopClip();
        }
    );

    m_widgetId = res.id;
    m_lastBounds = res.rect;

    // ── Vertical Scrollbar & Mouse Wheel ────────────────────────────────────
    const keel::f32 prev_scroll = m_scrollY;
    const guikit::ScrollbarGeometry vgeom = guikit::Scrollbar::UpdateVertical(
        ui,
        res.id,
        res.rect,
        content_h,
        m_scrollY,
        m_vscroll,
        sb_metrics,
        res.rect
    );
    if (m_pendingScrollToBottom) {
        m_scrollY = vgeom.maxScroll;
        m_pendingScrollToBottom = false;
        ui.RequestRepaint(2);
    } else if (m_scrollY != prev_scroll) {
        ui.RequestRepaint(2);
    }

    const keel::f32 right_inset = vgeom.visible ? sb_reserve : kPadX;
    const guikit::Rect text_rect(
        res.rect.x + kPadX,
        res.rect.y + kPadY,
        keel::max(1.0f, res.rect.w - kPadX - right_inset),
        keel::max(1.0f, res.rect.h - kPadY * 2.0f)
    );

    // ── Mouse Click & Drag Selection ────────────────────────────────────────
    const guikit::Vec2 mouse = ui.GetMousePos();
    const bool over_scrollbar = vgeom.visible && vgeom.barRect.Contains(mouse);
    if (res.hovered && !over_scrollbar) {
        ui.SetCursor(guikit::CursorType::Text);
    }

    if (res.hovered && !over_scrollbar && ui.IsMouseClicked(guikit::MouseButton::Left)) {
        ui.RequestFocus(res.id, guikit::FocusReason::Pointer);
        const TextPos hit = hitTestPoint(mouse, text_rect, font_size, line_height, show_prompt, debug_paused, ui.GetCanvas());
        const keel::f64 now = ui.GetCurrentTimeSec();
        const keel::f32 dist = (mouse - m_lastClickPos).Length();
        const bool is_double = (now - m_lastClickSec) <= 0.35 && dist <= 6.0f;
        m_lastClickSec = now;
        m_lastClickPos = mouse;

        if (is_double) {
            const keel::String line = lineTextCopy(hit.line, show_prompt, debug_paused);
            keel::usize w0 = hit.col;
            keel::usize w1 = hit.col;
            while (w0 > 0u && isWordChar(line[prevUtf8Pos(line.as_ref(), w0)])) {
                w0 = prevUtf8Pos(line.as_ref(), w0);
            }
            while (w1 < line.size() && isWordChar(line[w1])) {
                w1 = nextUtf8Pos(line.as_ref(), w1);
            }
            m_hasSel = true;
            m_selAnchor = TextPos{.line = hit.line, .col = w0};
            m_selActive = TextPos{.line = hit.line, .col = w1};
            m_draggingSel = false;
            if (show_prompt && hit.line == prompt_line_idx && w1 >= pfx_len) {
                m_cursor = keel::min(w1 - pfx_len, m_input.size());
            }
        } else {
            m_hasSel = true;
            m_selAnchor = hit;
            m_selActive = hit;
            m_draggingSel = true;
            if (show_prompt && hit.line == prompt_line_idx) {
                m_cursor = (hit.col > pfx_len) ? keel::min(hit.col - pfx_len, m_input.size()) : 0u;
            }
        }
        ui.ResetCursorBlink();
        ui.RequestRepaint(2);
    }

    if (m_draggingSel) {
        if (ui.IsMouseDown(guikit::MouseButton::Left)) {
            const TextPos hit = hitTestPoint(mouse, text_rect, font_size, line_height, show_prompt, debug_paused, ui.GetCanvas());
            m_selActive = hit;
            if (show_prompt && hit.line == prompt_line_idx) {
                m_cursor = (hit.col > pfx_len) ? keel::min(hit.col - pfx_len, m_input.size()) : 0u;
            }
            if (mouse.y < text_rect.y && m_scrollY > 0.0f) {
                m_scrollY = keel::max(0.0f, m_scrollY - line_height * 0.5f);
            } else if (mouse.y > text_rect.Bottom() && m_scrollY < vgeom.maxScroll) {
                m_scrollY = keel::min(vgeom.maxScroll, m_scrollY + line_height * 0.5f);
            }
            ui.RequestRepaint(2);
        } else {
            m_draggingSel = false;
            if (!hasSelection()) {
                clearSelection();
            }
        }
    }

    bool scroll_to_prompt = false;
    bool input_changed = false;

    auto submit_current = [&]() {
        const keel::String cmd = m_input.clone();
        m_input.clear();
        m_cursor = 0u;
        clearSelection();
        m_browsingHistory = false;
        m_historyDraft.clear();
        ++m_editRevision;
        scroll_to_prompt = true;
        input_changed = true;
        if (!cmd.empty()) {
            pushHistory(cmd.as_ref());
            if (cb.on_submit) {
                cb.on_submit(cmd.as_ref());
            }
        }
    };

    auto paste_clipboard = [&]() {
        if (!connected) return;
        const keel::String clip = ui.GetClipboardText();
        if (clip.empty()) return;
        keel::usize start = 0u;
        for (keel::usize i = 0u; i < clip.size(); ++i) {
            if (clip[i] == '\n') {
                keel::usize len = i - start;
                if (len > 0u && clip[start + len - 1u] == '\r') --len;
                insertIntoPrompt(clip.as_ref().substr(start, len), prompt_line_idx, pfx_len);
                submit_current();
                start = i + 1u;
            }
        }
        if (start < clip.size()) {
            keel::usize len = clip.size() - start;
            if (len > 0u && clip[start + len - 1u] == '\r') --len;
            insertIntoPrompt(clip.as_ref().substr(start, len), prompt_line_idx, pfx_len);
            scroll_to_prompt = true;
            input_changed = true;
        }
    };

    // ── Context Menu (Copy / Paste / Clear) ─────────────────────────────────
    if (auto menu = guikit::ContextMenuOnRightClick(ui, res)) {
        if (menu.Item("Copy", {.shortcut = "Ctrl+C", .icon = guikit::Icon::Copy(), .disabled = !hasSelection()})) {
            const keel::String sel = extractSelectedText(show_prompt, debug_paused);
            if (!sel.empty()) {
                ui.SetClipboardText(sel.as_ref());
            }
        }
        if (menu.Item("Paste", {.shortcut = "Ctrl+V", .disabled = !connected})) {
            paste_clipboard();
            ui.RequestFocus(res.id, guikit::FocusReason::Pointer);
        }
        menu.Separator();
        if (menu.Item("Clear Command Window", {.icon = guikit::Icon::Trash()})) {
            clearSelection();
            if (cb.on_clear) cb.on_clear();
        }
    }

    // ── Keyboard & Text Input Handling ──────────────────────────────────────
    const bool is_focused = ui.IsFocused(res.id);
    if (is_focused) {
        ui.RegisterCustomTextEdit(res.id, /*multiline=*/true, /*readOnly=*/!connected);

        if (connected) {
            const keel::Array<keel::String> pending_text = ui.ConsumePendingTextInput();
            for (keel::usize i = 0u; i < pending_text.size(); ++i) {
                if (!pending_text[i].empty()) {
                    insertIntoPrompt(pending_text[i].as_ref(), prompt_line_idx, pfx_len);
                    scroll_to_prompt = true;
                    input_changed = true;
                }
            }
        } else {
            (void)ui.ConsumePendingTextInput();
        }

        ui.ProcessPendingKeys([&](guikit::Key key, guikit::KeyModifiers mods) -> bool {
            const bool ctrl = mods.ctrl || mods.super;

            // Clipboard Copy or Execution Interrupt (Ctrl+C)
            if (ctrl && !mods.alt && key == guikit::Key::C) {
                if (hasSelection()) {
                    const keel::String sel = extractSelectedText(show_prompt, debug_paused);
                    if (!sel.empty()) {
                        ui.SetClipboardText(sel.as_ref());
                    }
                } else if ((busy || debug_paused) && cb.on_interrupt) {
                    cb.on_interrupt();
                }
                return true;
            }

            // Select All (Ctrl+A): first selects current command, second selects entire transcript
            if (ctrl && !mods.alt && key == guikit::Key::A) {
                const bool prompt_all_selected =
                    show_prompt && !m_input.empty() && hasSelection() &&
                    m_selAnchor.line == prompt_line_idx && m_selActive.line == prompt_line_idx &&
                    ((m_selAnchor.col == pfx_len && m_selActive.col == pfx_len + m_input.size()) ||
                     (m_selActive.col == pfx_len && m_selAnchor.col == pfx_len + m_input.size()));
                if (show_prompt && !m_input.empty() && !prompt_all_selected) {
                    m_hasSel = true;
                    m_selAnchor = TextPos{.line = prompt_line_idx, .col = pfx_len};
                    m_selActive = TextPos{.line = prompt_line_idx, .col = pfx_len + m_input.size()};
                    m_cursor = m_input.size();
                } else if (n_lines > 0u) {
                    const keel::String last_line = lineTextCopy(n_lines - 1u, show_prompt, debug_paused);
                    m_hasSel = true;
                    m_selAnchor = TextPos{.line = 0u, .col = 0u};
                    m_selActive = TextPos{.line = n_lines - 1u, .col = last_line.size()};
                }
                ui.RequestRepaint(2);
                return true;
            }

            // Page scrolling
            if (key == guikit::Key::PageUp) {
                m_scrollY = keel::max(0.0f, m_scrollY - keel::max(line_height, text_rect.h - line_height));
                ui.RequestRepaint(2);
                return true;
            }
            if (key == guikit::Key::PageDown) {
                m_scrollY = keel::min(vgeom.maxScroll, m_scrollY + keel::max(line_height, text_rect.h - line_height));
                ui.RequestRepaint(2);
                return true;
            }

            if (!connected) {
                return false;
            }

            // Clipboard Paste (Ctrl+V)
            if (ctrl && !mods.alt && key == guikit::Key::V) {
                paste_clipboard();
                return true;
            }

            // Clipboard Cut (Ctrl+X)
            if (ctrl && !mods.alt && key == guikit::Key::X) {
                if (hasSelection()) {
                    const keel::String sel = extractSelectedText(show_prompt, debug_paused);
                    if (!sel.empty()) {
                        ui.SetClipboardText(sel.as_ref());
                    }
                    deletePromptSelectionIfAny(prompt_line_idx, pfx_len);
                    scroll_to_prompt = true;
                    input_changed = true;
                }
                return true;
            }

            switch (key) {
                case guikit::Key::Enter:
                case guikit::Key::NumpadEnter:
                    submit_current();
                    return true;

                case guikit::Key::Escape:
                    if (!m_input.empty() || hasSelection()) {
                        m_input.clear();
                        m_cursor = 0u;
                        clearSelection();
                        m_browsingHistory = false;
                        ++m_editRevision;
                        scroll_to_prompt = true;
                        input_changed = true;
                    }
                    return true;

                case guikit::Key::Backspace: {
                    if (hasSelection()) {
                        TextPos a{};
                        TextPos b{};
                        normalizedSelection(a, b);
                        if (a.line == prompt_line_idx && b.line == prompt_line_idx) {
                            deletePromptSelectionIfAny(prompt_line_idx, pfx_len);
                            scroll_to_prompt = true;
                            input_changed = true;
                            return true;
                        }
                        clearSelection();
                    }
                    if (m_cursor > 0u) {
                        const keel::usize del_from = ctrl
                            ? prevWordPos(m_input.as_ref(), m_cursor)
                            : prevUtf8Pos(m_input.as_ref(), m_cursor);
                        keel::String next = keel::String::from(m_input.as_ref().substr(0u, del_from));
                        next.append(m_input.as_ref().substr(m_cursor));
                        m_input = keel::move(next);
                        m_cursor = del_from;
                        m_browsingHistory = false;
                        ++m_editRevision;
                        scroll_to_prompt = true;
                        input_changed = true;
                    }
                    return true;
                }

                case guikit::Key::Delete: {
                    if (hasSelection()) {
                        TextPos a{};
                        TextPos b{};
                        normalizedSelection(a, b);
                        if (a.line == prompt_line_idx && b.line == prompt_line_idx) {
                            deletePromptSelectionIfAny(prompt_line_idx, pfx_len);
                            scroll_to_prompt = true;
                            input_changed = true;
                            return true;
                        }
                        clearSelection();
                    }
                    if (m_cursor < m_input.size()) {
                        const keel::usize del_to = ctrl
                            ? nextWordPos(m_input.as_ref(), m_cursor)
                            : nextUtf8Pos(m_input.as_ref(), m_cursor);
                        keel::String next = keel::String::from(m_input.as_ref().substr(0u, m_cursor));
                        next.append(m_input.as_ref().substr(del_to));
                        m_input = keel::move(next);
                        m_browsingHistory = false;
                        ++m_editRevision;
                        scroll_to_prompt = true;
                        input_changed = true;
                    }
                    return true;
                }

                case guikit::Key::Left: {
                    const keel::usize target = ctrl
                        ? prevWordPos(m_input.as_ref(), m_cursor)
                        : prevUtf8Pos(m_input.as_ref(), m_cursor);
                    setPromptCursor(target, mods.shift, prompt_line_idx, pfx_len);
                    scroll_to_prompt = true;
                    return true;
                }

                case guikit::Key::Right: {
                    const keel::usize target = ctrl
                        ? nextWordPos(m_input.as_ref(), m_cursor)
                        : nextUtf8Pos(m_input.as_ref(), m_cursor);
                    setPromptCursor(target, mods.shift, prompt_line_idx, pfx_len);
                    scroll_to_prompt = true;
                    return true;
                }

                case guikit::Key::Home:
                    setPromptCursor(0u, mods.shift, prompt_line_idx, pfx_len);
                    scroll_to_prompt = true;
                    return true;

                case guikit::Key::End:
                    setPromptCursor(m_input.size(), mods.shift, prompt_line_idx, pfx_len);
                    scroll_to_prompt = true;
                    return true;

                case guikit::Key::Up:
                    if (!m_history.empty()) {
                        if (!m_browsingHistory) {
                            m_historyDraft = m_input.clone();
                            m_historyIdx = m_history.size();
                            m_browsingHistory = true;
                        }
                        if (m_historyIdx > 0u) {
                            --m_historyIdx;
                        }
                        if (m_historyIdx < m_history.size()) {
                            m_input = m_history[m_historyIdx].clone();
                            m_cursor = m_input.size();
                            clearSelection();
                            ++m_editRevision;
                            scroll_to_prompt = true;
                            input_changed = true;
                        }
                    }
                    return true;

                case guikit::Key::Down:
                    if (m_browsingHistory) {
                        if (m_historyIdx + 1u < m_history.size()) {
                            ++m_historyIdx;
                            m_input = m_history[m_historyIdx].clone();
                        } else {
                            m_historyIdx = m_history.size();
                            m_input = m_historyDraft.clone();
                            m_browsingHistory = false;
                        }
                        m_cursor = m_input.size();
                        clearSelection();
                        ++m_editRevision;
                        scroll_to_prompt = true;
                        input_changed = true;
                    }
                    return true;

                case guikit::Key::Tab:
                    if (cb.on_complete) {
                        cb.on_complete(m_input.as_ref(), m_cursor);
                    }
                    return true;

                default:
                    return false;
            }
        });
    }

    if (scroll_to_prompt) {
        m_scrollY = vgeom.maxScroll;
        m_pendingScrollToBottom = true;
        ui.ResetCursorBlink();
        ui.RequestRepaint(2);
    }
    if (input_changed && cb.on_input_edited) {
        cb.on_input_edited();
    }
}

} // namespace numkit::ide
