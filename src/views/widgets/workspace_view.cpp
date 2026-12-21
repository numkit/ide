#include <numkit/ide/views/widgets/workspace_view.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/display/empty_state.hpp>
#include <guikit/display/heading.hpp>
#include <guikit/display/separator.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/display/text.hpp>
#include <guikit/fields/address_bar.hpp>
#include <guikit/layout/column.hpp>
#include <guikit/layout/row.hpp>
#include <guikit/layout/spacer.hpp>
#include <guikit/overlays/toast.hpp>
#include <guikit/surfaces/box.hpp>
#include <guikit/surfaces/card.hpp>
#include <guikit/surfaces/header_bar.hpp>
#include <guikit/surfaces/status_bar.hpp>
#include <guikit/surfaces/toolbar.hpp>
#include <keel/format.h>
#include <keel/fs.h>
#include <numkit/ide/value_formatter.hpp>
#include <numkit/ide/views/modals/modal_surface_host.hpp>

namespace numkit::ide {

namespace {

inline constexpr keel::StringRef kWorkspaceHistoryToken = ":workspace";

[[nodiscard]] bool inspectStepsEqual(const InspectStep& a, const InspectStep& b) noexcept {
    if (a.kind != b.kind) {
        return false;
    }
    if (a.kind == StepKind::Field) {
        return a.field_name == b.field_name;
    }
    return a.index == b.index;
}

[[nodiscard]] bool inspectPathsEqual(
    keel::ArrayRef<InspectStep> a,
    keel::ArrayRef<InspectStep> b
) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (keel::usize i = 0u; i < a.size(); ++i) {
        if (!inspectStepsEqual(a[i], b[i])) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] keel::String formatSegmentLabel(const InspectStep& step) {
    if (step.kind == StepKind::Field) {
        if (!step.field_name.empty() && (step.field_name[0u] == '/' || step.field_name[0u] == '@')) {
            return step.field_name.clone();
        }
        return keel::format(".{}", step.field_name);
    }
    if (step.kind == StepKind::StructElem) {
        return keel::format("({})", step.index + 1u);
    }
    return keel::format("{{{}}}", step.index + 1u);
}

[[nodiscard]] keel::String formatEntryMetaSuffix(const WorkspaceVarEntry& entry, keel::Arena& arena) {
    const keel::StringRef dims_str = formatDims(entry.dims, arena);
    const bool need_cplx_prefix = (entry.dtype == WireDType::Complex64) && !entry.class_name.contains("complex");
    if (dims_str.empty()) {
        if (need_cplx_prefix) {
            return keel::format("complex {}", entry.class_name.empty() ? keel::StringRef("double") : entry.class_name.as_ref());
        }
        return entry.class_name.clone();
    }
    if (entry.class_name.empty()) {
        return need_cplx_prefix ? keel::format("{} complex", dims_str) : keel::String::from(dims_str);
    }
    return need_cplx_prefix
        ? keel::format("{} complex {}", dims_str, entry.class_name)
        : keel::format("{} {}", dims_str, entry.class_name);
}

[[nodiscard]] constexpr char asciiLowerInsp(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? keel::as<char>(c - 'A' + 'a') : c;
}

[[nodiscard]] bool asciiEqualsIgnoreCaseInsp(keel::StringRef a, keel::StringRef b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (keel::usize i = 0u; i < a.size(); ++i) {
        if (asciiLowerInsp(a[i]) != asciiLowerInsp(b[i])) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool asciiStartsWithIgnoreCaseInsp(keel::StringRef haystack, keel::StringRef needle) noexcept {
    if (needle.size() > haystack.size()) {
        return false;
    }
    for (keel::usize i = 0u; i < needle.size(); ++i) {
        if (asciiLowerInsp(haystack[i]) != asciiLowerInsp(needle[i])) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool asciiContainsIgnoreCaseInsp(keel::StringRef haystack, keel::StringRef needle) noexcept {
    if (needle.empty()) {
        return true;
    }
    if (needle.size() > haystack.size()) {
        return false;
    }
    const keel::usize limit = haystack.size() - needle.size();
    for (keel::usize i = 0u; i <= limit; ++i) {
        bool match = true;
        for (keel::usize j = 0u; j < needle.size(); ++j) {
            if (asciiLowerInsp(haystack[i + j]) != asciiLowerInsp(needle[j])) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] keel::StringRef trimAsciiInsp(keel::StringRef s) noexcept {
    keel::usize lo = 0u;
    keel::usize hi = s.size();
    while (lo < hi && (s[lo] == ' ' || s[lo] == '\t' || s[lo] == '\r' || s[lo] == '\n')) {
        ++lo;
    }
    while (hi > lo && (s[hi - 1u] == ' ' || s[hi - 1u] == '\t' || s[hi - 1u] == '\r' || s[hi - 1u] == '\n')) {
        --hi;
    }
    return s.substr(lo, hi - lo);
}

void fillDepthCacheSlot(
    InspectorDepthCache& slot,
    keel::StringRef prefix_key,
    keel::u64 generation,
    const InspectPathResponse& ir
) {
    slot.prefix_key = keel::String::from(prefix_key);
    slot.synced_generation = generation;
    slot.children.clear();

    keel::Arena scratch(4096u);
    constexpr keel::u64 kMaxIndexedDropdown = 64u;

    if (ir.node_kind == InspectNodeKind::StructScalar) {
        if (!ir.children.empty()) {
            slot.children.reserve(ir.children.size());
            for (keel::usize i = 0u; i < ir.children.size(); ++i) {
                InspectStep st;
                st.kind = StepKind::Field;
                st.field_name = ir.children[i].name.clone();
                const keel::StringRef cname = ir.children[i].name.as_ref();
                const bool raw_prefix = !cname.empty() && (cname[0u] == '/' || cname[0u] == '@');
                slot.children.push_back(InspectorChildOption{
                    .label = raw_prefix ? keel::String::from(cname) : keel::format(".{}", cname),
                    .suffix = formatEntryMetaSuffix(ir.children[i], scratch),
                    .step = keel::move(st)
                });
            }
        } else if (!ir.fields.empty()) {
            slot.children.reserve(ir.fields.size());
            for (keel::usize i = 0u; i < ir.fields.size(); ++i) {
                InspectStep st;
                st.kind = StepKind::Field;
                st.field_name = ir.fields[i].clone();
                slot.children.push_back(InspectorChildOption{
                    .label = keel::format(".{}", ir.fields[i]),
                    .suffix = {},
                    .step = keel::move(st)
                });
            }
        }
    } else if (ir.node_kind == InspectNodeKind::StructArray) {
        // Note: `ir.children` for `StructArray` is the flattened `(emit_elems * n_fields)` table of
        // field cells, NOT the 1-to-1 list of struct elements. Derive the element count from
        // `self_meta.numel` (or `children.size() / n_fields`) and label each child as a scalar struct.
        const keel::usize n_fields = ir.fields.size();
        const keel::u64 inferred_elems = (n_fields > 0u)
            ? keel::as<keel::u64>(ir.children.size() / n_fields)
            : 0u;
        const keel::u64 total = keel::max<keel::u64>(ir.self_meta.numel, inferred_elems);
        const keel::u64 count = keel::min<keel::u64>(total, kMaxIndexedDropdown);
        const keel::String elem_suffix = (n_fields > 0u)
            ? keel::format("1x1 struct ({} {})", n_fields, (n_fields == 1u) ? "field" : "fields")
            : keel::String::from("1x1 struct");
        slot.children.reserve(keel::as<keel::usize>(count));
        for (keel::u64 i = 0u; i < count; ++i) {
            InspectStep st;
            st.kind = StepKind::StructElem;
            st.index = i;
            slot.children.push_back(InspectorChildOption{
                .label = keel::format("({})", i + 1u),
                .suffix = elem_suffix.clone(),
                .step = keel::move(st)
            });
        }
    } else if (ir.node_kind == InspectNodeKind::CellArray) {
        const keel::u64 total = keel::max<keel::u64>(ir.self_meta.numel, ir.children.size());
        const keel::u64 count = keel::min<keel::u64>(total, kMaxIndexedDropdown);
        slot.children.reserve(keel::as<keel::usize>(count));
        for (keel::u64 i = 0u; i < count; ++i) {
            InspectStep st;
            st.kind = StepKind::CellElem;
            st.index = i;
            keel::String sfx;
            if (i < ir.children.size()) {
                sfx = formatEntryMetaSuffix(ir.children[keel::as<keel::usize>(i)], scratch);
            }
            slot.children.push_back(InspectorChildOption{
                .label = keel::format("{{{}}}", i + 1u),
                .suffix = keel::move(sfx),
                .step = keel::move(st)
            });
        }
    } else if (ir.node_kind == InspectNodeKind::Table) {
        const keel::usize n_cols = !ir.children.empty() ? ir.children.size() : ir.fields.size();
        slot.children.reserve(n_cols + 1u);
        for (keel::usize i = 0u; i < n_cols; ++i) {
            const keel::StringRef col_name = (i < ir.children.size())
                ? ir.children[i].name.as_ref()
                : ir.fields[i].as_ref();
            InspectStep st;
            st.kind = StepKind::Field;
            st.field_name = keel::String::from(col_name);
            keel::String sfx = (i < ir.children.size())
                ? formatEntryMetaSuffix(ir.children[i], scratch)
                : keel::String{};
            slot.children.push_back(InspectorChildOption{
                .label = keel::format(".{}", col_name),
                .suffix = keel::move(sfx),
                .step = keel::move(st)
            });
        }
        InspectStep props_step;
        props_step.kind = StepKind::Field;
        props_step.field_name = keel::String::from("Properties");
        slot.children.push_back(InspectorChildOption{
            .label = keel::String::from(".Properties"),
            .suffix = keel::String::from("1x1 struct"),
            .step = keel::move(props_step)
        });
    }
}

void updateDepthCacheFromResponse(
    InspectorDocument& doc,
    keel::usize depth,
    keel::StringRef prefix_key,
    keel::u64 generation,
    const InspectPathResponse& ir
) {
    if (doc.depth_cache.size() <= depth) {
        doc.depth_cache.resize(depth + 1u);
    }
    fillDepthCacheSlot(doc.depth_cache[depth], prefix_key, generation, ir);
}

[[nodiscard]] const InspectorDepthCache* findMatchingDepthCache(
    const InspectorDocument& doc,
    keel::usize depth,
    keel::StringRef prefix_key
) noexcept {
    if (depth >= doc.depth_cache.size()) {
        return nullptr;
    }
    const InspectorDepthCache& slot = doc.depth_cache[depth];
    if (slot.prefix_key.as_ref() != prefix_key || slot.children.empty()) {
        return nullptr;
    }
    return &slot;
}

} // namespace

void WorkspaceView::navigateToWorkspace(bool record_history) {
    if (m_doc != nullptr) {
        m_retiredDocs.push_back(keel::move(m_doc));
    }
    m_workspaceRootActive = true;
    m_workspacePathInput.clear();
    if (record_history) {
        m_navHistory.Visit(kWorkspaceHistoryToken);
    }
}

void WorkspaceView::openWorkspace() {
    navigateToWorkspace(/*record_history=*/true);
}

void WorkspaceView::navigateToTarget(
    EngineSession* session,
    keel::StringRef root_name,
    keel::ArrayRef<InspectStep> path,
    bool record_history
) {
    if (root_name.empty()) {
        navigateToWorkspace(record_history);
        return;
    }

    m_workspaceRootActive = false;
    const bool same_root = (m_doc != nullptr && m_doc->root_name == root_name);
    if (same_root) {
        if (inspectPathsEqual(m_doc->path.as_ref(), path)) {
            m_doc->path_input = formatInspectTargetTitle(m_doc->root_name.as_ref(), m_doc->path.as_ref());
            if (record_history) {
                m_navHistory.Visit(m_doc->path_input.as_ref());
            }
            return;
        }
        m_doc->path.clear();
        m_doc->path.reserve(path.size());
        for (keel::usize s = 0u; s < path.size(); ++s) {
            m_doc->path.push_back(path[s].clone());
        }
        m_doc->resetViewsForTarget();
        m_doc->invalidateInspect();
        m_doc->error_msg.clear();
    } else {
        if (m_doc != nullptr) {
            // Keep previous document alive until after the current frame's EndFrame finishes rendering
            // any nodes referencing `m_doc->matrix_view` or `m_doc->struct_view`.
            m_retiredDocs.push_back(keel::move(m_doc));
        }
        keel::Arc<InspectorDocument> doc = keel::make_arc<InspectorDocument>();
        doc->root_name = keel::String::from(root_name);
        doc->path.reserve(path.size());
        for (keel::usize s = 0u; s < path.size(); ++s) {
            doc->path.push_back(path[s].clone());
        }
        doc->matrix_view.setCopySettings(m_copySettings);
        doc->matrix_view.setStatsSettings(m_statsSettings);
        doc->matrix_view.setColumnWidthSettings(m_colWidthSettings);
        m_doc = keel::move(doc);
    }

    m_doc->path_input = formatInspectTargetTitle(m_doc->root_name.as_ref(), m_doc->path.as_ref());
    if (record_history) {
        m_navHistory.Visit(m_doc->path_input.as_ref());
    }
    if (session != nullptr) {
        requestDocumentInspect(*session, *m_doc);
    }
}

void WorkspaceView::openVariable(keel::StringRef root_name, keel::ArrayRef<InspectStep> path) {
    if (root_name.empty()) {
        openWorkspace();
        return;
    }
    if (m_doc != nullptr && m_doc->root_name == root_name && m_doc->path.empty() && path.empty()) {
        return;
    }
    navigateToTarget(nullptr, root_name, path, /*record_history=*/true);
}

void WorkspaceView::closeVariable(keel::StringRef root_name) noexcept {
    if (m_doc != nullptr && m_doc->root_name == root_name) {
        clear();
    }
}

void WorkspaceView::clear() noexcept {
    m_workspaceRootActive = false;
    m_workspacePathInput.clear();
    if (m_doc != nullptr) {
        m_retiredDocs.push_back(keel::move(m_doc));
    }
}

bool WorkspaceView::goBack(EngineSession& session) {
    if (m_doc == nullptr || m_doc->path.empty()) {
        return false;
    }
    keel::Array<InspectStep> parent_path;
    const keel::usize n = m_doc->path.size() - 1u;
    parent_path.reserve(n);
    for (keel::usize i = 0u; i < n; ++i) {
        parent_path.push_back(m_doc->path[i].clone());
    }
    const keel::String root_copy = m_doc->root_name.clone();
    navigateToTarget(&session, root_copy.as_ref(), parent_path.as_ref(), /*record_history=*/true);
    return true;
}

keel::String WorkspaceView::buildWindowTitle() const {
    if (isWorkspaceRoot()) {
        return keel::String::from("NumKit Workspace");
    }
    if (m_doc == nullptr || m_doc->root_name.empty()) {
        return keel::String::from("NumKit Workspace");
    }
    const keel::String target = formatInspectDisplayTitle(m_doc->root_name.as_ref(), m_doc->path.as_ref());
    return keel::format("NumKit — Workspace ({})", target);
}

void WorkspaceView::computeDesiredChildStats(
    const InspectorDocument& doc,
    InspectStatsTarget& out_target,
    VarStatsScope& out_scope
) const noexcept {
    const VarStatsScope list_scope = requiredVarTableStatsScope(m_listColsMask, doc.struct_view.sortKey());
    if (list_scope == VarStatsScope::None) {
        out_target = InspectStatsTarget::None;
        out_scope = VarStatsScope::None;
        return;
    }
    if (!doc.has_data) {
        // Initial open before node kind is known: request cell stats too only if user is in List mode,
        // so opening a CellArray in Grid mode never computes unused child statistics.
        out_target = (m_cellViewMode == InspectorCellViewMode::List)
            ? InspectStatsTarget::StructAndCell
            : InspectStatsTarget::StructOnly;
        out_scope = list_scope;
        return;
    }
    if (doc.inspect_data.node_kind == InspectNodeKind::StructScalar) {
        out_target = InspectStatsTarget::StructOnly;
        out_scope = list_scope;
        return;
    }
    if (doc.inspect_data.node_kind == InspectNodeKind::CellArray &&
        m_cellViewMode == InspectorCellViewMode::List) {
        out_target = InspectStatsTarget::StructAndCell;
        out_scope = list_scope;
        return;
    }
    if (doc.inspect_data.node_kind == InspectNodeKind::Table &&
        m_tableViewMode == InspectorTableViewMode::Columns) {
        out_target = InspectStatsTarget::TableOnly;
        out_scope = list_scope;
        return;
    }
    out_target = InspectStatsTarget::None;
    out_scope = VarStatsScope::None;
}

void WorkspaceView::requestDocumentInspect(EngineSession& session, InspectorDocument& doc) {
    if (!session.isConnected() || doc.inspect_pending) {
        return;
    }

    doc.inspect_pending = true;
    const keel::u64 req_gen = session.workspaceGeneration();
    const keel::usize req_depth = doc.path.size();
    keel::String req_key = formatInspectTargetTitle(doc.root_name.as_ref(), doc.path.as_ref());

    InspectStatsTarget req_stats_target = InspectStatsTarget::None;
    VarStatsScope req_stats_scope = VarStatsScope::None;
    computeDesiredChildStats(doc, req_stats_target, req_stats_scope);

    InspectPathRequest req;
    req.root_name = doc.root_name.clone();
    req.path.reserve(doc.path.size());
    for (keel::usize i = 0u; i < doc.path.size(); ++i) {
        req.path.push_back(doc.path[i].clone());
    }
    req.page = 0u;
    req.stats_target = req_stats_target;
    req.stats_scope = req_stats_scope;

    keel::Arc<bool> alive = doc.alive;
    InspectorDocument* doc_ptr = &doc;
    const keel::u32 req_id = session.requestInspect(
        req,
        [alive, doc_ptr, req_gen, req_depth, req_stats_target, req_stats_scope, req_key = keel::move(req_key)](
            keel::u32,
            bool ok,
            InspectPathResponse ir,
            keel::StringRef err
        ) {
            if (!*alive) return;
            doc_ptr->inspect_pending = false;
            const keel::String cur_key = formatInspectTargetTitle(
                doc_ptr->root_name.as_ref(),
                doc_ptr->path.as_ref()
            );
            if (cur_key != req_key) {
                return;
            }
            doc_ptr->synced_generation = req_gen;
            if (ok) {
                updateDepthCacheFromResponse(*doc_ptr, req_depth, req_key.as_ref(), req_gen, ir);
                const bool computed_for_kind =
                    (req_stats_scope != VarStatsScope::None) &&
                    ((ir.node_kind == InspectNodeKind::StructScalar &&
                      (req_stats_target == InspectStatsTarget::StructOnly ||
                       req_stats_target == InspectStatsTarget::StructAndCell)) ||
                     (ir.node_kind == InspectNodeKind::CellArray &&
                      req_stats_target == InspectStatsTarget::StructAndCell) ||
                     (ir.node_kind == InspectNodeKind::Table &&
                      req_stats_target == InspectStatsTarget::TableOnly));
                doc_ptr->synced_child_stats_scope = computed_for_kind ? req_stats_scope : VarStatsScope::None;
                doc_ptr->inspect_data = keel::move(ir);
                doc_ptr->has_data = true;
                doc_ptr->error_msg.clear();
            } else {
                doc_ptr->error_msg = keel::String::from(err);
            }
        }
    );
    if (req_id == 0u) {
        doc.inspect_pending = false;
    }
}

void WorkspaceView::prefetchMissingAncestors(EngineSession& session, InspectorDocument& doc) {
    if (!session.isConnected() || doc.path.empty()) {
        return;
    }

    const keel::u64 ws_gen = session.workspaceGeneration();
    for (keel::usize depth = 0u; depth < doc.path.size(); ++depth) {
        const keel::ArrayRef<InspectStep> prefix_steps(doc.path.data(), depth);
        keel::String prefix_key = formatInspectTargetTitle(doc.root_name.as_ref(), prefix_steps);

        if (depth < doc.depth_cache.size() &&
            doc.depth_cache[depth].prefix_key == prefix_key &&
            doc.depth_cache[depth].synced_generation == ws_gen) {
            continue;
        }

        bool already_pending = false;
        for (keel::usize p = 0u; p < doc.pending_ancestor_keys.size(); ++p) {
            if (doc.pending_ancestor_keys[p] == prefix_key) {
                already_pending = true;
                break;
            }
        }
        if (already_pending) {
            continue;
        }

        doc.pending_ancestor_keys.push_back(prefix_key.clone());

        InspectPathRequest req;
        req.root_name = doc.root_name.clone();
        req.path.reserve(depth);
        for (keel::usize i = 0u; i < depth; ++i) {
            req.path.push_back(doc.path[i].clone());
        }
        req.page = 0u;

        keel::Arc<bool> alive = doc.alive;
        InspectorDocument* doc_ptr = &doc;
        keel::String root_copy = doc.root_name.clone();
        const keel::u32 req_id = session.requestInspect(
            req,
            [alive, doc_ptr, ws_gen, depth,
             root_copy = keel::move(root_copy),
             prefix_key = keel::move(prefix_key)](
                keel::u32,
                bool ok,
                InspectPathResponse ir,
                keel::StringRef
            ) {
                if (!*alive) return;
                for (keel::usize k = 0u; k < doc_ptr->pending_ancestor_keys.size(); ++k) {
                    if (doc_ptr->pending_ancestor_keys[k] == prefix_key) {
                        doc_ptr->pending_ancestor_keys.swap_remove(k);
                        break;
                    }
                }
                if (ok && doc_ptr->root_name == root_copy) {
                    updateDepthCacheFromResponse(*doc_ptr, depth, prefix_key.as_ref(), ws_gen, ir);
                }
            }
        );
        if (req_id == 0u && !doc.pending_ancestor_keys.empty()) {
            doc.pending_ancestor_keys.pop_back();
        }
    }
}

void WorkspaceView::populatePathCompletions(
    EngineSession& session,
    guikit::Context& ui,
    const InspectorDocument* doc,
    keel::StringRef query,
    keel::Array<guikit::AddressBarEntry>& out
) {
    const keel::StringRef trimmed = trimAsciiInsp(query);
    constexpr keel::usize kMaxCompletions = 32u;

    // Locate the last hierarchy delimiter (`.`, `(`, `{`) to decide root vs nested completion.
    keel::usize last_delim = keel::StringRef::npos;
    for (keel::usize i = trimmed.size(); i > 0u; --i) {
        const char ch = trimmed[i - 1u];
        if (ch == '.' || ch == '(' || ch == '{') {
            last_delim = i - 1u;
            break;
        }
    }

    if (last_delim == keel::StringRef::npos) {
        const auto ws_vars = session.workspace();
        auto pushVar = [&](const WorkspaceVarEntry& v) {
            if (out.size() >= kMaxCompletions) {
                return;
            }
            keel::String tab_val = v.name.clone();
            if (v.kind == VarKind::Struct) {
                tab_val.push_back(v.numel <= 1u ? '.' : '(');
            } else if (v.kind == VarKind::Cell) {
                tab_val.push_back('{');
            } else if (v.kind == VarKind::Object &&
                       (v.class_name == "table" || v.class_name == "timetable")) {
                tab_val.push_back('.');
            }
            out.push_back(guikit::AddressBarEntry{
                .text = v.name.clone(),
                .value = v.name.clone(),
                .tabValue = keel::move(tab_val),
                .suffix = formatEntryMetaSuffix(v, ui.GetArena())
            });
        };

        for (keel::usize i = 0u; i < ws_vars.size() && out.size() < kMaxCompletions; ++i) {
            if (trimmed.empty() || asciiStartsWithIgnoreCaseInsp(ws_vars[i].name.as_ref(), trimmed)) {
                pushVar(ws_vars[i]);
            }
        }
        if (!trimmed.empty()) {
            for (keel::usize i = 0u; i < ws_vars.size() && out.size() < kMaxCompletions; ++i) {
                const keel::StringRef nm = ws_vars[i].name.as_ref();
                if (!asciiStartsWithIgnoreCaseInsp(nm, trimmed) && asciiContainsIgnoreCaseInsp(nm, trimmed)) {
                    pushVar(ws_vars[i]);
                }
            }
        }
        if (!trimmed.empty() && out.size() < kMaxCompletions) {
            const keel::ArrayRef<keel::String> recent = m_navHistory.Recent();
            for (keel::usize i = 0u; i < recent.size() && out.size() < kMaxCompletions; ++i) {
                if (recent[i].as_ref() == kWorkspaceHistoryToken ||
                    !asciiContainsIgnoreCaseInsp(recent[i].as_ref(), trimmed)) {
                    continue;
                }
                bool dup = false;
                for (keel::usize j = 0u; j < out.size(); ++j) {
                    if (out[j].value == recent[i]) {
                        dup = true;
                        break;
                    }
                }
                if (!dup) {
                    out.push_back(guikit::AddressBarEntry{
                        .text = recent[i].clone(),
                        .value = recent[i].clone(),
                        .suffix = keel::String::from("Recent")
                    });
                }
            }
        }
        return;
    }

    const keel::StringRef base_expr = trimmed.substr(0u, last_delim);
    const keel::StringRef tail = trimmed.substr(last_delim);
    keel::String base_root;
    keel::Array<InspectStep> base_path;
    if (!parseInspectExpressionPath(base_expr, base_root, base_path)) {
        return;
    }

    const keel::u64 ws_gen = session.workspaceGeneration();
    const keel::String base_key = formatInspectTargetTitle(base_root.as_ref(), base_path.as_ref());

    const InspectorDepthCache* found_slot = nullptr;
    if (doc != nullptr && doc->root_name == base_root) {
        const keel::usize d = base_path.size();
        if (d < doc->depth_cache.size() &&
            doc->depth_cache[d].prefix_key == base_key &&
            doc->depth_cache[d].synced_generation == ws_gen) {
            found_slot = &doc->depth_cache[d];
        }
    }
    if (found_slot == nullptr) {
        for (keel::usize i = 0u; i < m_completeCache.size(); ++i) {
            if (m_completeCache[i].prefix_key == base_key &&
                m_completeCache[i].synced_generation == ws_gen) {
                found_slot = &m_completeCache[i];
                break;
            }
        }
    }

    if (found_slot == nullptr) {
        if (!session.isConnected()) {
            return;
        }
        for (keel::usize p = 0u; p < m_pendingCompleteKeys.size(); ++p) {
            if (m_pendingCompleteKeys[p] == base_key) {
                return;
            }
        }
        m_pendingCompleteKeys.push_back(base_key.clone());

        InspectPathRequest req;
        req.root_name = base_root.clone();
        req.path.reserve(base_path.size());
        for (keel::usize i = 0u; i < base_path.size(); ++i) {
            req.path.push_back(base_path[i].clone());
        }
        req.page = 0u;

        keel::Arc<bool> alive = m_alive;
        WorkspaceView* self = this;
        keel::String key_copy = base_key.clone();
        const keel::u32 req_id = session.requestInspect(
            req,
            [alive, self, ws_gen, key_copy = keel::move(key_copy)](
                keel::u32,
                bool ok,
                InspectPathResponse ir,
                keel::StringRef
            ) {
                if (!*alive) return;
                for (keel::usize k = 0u; k < self->m_pendingCompleteKeys.size(); ++k) {
                    if (self->m_pendingCompleteKeys[k] == key_copy) {
                        self->m_pendingCompleteKeys.swap_remove(k);
                        break;
                    }
                }
                if (!ok) {
                    return;
                }
                InspectorDepthCache* target_slot = nullptr;
                for (keel::usize i = 0u; i < self->m_completeCache.size(); ++i) {
                    if (self->m_completeCache[i].prefix_key == key_copy) {
                        target_slot = &self->m_completeCache[i];
                        break;
                    }
                }
                if (target_slot == nullptr) {
                    if (self->m_completeCache.size() >= 16u) {
                        for (keel::usize i = 1u; i < self->m_completeCache.size(); ++i) {
                            self->m_completeCache[i - 1u] = keel::move(self->m_completeCache[i]);
                        }
                        self->m_completeCache.pop_back();
                    }
                    self->m_completeCache.push_back(InspectorDepthCache{});
                    target_slot = &self->m_completeCache.back();
                }
                fillDepthCacheSlot(*target_slot, key_copy.as_ref(), ws_gen, ir);
                ++self->m_completeRevision;
            }
        );
        if (req_id == 0u && !m_pendingCompleteKeys.empty()) {
            m_pendingCompleteKeys.pop_back();
        }
        return;
    }

    auto pushChild = [&](const InspectorChildOption& opt) {
        if (out.size() >= kMaxCompletions) {
            return;
        }
        keel::String full = keel::format("{}{}", base_key, opt.label);
        keel::String tab_val = full.clone();
        const keel::StringRef sfx = opt.suffix.as_ref();
        if (sfx.ends_with("struct")) {
            tab_val.push_back(sfx.starts_with("1x1 ") ? '.' : '(');
        } else if (sfx.ends_with("cell")) {
            tab_val.push_back('{');
        } else if (sfx.ends_with("table")) {
            tab_val.push_back('.');
        }
        out.push_back(guikit::AddressBarEntry{
            .text = full.clone(),
            .value = keel::move(full),
            .tabValue = keel::move(tab_val),
            .suffix = opt.suffix.clone()
        });
    };

    const keel::ArrayRef<InspectorChildOption> kids = found_slot->children.as_ref();
    for (keel::usize i = 0u; i < kids.size() && out.size() < kMaxCompletions; ++i) {
        if (asciiStartsWithIgnoreCaseInsp(kids[i].label.as_ref(), tail)) {
            pushChild(kids[i]);
        }
    }
    if (tail.size() > 1u) {
        const keel::StringRef sub_tail = tail.substr(1u);
        for (keel::usize i = 0u; i < kids.size() && out.size() < kMaxCompletions; ++i) {
            const keel::StringRef lbl = kids[i].label.as_ref();
            if (!lbl.empty() && lbl[0u] == tail[0u] &&
                !asciiStartsWithIgnoreCaseInsp(lbl, tail) &&
                asciiContainsIgnoreCaseInsp(lbl.substr(1u), sub_tail)) {
                pushChild(kids[i]);
            }
        }
    }
}

void WorkspaceView::render(
    guikit::Context& ui,
    EngineSession& session,
    const WorkspaceViewOptions& opts
) {
    // Previous frame's EndFrame has completed, so any retired InspectorDocument instances can now be freed safely.
    m_retiredDocs.clear();

    const auto ws_vars = session.workspace();
    if (m_doc == nullptr && !m_workspaceRootActive) {
        // Standalone inspector launched without `--var`: open the Workspace overview page.
        openWorkspace();
    }

    // Pre-frame sync, Escape breadcrumb step-back, and matrix stats preparation so all bars stay consistent.
    if (m_doc != nullptr) {
        InspectorDocument& doc = *m_doc;
        const keel::u64 ws_gen = session.workspaceGeneration();
        if (!doc.has_data || doc.synced_generation != ws_gen) {
            requestDocumentInspect(session, doc);
        }
        if (!doc.path.empty()) {
            prefetchMissingAncestors(session, doc);
        }

        if (!doc.path.empty() &&
            !doc.matrix_view.isEditingCell() &&
            !ui.WantsTextInput() &&
            !ui.GetOpenPopupId().IsValid() &&
            !ui.HasOpenTransientOverlay() &&
            ui.ConsumeKey(guikit::Key::Escape)) {
            keel::discard(goBack(session));
        }

        const bool uses_table_grid_pre = doc.has_data &&
            doc.error_msg.empty() &&
            doc.inspect_data.node_kind == InspectNodeKind::Table &&
            m_tableViewMode == InspectorTableViewMode::Data;
        const bool uses_matrix_view_pre = doc.has_data &&
            doc.error_msg.empty() &&
            (doc.inspect_data.node_kind == InspectNodeKind::MatrixOrScalar ||
             uses_table_grid_pre ||
             (doc.inspect_data.node_kind == InspectNodeKind::CellArray &&
              m_cellViewMode == InspectorArrayViewMode::Grid) ||
             (doc.inspect_data.node_kind == InspectNodeKind::StructArray &&
              m_structViewMode == InspectorArrayViewMode::Grid));
        if (uses_table_grid_pre) {
            doc.matrix_view.setTableMeta(doc.inspect_data);
        } else {
            doc.matrix_view.clearTableMeta();
        }
        if (uses_matrix_view_pre) {
            doc.matrix_view.prepareFrame(
                session,
                doc.root_name.as_ref(),
                doc.path.as_ref(),
                doc.inspect_data.self_meta
            );
        }
    }

    const guikit::ThemePalette& pal = ui.GetTheme().palette;
    const keel::String target_title = (m_doc != nullptr && !m_doc->root_name.empty())
        ? formatInspectTargetTitle(m_doc->root_name.as_ref(), m_doc->path.as_ref())
        : keel::String{};

    const bool is_matrix_doc = (m_doc != nullptr) &&
        m_doc->has_data &&
        m_doc->error_msg.empty() &&
        m_doc->inspect_data.node_kind == InspectNodeKind::MatrixOrScalar;

    keel::String pending_nav_root{};
    keel::Array<InspectStep> pending_nav_path{};
    bool has_pending_nav = false;
    bool pending_nav_record_history = true;

    auto scheduleNav = [&](keel::StringRef root, keel::ArrayRef<InspectStep> path, bool record_hist) {
        pending_nav_root = keel::String::from(root);
        pending_nav_path.clear();
        pending_nav_path.reserve(path.size());
        for (keel::usize i = 0u; i < path.size(); ++i) {
            pending_nav_path.push_back(path[i].clone());
        }
        has_pending_nav = true;
        pending_nav_record_history = record_hist;
    };
    auto scheduleWorkspaceNav = [&](bool record_hist) {
        scheduleNav({}, {}, record_hist);
    };

    auto renderDisconnectedIndicator = [&ui](keel::FunctionRef<void()> on_restart) {
        guikit::Tag(ui, "Engine disconnected", {
            .size = guikit::UiSize::Sm,
            .variant = guikit::UiVariant::Danger
        });
        if (on_restart) {
            if (guikit::Button(ui, {
                .text = "Restart Engine",
                .icon = guikit::Icon::Refresh(),
                .tooltip = "Restart the NumKit engine process",
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Soft,
                .variant = guikit::UiVariant::Primary
            })) {
                on_restart();
            }
        }
    };

    if (auto shell = guikit::Card(ui, {
        .gap = 0.0f,
        .padding = guikit::Padding::All(0.0f),
        .width = opts.width,
        .height = opts.height,
        .border = opts.border,
        .surface = guikit::SurfaceRole::Window,
        .clipChildren = true
    })) {
        // ── 1. Top Window Title Bar (identical in embedded modal & standalone CSD window) ─
        if (opts.show_title_bar) {
            auto popout_fn = [&]() {
                if (opts.on_popout) {
                    opts.on_popout();
                }
            };
            auto toggle_fs_fn = [&]() {
                if (opts.on_toggle_fullscreen) {
                    opts.on_toggle_fullscreen();
                }
            };
            auto close_fn = [&]() {
                if (opts.on_close) {
                    opts.on_close();
                }
            };
            renderIdeSurfaceHeaderBar(ui, IdeSurfaceHeaderOptions{
                .title = "Workspace",
                .icon = guikit::Icon::Table(),
                .bind_to_window = opts.bind_to_window,
                .show_popout_button = opts.show_popout_button && (m_doc != nullptr || isWorkspaceRoot()),
                .popout_disabled = !session.isConnected(),
                .popout_tooltip = "Open Workspace in separate window",
                .show_fullscreen_button = opts.show_fullscreen_button,
                .is_fullscreen = opts.is_fullscreen,
                .show_close_button = opts.show_close_button,
                .on_popout = popout_fn,
                .on_toggle_fullscreen = toggle_fs_fn,
                .on_close = close_fn
            });
        }

        if (m_doc == nullptr && !m_workspaceRootActive) {
            if (!session.isConnected()) {
                if (auto disc_bar = guikit::Box(ui, {
                    .direction = guikit::FlexDirection::Row,
                    .gap = 6.0f,
                    .padding = guikit::Padding::Symmetric(10.0f, 4.0f),
                    .align = guikit::Alignment::Center,
                    .width = guikit::SizeMode::Stretch,
                    .height = guikit::SizeMode::Fit,
                    .background = guikit::StateColor{pal.surface}
                })) {
                    guikit::Spacer(ui);
                    renderDisconnectedIndicator(opts.on_restart_engine);
                }
                guikit::Separator(ui);
            }
            if (auto empty = guikit::Box(ui, {
                .direction = guikit::FlexDirection::Column,
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Stretch,
                .background = guikit::StateColor{pal.surface}
            })) {
                keel::discard(guikit::EmptyState(
                    ui,
                    session.isConnected() ? "No variable selected" : "Engine disconnected"
                ));
            }
            return;
        }

        const bool on_ws_root = isWorkspaceRoot();

        // ── 2. Unified Workspace AddressBar (single source of truth for variable & path navigation) ─
        if (auto nav_bar = guikit::Box(ui, {
            .direction = guikit::FlexDirection::Row,
            .gap = 4.0f,
            .padding = guikit::Padding::Symmetric(10.0f, 4.0f),
            .align = guikit::Alignment::Center,
            .width = guikit::SizeMode::Stretch,
            .height = guikit::SizeMode::Fit,
            .background = guikit::StateColor{pal.surface}
        })) {
            if (guikit::Button(ui, {
                .icon = guikit::Icon::ArrowLeft(),
                .square = true,
                .tooltip = "Back",
                .disabled = !m_navHistory.CanGoBack(),
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Ghost
            })) {
                const keel::StringRef back_expr = m_navHistory.GoBack();
                if (back_expr == kWorkspaceHistoryToken) {
                    scheduleWorkspaceNav(false);
                } else {
                    keel::String parsed_root;
                    keel::Array<InspectStep> parsed_path;
                    if (!back_expr.empty() && parseInspectExpressionPath(back_expr, parsed_root, parsed_path)) {
                        scheduleNav(parsed_root.as_ref(), parsed_path.as_ref(), false);
                    }
                }
            }

            if (guikit::Button(ui, {
                .icon = guikit::Icon::ArrowRight(),
                .square = true,
                .tooltip = "Forward",
                .disabled = !m_navHistory.CanGoForward(),
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Ghost
            })) {
                const keel::StringRef fwd_expr = m_navHistory.GoForward();
                if (fwd_expr == kWorkspaceHistoryToken) {
                    scheduleWorkspaceNav(false);
                } else {
                    keel::String parsed_root;
                    keel::Array<InspectStep> parsed_path;
                    if (!fwd_expr.empty() && parseInspectExpressionPath(fwd_expr, parsed_root, parsed_path)) {
                        scheduleNav(parsed_root.as_ref(), parsed_path.as_ref(), false);
                    }
                }
            }

            const bool can_step_up = !on_ws_root && m_doc != nullptr &&
                (!m_doc->path.empty() || opts.show_var_switcher);
            if (guikit::Button(ui, {
                .icon = guikit::Icon::ArrowUp(),
                .square = true,
                .tooltip = "Parent level",
                .disabled = !can_step_up,
                .size = guikit::UiSize::Sm,
                .style = guikit::ButtonStyle::Ghost
            })) {
                if (m_doc != nullptr && !m_doc->path.empty()) {
                    const keel::usize parent_len = m_doc->path.size() - 1u;
                    scheduleNav(
                        m_doc->root_name.as_ref(),
                        keel::ArrayRef<InspectStep>(m_doc->path.data(), parent_len),
                        true
                    );
                } else {
                    scheduleWorkspaceNav(true);
                }
            }

            // Build segment views: `Workspace >` on root page, or `[Workspace >] root > step_1 > ... > step_k`
            const keel::usize seg_offset = (on_ws_root || opts.show_var_switcher) ? 1u : 0u;
            const keel::usize path_seg_count = (m_doc != nullptr) ? (1u + m_doc->path.size()) : 0u;
            keel::Array<keel::String> path_labels;
            keel::Array<keel::String> path_prefix_keys;
            if (m_doc != nullptr) {
                InspectorDocument& doc = *m_doc;
                path_labels.reserve(path_seg_count);
                path_prefix_keys.reserve(path_seg_count);

                const bool is_h5_root = isHdf5InspectRoot(doc.root_name.as_ref());
                const keel::StringRef h5_file = is_h5_root ? extractHdf5FilePath(doc.root_name.as_ref()) : keel::StringRef{};
                const keel::StringRef h5_base = is_h5_root ? keel::path_basename(h5_file) : keel::StringRef{};
                path_labels.push_back(
                    (is_h5_root && !h5_base.empty()) ? keel::String::from(h5_base) : doc.root_name.clone()
                );
                path_prefix_keys.push_back(doc.root_name.clone());
                for (keel::usize i = 0u; i < doc.path.size(); ++i) {
                    path_labels.push_back(formatSegmentLabel(doc.path[i]));
                    path_prefix_keys.push_back(formatInspectTargetTitle(
                        doc.root_name.as_ref(),
                        keel::ArrayRef<InspectStep>(doc.path.data(), i + 1u)
                    ));
                }
            }

            keel::Array<guikit::AddressBarSegment> seg_views;
            seg_views.reserve(seg_offset + path_seg_count);
            if (seg_offset > 0u) {
                seg_views.push_back(guikit::AddressBarSegment{
                    .text = "Workspace",
                    .tooltip = on_ws_root ? "Workspace overview" : "Open Workspace overview"
                });
            }
            for (keel::usize i = 0u; i < path_seg_count; ++i) {
                keel::StringRef seg_tip{};
                if (i == 0u && m_doc != nullptr && isHdf5InspectRoot(m_doc->root_name.as_ref())) {
                    seg_tip = extractHdf5FilePath(m_doc->root_name.as_ref());
                }
                seg_views.push_back(guikit::AddressBarSegment{
                    .text = path_labels[i].as_ref(),
                    .tooltip = seg_tip
                });
            }

            const bool last_has_children = on_ws_root
                ? !ws_vars.empty()
                : (m_doc != nullptr &&
                   path_seg_count > 0u &&
                   findMatchingDepthCache(*m_doc, path_seg_count - 1u, path_prefix_keys[path_seg_count - 1u].as_ref()) != nullptr);

            const keel::ArrayRef<keel::String> recent_paths = m_navHistory.Recent();
            keel::Array<guikit::AddressBarHistoryItem> hist_views;
            hist_views.reserve(recent_paths.size());
            for (keel::usize i = 0u; i < recent_paths.size(); ++i) {
                const keel::StringRef entry = recent_paths[i].as_ref();
                hist_views.push_back(guikit::AddressBarHistoryItem{
                    .text = (entry == kWorkspaceHistoryToken) ? keel::StringRef("Workspace") : entry
                });
            }

            keel::String& addr_input = on_ws_root ? m_workspacePathInput : m_doc->path_input;
            const InspectorDocument* doc_ptr = m_doc.get();

            const guikit::AddressBarResult bar = guikit::AddressBar(
                ui,
                addr_input,
                seg_views.as_ref(),
                hist_views.as_ref(),
                guikit::AddressBarCallbacks{
                    .onChildren = [doc_ptr, &path_prefix_keys, ws_vars, seg_offset, &ui](
                        keel::usize seg_idx,
                        keel::Array<guikit::AddressBarEntry>& out
                    ) {
                        if (seg_offset > 0u && seg_idx == 0u) {
                            out.reserve(ws_vars.size() + 1u);
                            bool found_current = false;
                            for (keel::usize i = 0u; i < ws_vars.size(); ++i) {
                                const WorkspaceVarEntry& v = ws_vars[i];
                                const bool is_cur = (doc_ptr != nullptr && v.name == doc_ptr->root_name);
                                if (is_cur) {
                                    found_current = true;
                                }
                                out.push_back(guikit::AddressBarEntry{
                                    .text = v.name.clone(),
                                    .value = v.name.clone(),
                                    .suffix = formatEntryMetaSuffix(v, ui.GetArena()),
                                    .active = is_cur
                                });
                            }
                            if (doc_ptr != nullptr && !found_current && !doc_ptr->root_name.empty()) {
                                out.push_back(guikit::AddressBarEntry{
                                    .text = doc_ptr->root_name.clone(),
                                    .value = doc_ptr->root_name.clone(),
                                    .active = true
                                });
                            }
                            return;
                        }
                        if (doc_ptr == nullptr) {
                            return;
                        }

                        const keel::usize depth = seg_idx - seg_offset;
                        if (depth >= path_prefix_keys.size()) {
                            return;
                        }
                        const InspectorDepthCache* slot = findMatchingDepthCache(
                            *doc_ptr,
                            depth,
                            path_prefix_keys[depth].as_ref()
                        );
                        if (slot == nullptr) {
                            return;
                        }
                        const InspectStep* active_next = (depth < doc_ptr->path.size())
                            ? &doc_ptr->path[depth]
                            : nullptr;
                        out.reserve(slot->children.size());
                        for (keel::usize i = 0u; i < slot->children.size(); ++i) {
                            const InspectorChildOption& opt = slot->children[i];
                            out.push_back(guikit::AddressBarEntry{
                                .text = opt.label.clone(),
                                .value = encodeInspectPath(keel::ArrayRef<InspectStep>(&opt.step, 1u)),
                                .suffix = opt.suffix.clone(),
                                .active = (active_next != nullptr) && inspectStepsEqual(opt.step, *active_next)
                            });
                        }
                    },
                    .onComplete = [this, &session, &ui, doc_ptr](
                        keel::StringRef query,
                        keel::Array<guikit::AddressBarEntry>& out
                    ) {
                        populatePathCompletions(session, ui, doc_ptr, query, out);
                    }
                },
                {
                    .placeholder = "Variable or path (e.g. s.arr(2).mat)...",
                    .editable = true,
                    .showTrailingSeparator = last_has_children,
                    .completionRevision = m_completeRevision,
                    .size = guikit::UiSize::Sm,
                    .width = guikit::SizeMode::Stretch
                }
            );

            if (bar.clickedSegment.has_value()) {
                if (seg_offset > 0u && *bar.clickedSegment == 0u) {
                    if (!on_ws_root) {
                        scheduleWorkspaceNav(true);
                    }
                } else if (m_doc != nullptr && *bar.clickedSegment >= seg_offset) {
                    const keel::usize target_depth = *bar.clickedSegment - seg_offset;
                    if (target_depth < m_doc->path.size()) {
                        scheduleNav(
                            m_doc->root_name.as_ref(),
                            keel::ArrayRef<InspectStep>(m_doc->path.data(), target_depth),
                            true
                        );
                    }
                }
            } else if (bar.childSegment.has_value() && !bar.selectedChildValue.empty()) {
                if (seg_offset > 0u && *bar.childSegment == 0u) {
                    scheduleNav(bar.selectedChildValue, {}, true);
                } else if (m_doc != nullptr && *bar.childSegment >= seg_offset) {
                    const keel::Array<InspectStep> decoded = decodeInspectPath(bar.selectedChildValue);
                    if (!decoded.empty()) {
                        const keel::usize prefix_len = keel::min(*bar.childSegment - seg_offset, m_doc->path.size());
                        keel::Array<InspectStep> next_path;
                        next_path.reserve(prefix_len + 1u);
                        for (keel::usize i = 0u; i < prefix_len; ++i) {
                            next_path.push_back(m_doc->path[i].clone());
                        }
                        next_path.push_back(decoded[0u].clone());
                        scheduleNav(m_doc->root_name.as_ref(), next_path.as_ref(), true);
                    }
                }
            } else if (bar.selectedHistory.has_value() && *bar.selectedHistory < recent_paths.size()) {
                const keel::StringRef chosen = recent_paths[*bar.selectedHistory].as_ref();
                if (chosen == kWorkspaceHistoryToken) {
                    scheduleWorkspaceNav(true);
                } else {
                    keel::String parsed_root;
                    keel::Array<InspectStep> parsed_path;
                    if (parseInspectExpressionPath(chosen, parsed_root, parsed_path)) {
                        scheduleNav(parsed_root.as_ref(), parsed_path.as_ref(), true);
                    }
                }
            } else if (bar.submittedText) {
                const keel::StringRef trimmed_sub = trimAsciiInsp(addr_input.as_ref());
                bool has_exact_var = false;
                for (keel::usize i = 0u; i < ws_vars.size(); ++i) {
                    if (ws_vars[i].name.as_ref() == trimmed_sub) {
                        has_exact_var = true;
                        break;
                    }
                }
                keel::String parsed_root;
                keel::Array<InspectStep> parsed_path;
                if (!has_exact_var && asciiEqualsIgnoreCaseInsp(trimmed_sub, "Workspace")) {
                    addr_input.clear();
                    if (!on_ws_root) {
                        scheduleWorkspaceNav(true);
                    }
                } else if (parseInspectExpressionPath(addr_input.as_ref(), parsed_root, parsed_path)) {
                    scheduleNav(parsed_root.as_ref(), parsed_path.as_ref(), true);
                } else {
                    addr_input = target_title.clone();
                }
            } else if (!bar.isEditing && addr_input != target_title) {
                addr_input = target_title.clone();
            }

            if (!session.isConnected()) {
                renderDisconnectedIndicator(opts.on_restart_engine);
            }

            if (!opts.show_title_bar && opts.show_popout_button) {
                if (guikit::Button(ui, {
                    .icon = guikit::Icon::ExternalLink(),
                    .square = true,
                    .tooltip = "Open Workspace in separate window",
                    .disabled = !session.isConnected(),
                    .size = guikit::UiSize::Sm,
                    .style = guikit::ButtonStyle::Ghost
                })) {
                    if (opts.on_popout) {
                        opts.on_popout();
                    }
                }
            }
        }

        guikit::Separator(ui);

        if (on_ws_root) {
            const guikit::Border tb_border = guikit::Border{.width = 1.0f, .radius = 0.0f};
            if (auto tb = guikit::Toolbar(ui, {
                .style = guikit::ToolbarStyle::Header,
                .overflow = guikit::ToolbarOverflow::Clip,
                .gap = 8.0f,
                .padding = guikit::Padding::Symmetric(10.0f, 0.0f),
                .border = tb_border,
                .size = guikit::UiSize::Sm
            })) {
                m_workspaceTable.renderFilterAndActionControls(
                    ui,
                    session,
                    guikit::AxisSize::Fixed(220.0f)
                );
                tb.Separator();
                if (renderVarTableToolbarControls(
                        ui,
                        "Name",
                        m_listColsMask,
                        m_savedListStatsMask,
                        m_workspaceTable.sortKeyRef(),
                        m_workspaceTable.sortAscendingRef(),
                        kDefaultInspectorListColMask
                    )) {
                    m_workspaceTable.resetTableColumnsState();
                }
                tb.Spacer();
            }

            if (auto ws_box = guikit::Box(ui, {
                .direction = guikit::FlexDirection::Column,
                .gap = 0.0f,
                .padding = guikit::Padding::All(0.0f),
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Stretch,
                .background = guikit::StateColor{pal.surface}
            })) {
                auto inspect_var_fn = [&scheduleNav](keel::StringRef var_name) {
                    scheduleNav(var_name, {}, true);
                };
                auto open_var_win_fn = [&opts](keel::StringRef var_name) {
                    if (opts.on_open_var_in_window) {
                        opts.on_open_var_in_window(var_name);
                    }
                };
                WorkspaceTableWidget::InspectCallback open_win_cb{};
                if (opts.on_open_var_in_window) {
                    open_win_cb = WorkspaceTableWidget::InspectCallback(open_var_win_fn);
                }
                if (m_workspaceTable.renderTable(
                        ui,
                        session,
                        m_listColsMask,
                        kDefaultInspectorListColMask,
                        /*inspector_layout=*/true,
                        WorkspaceTableWidget::InspectCallback(inspect_var_fn),
                        {},
                        open_win_cb
                    )) {
                    m_savedListStatsMask = 0u;
                }
                m_workspaceTable.renderStatusBar(ui, session, opts.window_metrics_text);
            }
        } else {
        InspectorDocument& doc = *m_doc;

        // ── 2b. Unified Inspector Toolbar (always shown for every loaded variable type) ─
        const bool has_toolbar = doc.has_data && doc.error_msg.empty();
        const bool is_dual_mode_kind = has_toolbar &&
            (doc.inspect_data.node_kind == InspectNodeKind::CellArray ||
             doc.inspect_data.node_kind == InspectNodeKind::StructArray ||
             doc.inspect_data.node_kind == InspectNodeKind::Table);
        const bool was_grid_mode = has_toolbar &&
            ((doc.inspect_data.node_kind == InspectNodeKind::CellArray &&
              m_cellViewMode == InspectorArrayViewMode::Grid) ||
             (doc.inspect_data.node_kind == InspectNodeKind::StructArray &&
              m_structViewMode == InspectorArrayViewMode::Grid) ||
             (doc.inspect_data.node_kind == InspectNodeKind::Table &&
              m_tableViewMode == InspectorTableViewMode::Data));

        if (has_toolbar) {
            const keel::f32 avail_w = opts.width.IsFixed() ? opts.width.Dp() : ui.GetLogicalViewport().x;
            const bool compact_labels = is_matrix_doc ? (avail_w < 840.0f) : (avail_w < 580.0f);
            const guikit::Border tb_border = guikit::Border{.width = 1.0f, .radius = 0.0f};

            if (auto tb = guikit::Toolbar(ui, {
                .style = guikit::ToolbarStyle::Header,
                .overflow = guikit::ToolbarOverflow::Clip,
                .gap = 8.0f,
                .padding = guikit::Padding::Symmetric(10.0f, 0.0f),
                .border = tb_border,
                .size = guikit::UiSize::Sm
            })) {
                if (doc.inspect_data.node_kind == InspectNodeKind::MatrixOrScalar) {
                    doc.matrix_view.renderToolbarControls(
                        ui,
                        session,
                        doc.root_name.as_ref(),
                        doc.path.as_ref(),
                        doc.inspect_data.self_meta,
                        compact_labels
                    );
                    m_copySettings = doc.matrix_view.copySettings();
                    m_statsSettings = doc.matrix_view.statsSettings();
                    m_colWidthSettings = doc.matrix_view.columnWidthSettings();
                } else if (is_dual_mode_kind) {
                    doc.struct_view.renderToolbarControls(
                        ui,
                        doc.root_name.as_ref(),
                        doc.inspect_data,
                        m_colWidthSettings,
                        m_cellViewMode,
                        m_structViewMode,
                        m_tableViewMode,
                        m_listColsMask,
                        m_savedListStatsMask,
                        compact_labels
                    );
                    const bool is_now_grid_mode =
                        (doc.inspect_data.node_kind == InspectNodeKind::CellArray &&
                         m_cellViewMode == InspectorArrayViewMode::Grid) ||
                        (doc.inspect_data.node_kind == InspectNodeKind::StructArray &&
                         m_structViewMode == InspectorArrayViewMode::Grid) ||
                        (doc.inspect_data.node_kind == InspectNodeKind::Table &&
                         m_tableViewMode == InspectorTableViewMode::Data);
                    if (is_now_grid_mode) {
                        if (doc.inspect_data.node_kind == InspectNodeKind::Table) {
                            doc.matrix_view.setTableMeta(doc.inspect_data);
                        } else {
                            doc.matrix_view.clearTableMeta();
                        }
                        if (!was_grid_mode) {
                            doc.matrix_view.prepareFrame(
                                session,
                                doc.root_name.as_ref(),
                                doc.path.as_ref(),
                                doc.inspect_data.self_meta
                            );
                        }
                        doc.matrix_view.setColumnWidthSettings(m_colWidthSettings);
                        doc.matrix_view.renderToolbarControls(
                            ui,
                            session,
                            doc.root_name.as_ref(),
                            doc.path.as_ref(),
                            doc.inspect_data.self_meta,
                            compact_labels
                        );
                        m_copySettings = doc.matrix_view.copySettings();
                        m_colWidthSettings = doc.matrix_view.columnWidthSettings();
                    } else {
                        doc.matrix_view.clearTableMeta();
                        doc.matrix_view.setColumnWidthSettings(m_colWidthSettings);
                    }
                } else {
                    doc.struct_view.renderToolbarControls(
                        ui,
                        doc.root_name.as_ref(),
                        doc.inspect_data,
                        m_colWidthSettings,
                        m_cellViewMode,
                        m_structViewMode,
                        m_tableViewMode,
                        m_listColsMask,
                        m_savedListStatsMask,
                        compact_labels
                    );
                    doc.matrix_view.setColumnWidthSettings(m_colWidthSettings);
                }
                tb.Spacer();
                if (isHdf5InspectRoot(doc.root_name.as_ref())) {
                    if (guikit::Button(ui, {
                        .text = compact_labels ? "Load" : "Load to Workspace",
                        .icon = guikit::Icon::Download(),
                        .tooltip = "Import this HDF5 node into the Workspace",
                        .disabled = !session.isConnected(),
                        .size = guikit::UiSize::Sm,
                        .style = guikit::ButtonStyle::Soft,
                        .variant = guikit::UiVariant::Primary
                    })) {
                        keel::String dest_var;
                        const keel::String cmd = buildHdf5LoadToWorkspaceCommand(
                            doc.root_name.as_ref(),
                            doc.path.as_ref(),
                            dest_var,
                            doc.inspect_data.self_meta.class_name == "h5group"
                        );
                        if (!cmd.empty()) {
                            keel::discard(session.eval(cmd.as_ref(), false));
                            keel::discard(guikit::ShowToast(ui, {
                                .title = "Loaded to Workspace",
                                .message = ui.Format("Variable '{}' created from HDF5 node", dest_var),
                                .variant = guikit::UiVariant::Success,
                                .duration = 3.0f
                            }));
                            ui.RequestRepaint(2);
                        }
                    }
                }
            }
        }

        const bool uses_table_grid = has_toolbar &&
            doc.inspect_data.node_kind == InspectNodeKind::Table &&
            m_tableViewMode == InspectorTableViewMode::Data;
        const bool uses_array_grid = has_toolbar &&
            ((doc.inspect_data.node_kind == InspectNodeKind::CellArray &&
              m_cellViewMode == InspectorArrayViewMode::Grid) ||
             (doc.inspect_data.node_kind == InspectNodeKind::StructArray &&
              m_structViewMode == InspectorArrayViewMode::Grid));
        const bool uses_matrix_view = has_toolbar && (is_matrix_doc || uses_array_grid || uses_table_grid);
        const bool has_slice = uses_matrix_view &&
            doc.matrix_view.hasSliceControls(doc.inspect_data.self_meta);
        const bool has_stats = is_matrix_doc &&
            doc.matrix_view.hasVisibleStats(doc.inspect_data.self_meta);

        // ── 2c. Dedicated N-D Slice Toolbar (3D+ arrays only) ────────────────
        if (has_slice) {
            if (auto slice_bar = guikit::Box(ui, {
                .direction = guikit::FlexDirection::Row,
                .gap = 8.0f,
                .padding = guikit::Padding::Symmetric(10.0f, 4.0f),
                .align = guikit::Alignment::Center,
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Fit,
                .background = guikit::StateColor{pal.surface}
            })) {
                doc.matrix_view.renderSliceControls(ui, doc.inspect_data.self_meta);
            }

            guikit::Separator(ui);
        }

        // ── 3. Recessed Sunken Info Strip (Live Summary Stats) ───────────────
        if (has_stats) {
            if (auto sunken = guikit::Box(ui, {
                .direction = guikit::FlexDirection::Row,
                .gap = 12.0f,
                .padding = guikit::Padding::Symmetric(10.0f, 4.0f),
                .align = guikit::Alignment::Center,
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Fit,
                .background = guikit::StateColor{pal.background}
            })) {
                doc.matrix_view.renderStatsStripItems(ui, doc.inspect_data.self_meta);
                guikit::Spacer(ui);
            }

            guikit::Separator(ui);
        }

        // ── 4 & 5. Main Content Area (MatrixGridView + StatusBar, or StructInspectorView) ─
        if (!doc.error_msg.empty()) {
            if (auto err_box = guikit::Box(ui, {
                .direction = guikit::FlexDirection::Column,
                .padding = guikit::Padding::All(16.0f),
                .align = guikit::Alignment::Center,
                .justify = guikit::Justify::Center,
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Stretch,
                .background = guikit::StateColor{pal.surface}
            })) {
                guikit::Tag(ui, doc.error_msg.as_ref(), {
                    .size = guikit::UiSize::Sm,
                    .variant = guikit::UiVariant::Danger
                });
            }
            if (auto sb = guikit::StatusBar(ui, {.size = guikit::UiSize::Sm})) {
                sb.Segment({
                    .text = "Error",
                    .dotColor = ui.GetTheme().GetSemanticAccent(guikit::UiVariant::Danger),
                    .priority = 10
                });
                sb.Spacer();
                if (!opts.window_metrics_text.empty()) {
                    sb.Segment({.text = opts.window_metrics_text, .priority = -1});
                }
            }
        } else if (!doc.has_data) {
            if (auto load_box = guikit::Box(ui, {
                .direction = guikit::FlexDirection::Column,
                .width = guikit::SizeMode::Stretch,
                .height = guikit::SizeMode::Stretch,
                .background = guikit::StateColor{pal.surface}
            })) {
                keel::discard(guikit::EmptyState(ui, "Loading variable..."));
            }
            if (auto sb = guikit::StatusBar(ui, {.size = guikit::UiSize::Sm})) {
                sb.Segment({.text = "Loading...", .priority = 10});
                sb.Spacer();
                if (!opts.window_metrics_text.empty()) {
                    sb.Segment({.text = opts.window_metrics_text, .priority = -1});
                }
            }
        } else {
            auto pushDrillStep = [&doc, &scheduleNav](InspectStep step) {
                keel::Array<InspectStep> next_path;
                next_path.reserve(doc.path.size() + 1u);
                for (keel::usize i = 0u; i < doc.path.size(); ++i) {
                    next_path.push_back(doc.path[i].clone());
                }
                next_path.push_back(keel::move(step));
                scheduleNav(doc.root_name.as_ref(), next_path.as_ref(), true);
            };

            if (doc.inspect_data.node_kind == InspectNodeKind::MatrixOrScalar) {
                doc.matrix_view.render(
                    ui,
                    session,
                    doc.root_name.as_ref(),
                    doc.path.as_ref(),
                    doc.inspect_data.self_meta,
                    {},
                    !doc.path.empty() || !opts.can_escape_close,
                    !session.isConnected() || isHdf5InspectRoot(doc.root_name.as_ref()),
                    false,
                    {},
                    opts.window_metrics_text
                );
            } else if (uses_table_grid) {
                MatrixGridView::TableDrillCallbacks td{};
                td.on_drill_column = [&doc, &pushDrillStep](keel::usize col_idx) {
                    if (col_idx < doc.inspect_data.table_columns.size()) {
                        pushDrillStep(InspectStep{
                            StepKind::Field,
                            0u,
                            doc.inspect_data.table_columns[col_idx].name.clone()
                        });
                    }
                };
                td.on_drill_cell = [&doc, &scheduleNav](keel::u64 row_idx, keel::usize col_idx) {
                    if (col_idx >= doc.inspect_data.table_columns.size()) {
                        return;
                    }
                    const TableColumnMeta& tc = doc.inspect_data.table_columns[col_idx];
                    keel::Array<InspectStep> next_path;
                    next_path.reserve(doc.path.size() + 2u);
                    for (keel::usize i = 0u; i < doc.path.size(); ++i) {
                        next_path.push_back(doc.path[i].clone());
                    }
                    next_path.push_back(InspectStep{StepKind::Field, 0u, tc.name.clone()});
                    if (tc.is_cell) {
                        next_path.push_back(InspectStep{StepKind::CellElem, row_idx, {}});
                    }
                    scheduleNav(doc.root_name.as_ref(), next_path.as_ref(), true);
                };
                doc.matrix_view.render(
                    ui,
                    session,
                    doc.root_name.as_ref(),
                    doc.path.as_ref(),
                    doc.inspect_data.self_meta,
                    {},
                    !doc.path.empty() || !opts.can_escape_close,
                    !session.isConnected(),
                    false,
                    keel::move(td),
                    opts.window_metrics_text
                );
            } else if (uses_array_grid) {
                const StepKind drill_kind = (doc.inspect_data.node_kind == InspectNodeKind::CellArray)
                    ? StepKind::CellElem
                    : StepKind::StructElem;
                doc.matrix_view.render(
                    ui,
                    session,
                    doc.root_name.as_ref(),
                    doc.path.as_ref(),
                    doc.inspect_data.self_meta,
                    [&pushDrillStep, drill_kind](keel::u64 lin) {
                        pushDrillStep(InspectStep{drill_kind, lin, {}});
                    },
                    !doc.path.empty() || !opts.can_escape_close,
                    true,
                    false,
                    {},
                    opts.window_metrics_text
                );
            } else {
                if (auto struct_box = guikit::Box(ui, {
                    .direction = guikit::FlexDirection::Column,
                    .gap = 0.0f,
                    .padding = guikit::Padding::All(0.0f),
                    .width = guikit::SizeMode::Stretch,
                    .height = guikit::SizeMode::Stretch,
                    .background = guikit::StateColor{pal.inputBackground}
                })) {
                    doc.struct_view.render(
                        ui,
                        session,
                        doc.root_name.as_ref(),
                        doc.path.as_ref(),
                        doc.inspect_data,
                        m_colWidthSettings,
                        m_listColsMask,
                        pushDrillStep
                    );
                }
                if (auto sb = guikit::StatusBar(ui, {.size = guikit::UiSize::Sm})) {
                    keel::Arena& arena = ui.GetArena();
                    keel::StringRef summary_text;
                    switch (doc.inspect_data.node_kind) {
                        case InspectNodeKind::StructScalar: {
                            const keel::usize nf = doc.inspect_data.children.size();
                            summary_text = ui.Format("{} {}", nf, nf == 1u ? "field" : "fields");
                            break;
                        }
                        case InspectNodeKind::StructArray: {
                            const keel::usize nf = doc.inspect_data.fields.size();
                            const keel::usize ne = (nf > 0u)
                                ? (doc.inspect_data.children.size() / nf)
                                : keel::as<keel::usize>(doc.inspect_data.self_meta.numel);
                            summary_text = ui.Format(
                                "{} {}, {} {}",
                                ne, ne == 1u ? "element" : "elements",
                                nf, nf == 1u ? "field" : "fields"
                            );
                            break;
                        }
                        case InspectNodeKind::CellArray: {
                            const keel::usize ne = doc.inspect_data.children.size();
                            summary_text = ui.Format("{} {}", ne, ne == 1u ? "element" : "elements");
                            break;
                        }
                        case InspectNodeKind::Table: {
                            const keel::usize nc = doc.inspect_data.children.size();
                            summary_text = ui.Format("{} {}", nc, nc == 1u ? "column" : "columns");
                            break;
                        }
                        case InspectNodeKind::MatrixOrScalar:
                        default:
                            summary_text = "Ready";
                            break;
                    }
                    sb.Segment({.text = summary_text, .priority = 10});
                    sb.Separator();
                    sb.Segment({
                        .text = ui.Format("{} {}", formatDims(doc.inspect_data.self_meta.dims, arena), doc.inspect_data.self_meta.class_name),
                        .priority = 5
                    });
                    sb.Separator();
                    sb.Segment({
                        .text = formatBytes(doc.inspect_data.self_meta.bytes, arena),
                        .priority = 4
                    });
                    if (!session.isConnected()) {
                        sb.Separator();
                        sb.Segment({
                            .text = "Disconnected",
                            .dotColor = ui.GetTheme().GetSemanticAccent(guikit::UiVariant::Danger),
                            .priority = 6
                        });
                    }
                    sb.Spacer();
                    if (!opts.window_metrics_text.empty()) {
                        sb.Segment({.text = opts.window_metrics_text, .priority = -1});
                    }
                }
            }
        }
        }
    }

    if (m_doc != nullptr) {
        m_copySettings = m_doc->matrix_view.copySettings();
        m_statsSettings = m_doc->matrix_view.statsSettings();
        m_colWidthSettings = m_doc->matrix_view.columnWidthSettings();

        // On-demand child stats fetch: if the user switched CellArray Grid -> List or checked a
        // statistics column / sort key whose scope exceeds what was fetched, request an updated inspect.
        if (!has_pending_nav &&
            session.isConnected() &&
            m_doc->has_data &&
            m_doc->error_msg.empty() &&
            !m_doc->inspect_pending) {
            InspectStatsTarget want_target = InspectStatsTarget::None;
            VarStatsScope want_scope = VarStatsScope::None;
            computeDesiredChildStats(*m_doc, want_target, want_scope);
            if (want_target != InspectStatsTarget::None &&
                keel::to_underlying(want_scope) > keel::to_underlying(m_doc->synced_child_stats_scope)) {
                requestDocumentInspect(session, *m_doc);
            }
        }
    }
    if (has_pending_nav) {
        navigateToTarget(&session, pending_nav_root.as_ref(), pending_nav_path.as_ref(), pending_nav_record_history);
    }
}

} // namespace numkit::ide
