#include <numkit/ide/views/widgets/inspector_view.hpp>

#include <guikit/actions/button.hpp>
#include <guikit/display/empty_state.hpp>
#include <guikit/display/heading.hpp>
#include <guikit/display/separator.hpp>
#include <guikit/display/tag.hpp>
#include <guikit/display/text.hpp>
#include <guikit/fields/address_bar.hpp>
#include <guikit/inspector/signal_inspector.hpp>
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
    if (a.kind == StepKind::StructElem || a.kind == StepKind::CellElem) {
        return a.index == b.index;
    }
    return a.field_name == b.field_name;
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

[[nodiscard]] keel::String formatSegmentLabel(const InspectStep& step, bool omit_field_dot) {
    switch (step.kind) {
        case StepKind::Field:
            return omit_field_dot
                ? step.field_name.clone()
                : keel::format(".{}", step.field_name);
        case StepKind::ChildNode: {
            keel::StringRef seg = step.field_name.as_ref();
            while (!seg.empty() && seg[0u] == '/') {
                seg = seg.substr(1u);
            }
            return keel::format("/{}", seg);
        }
        case StepKind::Attribute: {
            keel::StringRef seg = step.field_name.as_ref();
            if (!seg.empty() && seg[0u] == '@') {
                seg = seg.substr(1u);
            }
            return keel::format("@{}", seg);
        }
        case StepKind::DecodedView: {
            keel::StringRef seg = step.field_name.as_ref();
            if (!seg.empty() && seg[0u] == '$') {
                seg = seg.substr(1u);
            }
            return keel::format("${}", seg);
        }
        case StepKind::StructElem:
            return keel::format("({})", step.index + 1u);
        case StepKind::CellElem:
            return keel::format("{{{}}}", step.index + 1u);
    }
    return step.field_name.clone();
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

[[nodiscard]] guikit::inspector::InspectStep toGuikitInspectStep(const InspectStep& step) {
    using GkKind = guikit::inspector::InspectStepKind;
    guikit::inspector::InspectStep out{};
    switch (step.kind) {
        case StepKind::Field:
        case StepKind::ChildNode:
        case StepKind::Attribute:
        case StepKind::DecodedView: {
            out.kind = GkKind::Child;
            keel::StringRef nm = step.field_name.as_ref();
            while (!nm.empty() && nm[0] == '/') {
                nm = nm.substr(1u);
            }
            out.name = keel::String::from(nm);
            break;
        }
        case StepKind::StructElem:
        case StepKind::CellElem:
            out.kind = GkKind::Index;
            out.index = step.index;
            break;
    }
    return out;
}

[[nodiscard]] InspectStep fromGuikitInspectStep(const guikit::inspector::InspectStep& step) {
    using GkKind = guikit::inspector::InspectStepKind;
    InspectStep out{};
    switch (step.kind) {
        case GkKind::Child:
            out.kind = StepKind::ChildNode;
            out.field_name = step.name.clone();
            break;
        case GkKind::Index:
            out.kind = StepKind::CellElem;
            out.index = step.index;
            break;
    }
    return out;
}

[[nodiscard]] bool inspectPathsMatchGuikit(
    keel::ArrayRef<InspectStep> ide_path,
    keel::ArrayRef<guikit::inspector::InspectStep> gk_path
) {
    if (ide_path.size() != gk_path.size()) {
        return false;
    }
    for (keel::usize i = 0u; i < ide_path.size(); ++i) {
        const guikit::inspector::InspectStep conv = toGuikitInspectStep(ide_path[i]);
        if (conv != gk_path[i]) {
            return false;
        }
    }
    return true;
}

void fillDepthCacheSlot(
    InspectorDepthCache& slot,
    keel::StringRef prefix_key,
    keel::u64 generation,
    const InspectPathResponse& ir,
    bool omit_first_field_dot
) {
    slot.prefix_key = keel::String::from(prefix_key);
    slot.synced_generation = generation;
    slot.children.clear();

    keel::Arena scratch(4096u);
    constexpr keel::u64 kMaxIndexedDropdown = 64u;

    if (ir.node_kind == InspectNodeKind::StructScalar ||
        ir.node_kind == InspectNodeKind::Signal) {
        if (!ir.children.empty()) {
            slot.children.reserve(ir.children.size());
            for (keel::usize i = 0u; i < ir.children.size(); ++i) {
                InspectStep st;
                st.kind = ir.children[i].step_kind;
                st.index = 0u;
                st.field_name = ir.children[i].name.clone();
                keel::String lbl = formatSegmentLabel(st, omit_first_field_dot);
                slot.children.push_back(InspectorChildOption{
                    .label = keel::move(lbl),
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
                keel::String lbl = formatSegmentLabel(st, omit_first_field_dot);
                slot.children.push_back(InspectorChildOption{
                    .label = keel::move(lbl),
                    .suffix = {},
                    .step = keel::move(st)
                });
            }
        }
    } else if (ir.node_kind == InspectNodeKind::StructArray) {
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
    const bool omit_first_dot = doc.root.isDataFile() && (depth == 0u);
    fillDepthCacheSlot(doc.depth_cache[depth], prefix_key, generation, ir, omit_first_dot);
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

[[nodiscard]] InspectRoot normalizeInspectRoot(const InspectRoot& raw) {
    if (raw.empty()) {
        return InspectRoot{};
    }
    if (raw.isDataFile()) {
        return InspectRoot::dataFile(keel::path_normalize(raw.target.as_ref()).as_ref());
    }
    return raw.clone();
}

} // namespace

void InspectorView::navigateToWorkspace(bool record_history) {
    if (m_doc != nullptr) {
        m_retiredDocs.push_back(keel::move(m_doc));
    }
    m_workspaceRootActive = true;
    m_workspacePathInput.clear();
    if (record_history) {
        m_navHistory.Visit(kWorkspaceHistoryToken);
    }
}

void InspectorView::openWorkspace() {
    navigateToWorkspace(/*record_history=*/true);
}

void InspectorView::navigateToTarget(
    EngineSession* session,
    const InspectRoot& raw_root,
    keel::ArrayRef<InspectStep> path,
    bool record_history
) {
    if (raw_root.empty()) {
        navigateToWorkspace(record_history);
        return;
    }

    const InspectRoot norm_root = normalizeInspectRoot(raw_root);
    m_workspaceRootActive = false;
    const bool same_root = (m_doc != nullptr && m_doc->root == norm_root);
    if (same_root) {
        if (inspectPathsEqual(m_doc->path.as_ref(), path)) {
            m_doc->path_input = formatInspectTargetTitle(m_doc->root, m_doc->path.as_ref());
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
            m_retiredDocs.push_back(keel::move(m_doc));
        }
        keel::Arc<InspectorDocument> doc = keel::make_arc<InspectorDocument>();
        doc->root = norm_root.clone();
        doc->path.reserve(path.size());
        for (keel::usize s = 0u; s < path.size(); ++s) {
            doc->path.push_back(path[s].clone());
        }
        doc->matrix_view.setCopySettings(m_copySettings);
        doc->matrix_view.setStatsSettings(m_statsSettings);
        doc->matrix_view.setColumnWidthSettings(m_colWidthSettings);
        doc->signal_view.setSettings(m_signalSettings);
        doc->signal_view.samplesGrid().setCopySettings(m_copySettings);
        doc->signal_view.samplesGrid().setStatsSettings(m_statsSettings);
        doc->signal_view.samplesGrid().setColumnWidthSettings(m_colWidthSettings);
        m_doc = keel::move(doc);
    }

    m_doc->path_input = formatInspectTargetTitle(m_doc->root, m_doc->path.as_ref());
    if (record_history) {
        m_navHistory.Visit(m_doc->path_input.as_ref());
    }
    if (session != nullptr) {
        requestDocumentInspect(*session, *m_doc);
    }
}

void InspectorView::openTarget(const InspectRoot& root, keel::ArrayRef<InspectStep> path) {
    if (root.empty()) {
        openWorkspace();
        return;
    }
    const InspectRoot norm_root = normalizeInspectRoot(root);
    if (m_doc != nullptr && m_doc->root == norm_root && m_doc->path.empty() && path.empty()) {
        return;
    }
    navigateToTarget(nullptr, norm_root, path, /*record_history=*/true);
}

void InspectorView::openVariable(keel::StringRef var_name, keel::ArrayRef<InspectStep> path) {
    if (var_name.empty()) {
        openWorkspace();
        return;
    }
    openTarget(InspectRoot::workspaceVar(var_name), path);
}

void InspectorView::openDataFile(keel::StringRef file_path, keel::ArrayRef<InspectStep> path) {
    if (file_path.empty()) {
        return;
    }
    openTarget(InspectRoot::dataFile(file_path), path);
}

bool InspectorView::canInspectLocalFile(keel::StringRef path_or_ext) noexcept {
    return guikit::inspector::FileInspectSource::IsRichInspectableFile(path_or_ext);
}

bool InspectorView::isBinaryLocalInspectableFile(keel::StringRef path_or_ext) noexcept {
    if (!guikit::inspector::FileInspectSource::IsRichInspectableFile(path_or_ext)) {
        return false;
    }
    const keel::FileTypeInfo info = guikit::inspector::FileInspectSource::ClassifyFile(path_or_ext);
    if (info.is_text_like()) {
        return false;
    }
    keel::StringRef ext = keel::path_extension(path_or_ext);
    if (ext.empty() && !path_or_ext.empty() && path_or_ext[0] == '.') {
        ext = path_or_ext;
    }
    if (keel::ascii_equals_ignore_case(ext, ".csv") ||
        keel::ascii_equals_ignore_case(ext, ".tsv") ||
        keel::ascii_equals_ignore_case(ext, ".json") ||
        keel::ascii_equals_ignore_case(ext, ".jsonc") ||
        keel::ascii_equals_ignore_case(ext, ".geojson") ||
        keel::ascii_equals_ignore_case(ext, ".xml") ||
        keel::ascii_equals_ignore_case(ext, ".svg") ||
        keel::ascii_equals_ignore_case(ext, ".bpmn") ||
        keel::ascii_equals_ignore_case(ext, ".md") ||
        keel::ascii_equals_ignore_case(ext, ".markdown") ||
        keel::ascii_equals_ignore_case(ext, ".mdx")) {
        return false;
    }
    return true;
}

void InspectorView::closeVariable(keel::StringRef var_name) noexcept {
    if (m_doc != nullptr && m_doc->root.isWorkspaceVar() && m_doc->root.target == var_name) {
        clear();
    }
}

void InspectorView::closeTarget(const InspectRoot& root) noexcept {
    if (m_doc != nullptr && m_doc->root == normalizeInspectRoot(root)) {
        clear();
    }
}

void InspectorView::clear() noexcept {
    m_workspaceRootActive = false;
    m_workspacePathInput.clear();
    m_localFileInspector.Clear();
    if (m_doc != nullptr) {
        m_retiredDocs.push_back(keel::move(m_doc));
    }
}

bool InspectorView::goBack(EngineSession& session) {
    if (m_doc == nullptr || m_doc->path.empty()) {
        return false;
    }
    keel::Array<InspectStep> parent_path;
    const keel::usize n = m_doc->path.size() - 1u;
    parent_path.reserve(n);
    for (keel::usize i = 0u; i < n; ++i) {
        parent_path.push_back(m_doc->path[i].clone());
    }
    const InspectRoot root_copy = m_doc->root.clone();
    navigateToTarget(&session, root_copy, parent_path.as_ref(), /*record_history=*/true);
    return true;
}

keel::String InspectorView::buildWindowTitle() const {
    if (isWorkspaceRoot() || m_doc == nullptr || m_doc->root.empty()) {
        return keel::String::from("NumKit Workspace");
    }
    const keel::String target = formatInspectDisplayTitle(m_doc->root, m_doc->path.as_ref());
    return keel::format("NumKit \xE2\x80\x94 Inspector ({})", target);
}

void InspectorView::computeDesiredChildStats(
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

void InspectorView::requestDocumentInspect(EngineSession& session, InspectorDocument& doc) {
    if (!session.isConnected() || doc.inspect_pending) {
        return;
    }

    doc.inspect_pending = true;
    const keel::u64 req_gen = session.inspectTargetGeneration(doc.root);
    const keel::usize req_depth = doc.path.size();
    keel::String req_key = formatInspectTargetTitle(doc.root, doc.path.as_ref());

    InspectStatsTarget req_stats_target = InspectStatsTarget::None;
    VarStatsScope req_stats_scope = VarStatsScope::None;
    computeDesiredChildStats(doc, req_stats_target, req_stats_scope);

    InspectPathRequest req;
    req.root = doc.root.clone();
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
                doc_ptr->root,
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

void InspectorView::prefetchMissingAncestors(EngineSession& session, InspectorDocument& doc) {
    if (!session.isConnected() || doc.path.empty()) {
        return;
    }

    const keel::u64 target_gen = session.inspectTargetGeneration(doc.root);
    for (keel::usize depth = 0u; depth < doc.path.size(); ++depth) {
        const keel::ArrayRef<InspectStep> prefix_steps(doc.path.data(), depth);
        keel::String prefix_key = formatInspectTargetTitle(doc.root, prefix_steps);

        if (depth < doc.depth_cache.size() &&
            doc.depth_cache[depth].prefix_key == prefix_key &&
            doc.depth_cache[depth].synced_generation == target_gen) {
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
        req.root = doc.root.clone();
        req.path.reserve(depth);
        for (keel::usize i = 0u; i < depth; ++i) {
            req.path.push_back(doc.path[i].clone());
        }
        req.page = 0u;

        keel::Arc<bool> alive = doc.alive;
        InspectorDocument* doc_ptr = &doc;
        InspectRoot root_copy = doc.root.clone();
        const keel::u32 req_id = session.requestInspect(
            req,
            [alive, doc_ptr, target_gen, depth,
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
                if (ok && doc_ptr->root == root_copy) {
                    updateDepthCacheFromResponse(*doc_ptr, depth, prefix_key.as_ref(), target_gen, ir);
                }
            }
        );
        if (req_id == 0u && !doc.pending_ancestor_keys.empty()) {
            doc.pending_ancestor_keys.pop_back();
        }
    }
}

void InspectorView::populatePathCompletions(
    EngineSession& session,
    guikit::Context& ui,
    const InspectorDocument* doc,
    keel::StringRef query,
    keel::Array<guikit::AddressBarEntry>& out
) {
    const keel::StringRef trimmed = trimAsciiInsp(query);
    constexpr keel::usize kMaxCompletions = 32u;

    static constexpr keel::StringRef kFilePrefix = "file://";
    const bool is_file_expr = trimmed.size() >= kFilePrefix.size() &&
        keel::ascii_equals_ignore_case(trimmed.substr(0u, kFilePrefix.size()), kFilePrefix);
    const keel::usize min_delim_pos = is_file_expr ? trimmed.find('#', kFilePrefix.size()) : 0u;

    keel::usize last_delim = keel::StringRef::npos;
    if (min_delim_pos != keel::kInvalidIndex) {
        for (keel::usize i = trimmed.size(); i > min_delim_pos; --i) {
            const char ch = trimmed[i - 1u];
            if (ch == '.' || ch == '(' || ch == '{' ||
                (is_file_expr && (ch == '#' || ch == '/' || ch == '@' || ch == '$'))) {
                last_delim = i - 1u;
                break;
            }
        }
    }

    if (last_delim == keel::StringRef::npos) {
        if (!is_file_expr) {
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
    InspectRoot base_root;
    keel::Array<InspectStep> base_path;
    if (!parseInspectExpressionPath(base_expr, base_root, base_path)) {
        return;
    }

    const keel::u64 ws_gen = session.workspaceGeneration();
    const keel::String base_key = formatInspectTargetTitle(base_root, base_path.as_ref());

    const InspectorDepthCache* found_slot = nullptr;
    if (doc != nullptr && doc->root == base_root) {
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
        req.root = base_root.clone();
        req.path.reserve(base_path.size());
        for (keel::usize i = 0u; i < base_path.size(); ++i) {
            req.path.push_back(base_path[i].clone());
        }
        req.page = 0u;

        keel::Arc<bool> alive = m_alive;
        InspectorView* self = this;
        keel::String key_copy = base_key.clone();
        const bool omit_dot = base_root.isDataFile() && base_path.empty();
        const keel::u32 req_id = session.requestInspect(
            req,
            [alive, self, ws_gen, omit_dot, key_copy = keel::move(key_copy)](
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
                fillDepthCacheSlot(*target_slot, key_copy.as_ref(), ws_gen, ir, omit_dot);
                ++self->m_completeRevision;
            }
        );
        if (req_id == 0u && !self->m_pendingCompleteKeys.empty()) {
            self->m_pendingCompleteKeys.pop_back();
        }
        return;
    }

    const bool base_is_data_root = base_root.isDataFile() && base_path.empty();
    auto pushChild = [&](const InspectorChildOption& opt) {
        if (out.size() >= kMaxCompletions) {
            return;
        }
        keel::String full = base_is_data_root
            ? keel::format("{}#{}", base_key, opt.label)
            : keel::format("{}{}", base_key, opt.label);
        keel::String tab_val = full.clone();
        const keel::StringRef sfx = opt.suffix.as_ref();
        if (sfx.ends_with("group")) {
            tab_val.push_back('/');
        } else if (sfx.ends_with("struct")) {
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

    const keel::StringRef match_tail = (!tail.empty() && tail[0u] == '#') ? tail.substr(1u) : tail;
    const keel::ArrayRef<InspectorChildOption> kids = found_slot->children.as_ref();
    for (keel::usize i = 0u; i < kids.size() && out.size() < kMaxCompletions; ++i) {
        if (match_tail.empty() || asciiStartsWithIgnoreCaseInsp(kids[i].label.as_ref(), match_tail)) {
            pushChild(kids[i]);
        }
    }
    if (match_tail.size() > 1u) {
        const keel::StringRef sub_tail =
            (match_tail[0u] == '.' || match_tail[0u] == '/' || match_tail[0u] == '@' || match_tail[0u] == '$')
                ? match_tail.substr(1u)
                : match_tail;
        for (keel::usize i = 0u; i < kids.size() && out.size() < kMaxCompletions; ++i) {
            const keel::StringRef lbl = kids[i].label.as_ref();
            if (!asciiStartsWithIgnoreCaseInsp(lbl, match_tail) &&
                asciiContainsIgnoreCaseInsp(lbl, sub_tail)) {
                pushChild(kids[i]);
            }
        }
    }
}

void InspectorView::triggerImportNodeToWorkspace(
    guikit::Context& ui,
    EngineSession& session,
    const InspectRoot& root,
    keel::ArrayRef<InspectStep> path
) {
    if (!session.isConnected() || !root.isDataFile()) {
        return;
    }

    ImportInspectedNodeRequest ireq;
    ireq.root = root.clone();
    ireq.path.reserve(path.size());
    for (keel::usize i = 0u; i < path.size(); ++i) {
        ireq.path.push_back(path[i].clone());
    }

    keel::Arc<bool> alive = m_alive;
    guikit::Context* ui_ptr = &ui;
    keel::discard(session.importInspectedNode(
        ireq,
        [alive, ui_ptr](keel::u32, ImportInspectedNodeResponse ir) {
            if (!*alive) return;
            if (ir.ok) {
                keel::discard(guikit::ShowToast(*ui_ptr, {
                    .title = "Loaded to Workspace",
                    .message = ui_ptr->AllocString(
                        ir.status_msg.empty()
                            ? keel::StringRef("Imported into Workspace")
                            : ir.status_msg.as_ref()
                    ),
                    .variant = guikit::UiVariant::Success,
                    .duration = 3.0f
                }));
            } else {
                keel::discard(guikit::ShowToast(*ui_ptr, {
                    .title = "Import Failed",
                    .message = ui_ptr->AllocString(ir.error_msg.as_ref()),
                    .variant = guikit::UiVariant::Danger,
                    .duration = 4.0f
                }));
            }
            ui_ptr->RequestRepaint(2);
        }
    ));
}

void InspectorView::syncSignalSettingsToLocalFileInspector() noexcept {
    auto& gk_sig = m_localFileInspector.Signal();
    using GkMode = guikit::inspector::SignalSubMode;
    switch (m_signalSettings.display_mode) {
        case SignalInspectorMode::Split:
            gk_sig.SetSubMode(GkMode::Split);
            break;
        case SignalInspectorMode::Spectrogram:
            gk_sig.SetSubMode(GkMode::Spectrogram);
            break;
        case SignalInspectorMode::Waveform:
            gk_sig.SetSubMode(GkMode::Waveform);
            break;
        case SignalInspectorMode::SamplesGrid:
            gk_sig.SetSubMode(GkMode::SamplesGrid);
            break;
    }
    gk_sig.SetFftSize(m_signalSettings.fft_size);
    gk_sig.SetFftWindow(m_signalSettings.fft_window);
    gk_sig.SetFreqScale(m_signalSettings.freq_scale);
    gk_sig.SetAmpScale(m_signalSettings.amp_scale);
    gk_sig.SetColormap(m_signalSettings.colormap);
    gk_sig.SetSplitRatio(m_signalSettings.split_ratio);
}

void InspectorView::syncSignalSettingsFromLocalFileInspector() noexcept {
    const auto* gk_sig_ptr = m_localFileInspector.SignalIfAllocated();
    if (!gk_sig_ptr) {
        return;
    }
    const auto& gk_sig = *gk_sig_ptr;
    using GkMode = guikit::inspector::SignalSubMode;
    switch (gk_sig.SubMode()) {
        case GkMode::Split:
            m_signalSettings.display_mode = SignalInspectorMode::Split;
            break;
        case GkMode::Spectrogram:
            m_signalSettings.display_mode = SignalInspectorMode::Spectrogram;
            break;
        case GkMode::Waveform:
            m_signalSettings.display_mode = SignalInspectorMode::Waveform;
            break;
        case GkMode::SamplesGrid:
            m_signalSettings.display_mode = SignalInspectorMode::SamplesGrid;
            break;
    }
    m_signalSettings.fft_size = gk_sig.FftSize();
    m_signalSettings.fft_window = gk_sig.FftWindow();
    m_signalSettings.freq_scale = gk_sig.FreqScale();
    m_signalSettings.amp_scale = gk_sig.AmpScale();
    m_signalSettings.colormap = gk_sig.GetColormap();
    m_signalSettings.split_ratio = keel::clamp(gk_sig.SplitRatio(), 0.15f, 0.85f);
}

void InspectorView::render(
    guikit::Context& ui,
    EngineSession& session,
    const InspectorViewOptions& opts
) {
    m_retiredDocs.clear();

    const auto ws_vars = session.workspace();
    if (m_doc == nullptr && !m_workspaceRootActive) {
        openWorkspace();
    }

    const keel::u64 file_watch_gen = session.dataFileWatcherGeneration();
    if (file_watch_gen != m_localFileSyncedWatchGen) {
        m_localFileSource.InvalidateAll();
        m_localFileSyncedWatchGen = file_watch_gen;
    }
    if (m_localFileSource.Pump()) {
        ui.RequestRepaint(2);
    }

    const bool use_local_file_inspector =
        (m_doc != nullptr && m_doc->root.isDataFile()) &&
        (!session.isConnected() || !session.isInspectableDataFile(m_doc->root.target.as_ref())) &&
        guikit::inspector::FileInspectSource::CanInspectFile(m_doc->root.target.as_ref());

    if (use_local_file_inspector) {
        InspectorDocument& doc = *m_doc;
        if (m_localFileInspector.RootUri() != doc.root.target.as_ref()) {
            keel::Array<guikit::inspector::InspectStep> gk_steps{};
            gk_steps.reserve(doc.path.size());
            for (keel::usize i = 0u; i < doc.path.size(); ++i) {
                gk_steps.push_back(toGuikitInspectStep(doc.path[i]));
            }
            m_localFileInspector.OpenTarget(doc.root.target.as_ref(), gk_steps.as_ref());
        } else if (!inspectPathsMatchGuikit(doc.path.as_ref(), m_localFileInspector.Path())) {
            // Keep `doc.path` synchronized when `openDataFile(file, path)` or `goBack()` changed `doc.path`
            if (doc.inspect_pending) {
                doc.inspect_pending = false;
            }
        }
    } else if (m_doc != nullptr) {
        InspectorDocument& doc = *m_doc;
        const keel::u64 target_gen = session.inspectTargetGeneration(doc.root);
        if (!doc.has_data || doc.synced_generation != target_gen) {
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

        const bool is_signal_pre = doc.has_data &&
            doc.error_msg.empty() &&
            doc.inspect_data.node_kind == InspectNodeKind::Signal;
        if (is_signal_pre) {
            doc.matrix_view.clearTableMeta();
            doc.signal_view.prepareFrame(session, doc.root, doc.path.as_ref(), doc.inspect_data);
        } else {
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
                    doc.root,
                    doc.path.as_ref(),
                    doc.inspect_data.self_meta
                );
            }
        }
    }

    const guikit::ThemePalette& pal = ui.GetTheme().palette;
    const keel::String target_title = (m_doc != nullptr && !m_doc->root.empty())
        ? formatInspectTargetTitle(m_doc->root, m_doc->path.as_ref())
        : keel::String{};

    const bool is_matrix_doc = (m_doc != nullptr) &&
        m_doc->has_data &&
        m_doc->error_msg.empty() &&
        m_doc->inspect_data.node_kind == InspectNodeKind::MatrixOrScalar;

    const bool is_signal_doc = (m_doc != nullptr) &&
        m_doc->has_data &&
        m_doc->error_msg.empty() &&
        m_doc->inspect_data.node_kind == InspectNodeKind::Signal;

    InspectRoot pending_nav_root{};
    keel::Array<InspectStep> pending_nav_path{};
    bool has_pending_nav = false;
    bool pending_nav_record_history = true;

    auto scheduleNav = [&](const InspectRoot& root, keel::ArrayRef<InspectStep> path, bool record_hist) {
        pending_nav_root = root.clone();
        pending_nav_path.clear();
        pending_nav_path.reserve(path.size());
        for (keel::usize i = 0u; i < path.size(); ++i) {
            pending_nav_path.push_back(path[i].clone());
        }
        has_pending_nav = true;
        pending_nav_record_history = record_hist;
    };
    auto scheduleWorkspaceNav = [&](bool record_hist) {
        scheduleNav(InspectRoot{}, {}, record_hist);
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
        // ── 1. Top Window Title Bar (dynamic Workspace vs Inspector header) ─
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
            keel::StringRef hdr_title = "Workspace";
            guikit::Icon hdr_icon = guikit::Icon::Table();
            keel::StringRef popout_tip = "Open Workspace in separate window";
            if (!isWorkspaceRoot() && m_doc != nullptr && !m_doc->root.empty()) {
                popout_tip = "Open Inspector in separate window";
                if (m_doc->root.isDataFile()) {
                    const keel::StringRef base = keel::path_basename(m_doc->root.target.as_ref());
                    const keel::StringRef disp = base.empty() ? m_doc->root.target.as_ref() : base;
                    hdr_title = ui.Format("Inspector \xE2\x80\x94 {}", disp);
                    if (is_signal_doc) {
                        hdr_icon = guikit::Icon::LineChart();
                    }
                } else {
                    hdr_title = ui.Format("Inspector \xE2\x80\x94 {}", m_doc->root.target);
                }
            }
            renderIdeSurfaceHeaderBar(ui, IdeSurfaceHeaderOptions{
                .title = hdr_title,
                .icon = hdr_icon,
                .bind_to_window = opts.bind_to_window,
                .show_popout_button = opts.show_popout_button && (m_doc != nullptr || isWorkspaceRoot()),
                .popout_disabled = !session.isConnected(),
                .popout_tooltip = popout_tip,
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
                    session.isConnected() ? "No target selected" : "Engine disconnected"
                ));
            }
            return;
        }

        const bool on_ws_root = isWorkspaceRoot();
        const bool is_data_file_doc = (m_doc != nullptr && m_doc->root.isDataFile());

        if (use_local_file_inspector && m_doc != nullptr) {
            InspectorDocument& doc = *m_doc;
            const keel::StringRef ext = keel::path_extension(doc.root.target.as_ref());
            const bool is_tabular_ext =
                keel::ascii_equals_ignore_case(ext, ".csv") ||
                keel::ascii_equals_ignore_case(ext, ".tsv") ||
                keel::ascii_equals_ignore_case(ext, ".xls") ||
                keel::ascii_equals_ignore_case(ext, ".xlsx");
            const bool can_import_host = session.isConnected() &&
                (session.isInspectableDataFile(doc.root.target.as_ref()) || is_tabular_ext);

            guikit::inspector::InspectHostAction host_act{};
            if (can_import_host) {
                host_act.id = keel::String::from("load_to_workspace");
                host_act.label = keel::String::from("Load to Workspace");
                host_act.tooltip = keel::String::from("Import inspected data into the NumKit Workspace");
                host_act.primary = true;
            }

            guikit::inspector::DataInspectorOptions gk_opts{};
            gk_opts.showTitleBar = false;
            gk_opts.showFullscreenButton = !opts.show_title_bar && opts.show_fullscreen_button;
            gk_opts.showCloseButton = !opts.show_title_bar && opts.show_close_button;
            gk_opts.isFullscreen = opts.is_fullscreen;
            gk_opts.width = guikit::SizeMode::Stretch;
            gk_opts.height = guikit::SizeMode::Stretch;
            if (can_import_host) {
                gk_opts.hostActions = keel::ArrayRef<guikit::inspector::InspectHostAction>(&host_act, 1u);
                gk_opts.onHostAction = [this, &ui, &session, &doc, is_tabular_ext](
                    const guikit::inspector::InspectActionContext& ctx
                ) {
                    if (ctx.actionId != "load_to_workspace" || !session.isConnected()) {
                        return;
                    }
                    if (session.isInspectableDataFile(doc.root.target.as_ref())) {
                        keel::Array<InspectStep> imp_path{};
                        imp_path.reserve(ctx.path.size());
                        for (keel::usize i = 0u; i < ctx.path.size(); ++i) {
                            imp_path.push_back(fromGuikitInspectStep(ctx.path[i]));
                        }
                        triggerImportNodeToWorkspace(ui, session, doc.root, imp_path.as_ref());
                        return;
                    }
                    if (is_tabular_ext) {
                        const keel::StringRef stem = keel::path_stem(doc.root.target.as_ref());
                        keel::String ident{};
                        for (keel::usize i = 0u; i < stem.size(); ++i) {
                            const char c = stem[i];
                            const bool alnum = (c >= 'a' && c <= 'z') ||
                                               (c >= 'A' && c <= 'Z') ||
                                               (c >= '0' && c <= '9') ||
                                               c == '_';
                            ident.push_back(alnum ? c : '_');
                        }
                        if (ident.empty() || (ident[0] >= '0' && ident[0] <= '9')) {
                            ident = keel::format("tbl_{}", ident);
                        }
                        keel::String escaped{};
                        for (keel::usize i = 0u; i < doc.root.target.size(); ++i) {
                            const char c = doc.root.target[i];
                            if (c == '\'') {
                                escaped.append("''");
                            } else {
                                escaped.push_back(c);
                            }
                        }
                        const keel::String cmd = keel::format("{} = readtable('{}');", ident, escaped);
                        keel::discard(session.eval(cmd.as_ref(), true));
                        keel::discard(guikit::ShowToast(ui, {
                            .title = "Loaded to Workspace",
                            .message = ui.AllocString(
                                ui.Format("Imported '{}' as '{}'", keel::path_basename(doc.root.target.as_ref()), ident)
                            ),
                            .variant = guikit::UiVariant::Success,
                            .duration = 3.0f
                        }));
                    }
                };
            }
            if (opts.on_toggle_fullscreen) {
                gk_opts.onToggleFullscreen = [&opts]() { opts.on_toggle_fullscreen(); };
            }
            if (opts.on_close) {
                gk_opts.onClose = [&opts]() { opts.on_close(); };
            }
            m_localFileInspector.Render(ui, m_localFileSource, gk_opts);
            syncSignalSettingsFromLocalFileInspector();

            // Mirror inner drill-down path onto `m_doc->path` so window titles and `canGoBack()` stay accurate
            const auto gk_cur_path = m_localFileInspector.Path();
            if (!inspectPathsMatchGuikit(m_doc->path.as_ref(), gk_cur_path)) {
                m_doc->path.clear();
                m_doc->path.reserve(gk_cur_path.size());
                for (keel::usize i = 0u; i < gk_cur_path.size(); ++i) {
                    m_doc->path.push_back(fromGuikitInspectStep(gk_cur_path[i]));
                }
                m_doc->path_input = formatInspectTargetTitle(m_doc->root, m_doc->path.as_ref());
            }
            return;
        }

        // ── 2. Unified Inspector AddressBar (variables & file:// data/signal paths) ─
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
                    InspectRoot parsed_root;
                    keel::Array<InspectStep> parsed_path;
                    if (!back_expr.empty() && parseInspectExpressionPath(back_expr, parsed_root, parsed_path)) {
                        scheduleNav(parsed_root, parsed_path.as_ref(), false);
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
                    InspectRoot parsed_root;
                    keel::Array<InspectStep> parsed_path;
                    if (!fwd_expr.empty() && parseInspectExpressionPath(fwd_expr, parsed_root, parsed_path)) {
                        scheduleNav(parsed_root, parsed_path.as_ref(), false);
                    }
                }
            }

            const bool can_step_up = !on_ws_root && m_doc != nullptr &&
                (!m_doc->path.empty() || (!is_data_file_doc && opts.show_var_switcher));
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
                        m_doc->root,
                        keel::ArrayRef<InspectStep>(m_doc->path.data(), parent_len),
                        true
                    );
                } else {
                    scheduleWorkspaceNav(true);
                }
            }

            // DataFile documents start directly at `<filename> > ...` with NO `Workspace >` prefix!
            const keel::usize seg_offset =
                (on_ws_root || (opts.show_var_switcher && m_doc != nullptr && m_doc->root.isWorkspaceVar()))
                    ? 1u
                    : 0u;
            const keel::usize path_seg_count = (m_doc != nullptr) ? (1u + m_doc->path.size()) : 0u;
            keel::Array<keel::String> path_labels;
            keel::Array<keel::String> path_prefix_keys;
            if (m_doc != nullptr) {
                InspectorDocument& doc = *m_doc;
                path_labels.reserve(path_seg_count);
                path_prefix_keys.reserve(path_seg_count);

                if (doc.root.isDataFile()) {
                    const keel::StringRef base = keel::path_basename(doc.root.target.as_ref());
                    path_labels.push_back(
                        base.empty() ? doc.root.target.clone() : keel::String::from(base)
                    );
                } else {
                    path_labels.push_back(doc.root.target.clone());
                }
                path_prefix_keys.push_back(formatInspectTargetTitle(doc.root, {}));
                for (keel::usize i = 0u; i < doc.path.size(); ++i) {
                    const bool omit_dot = doc.root.isDataFile() && (i == 0u);
                    path_labels.push_back(formatSegmentLabel(doc.path[i], omit_dot));
                    path_prefix_keys.push_back(formatInspectTargetTitle(
                        doc.root,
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
                if (i == 0u && m_doc != nullptr && m_doc->root.isDataFile()) {
                    seg_tip = m_doc->root.target.as_ref();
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
                                const bool is_cur = (doc_ptr != nullptr &&
                                                     doc_ptr->root.isWorkspaceVar() &&
                                                     v.name == doc_ptr->root.target);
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
                            if (doc_ptr != nullptr &&
                                doc_ptr->root.isWorkspaceVar() &&
                                !found_current &&
                                !doc_ptr->root.target.empty()) {
                                out.push_back(guikit::AddressBarEntry{
                                    .text = doc_ptr->root.target.clone(),
                                    .value = doc_ptr->root.target.clone(),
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
                    .placeholder = "Variable or file path (e.g. s.arr(2).mat or file://C:/data.nde#/Public)...",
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
                            m_doc->root,
                            keel::ArrayRef<InspectStep>(m_doc->path.data(), target_depth),
                            true
                        );
                    }
                }
            } else if (bar.childSegment.has_value() && !bar.selectedChildValue.empty()) {
                if (seg_offset > 0u && *bar.childSegment == 0u) {
                    scheduleNav(InspectRoot::workspaceVar(bar.selectedChildValue), {}, true);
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
                        scheduleNav(m_doc->root, next_path.as_ref(), true);
                    }
                }
            } else if (bar.selectedHistory.has_value() && *bar.selectedHistory < recent_paths.size()) {
                const keel::StringRef chosen = recent_paths[*bar.selectedHistory].as_ref();
                if (chosen == kWorkspaceHistoryToken) {
                    scheduleWorkspaceNav(true);
                } else {
                    InspectRoot parsed_root;
                    keel::Array<InspectStep> parsed_path;
                    if (parseInspectExpressionPath(chosen, parsed_root, parsed_path)) {
                        scheduleNav(parsed_root, parsed_path.as_ref(), true);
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
                InspectRoot parsed_root;
                keel::Array<InspectStep> parsed_path;
                if (!has_exact_var && asciiEqualsIgnoreCaseInsp(trimmed_sub, "Workspace")) {
                    addr_input.clear();
                    if (!on_ws_root) {
                        scheduleWorkspaceNav(true);
                    }
                } else if (parseInspectExpressionPath(addr_input.as_ref(), parsed_root, parsed_path)) {
                    scheduleNav(parsed_root, parsed_path.as_ref(), true);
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
                    .tooltip = on_ws_root
                        ? "Open Workspace in separate window"
                        : "Open Inspector in separate window",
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
                .overflow = guikit::ToolbarOverflow::AutoCompact,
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
                    scheduleNav(InspectRoot::workspaceVar(var_name), {}, true);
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

            auto pushDrillStep = [&doc, &scheduleNav](InspectStep step) {
                keel::Array<InspectStep> next_path;
                next_path.reserve(doc.path.size() + 1u);
                for (keel::usize i = 0u; i < doc.path.size(); ++i) {
                    next_path.push_back(doc.path[i].clone());
                }
                next_path.push_back(keel::move(step));
                scheduleNav(doc.root, next_path.as_ref(), true);
            };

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
                const guikit::Border tb_border = guikit::Border{.width = 1.0f, .radius = 0.0f};

                if (auto tb = guikit::Toolbar(ui, {
                    .style = guikit::ToolbarStyle::Header,
                    .overflow = guikit::ToolbarOverflow::AutoCompact,
                    .gap = 8.0f,
                    .padding = guikit::Padding::Symmetric(10.0f, 0.0f),
                    .border = tb_border,
                    .size = guikit::UiSize::Sm
                })) {
                    if (is_signal_doc) {
                        doc.signal_view.renderToolbarControls(
                            tb,
                            session,
                            doc.root,
                            doc.path.as_ref(),
                            doc.inspect_data,
                            pushDrillStep
                        );
                        m_signalSettings = doc.signal_view.settings();
                        m_copySettings = doc.signal_view.samplesGrid().copySettings();
                        m_statsSettings = doc.signal_view.samplesGrid().statsSettings();
                        m_colWidthSettings = doc.signal_view.samplesGrid().columnWidthSettings();
                    } else if (doc.inspect_data.node_kind == InspectNodeKind::MatrixOrScalar) {
                        doc.matrix_view.renderToolbarControls(
                            tb,
                            session,
                            doc.root,
                            doc.path.as_ref(),
                            doc.inspect_data.self_meta
                        );
                        m_copySettings = doc.matrix_view.copySettings();
                        m_statsSettings = doc.matrix_view.statsSettings();
                        m_colWidthSettings = doc.matrix_view.columnWidthSettings();
                    } else if (is_dual_mode_kind) {
                        doc.struct_view.renderToolbarControls(
                            tb,
                            doc.root,
                            doc.inspect_data,
                            m_colWidthSettings,
                            m_cellViewMode,
                            m_structViewMode,
                            m_tableViewMode,
                            m_listColsMask,
                            m_savedListStatsMask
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
                                    doc.root,
                                    doc.path.as_ref(),
                                    doc.inspect_data.self_meta
                                );
                            }
                            doc.matrix_view.setColumnWidthSettings(m_colWidthSettings);
                            doc.matrix_view.renderToolbarControls(
                                tb,
                                session,
                                doc.root,
                                doc.path.as_ref(),
                                doc.inspect_data.self_meta
                            );
                            m_copySettings = doc.matrix_view.copySettings();
                            m_colWidthSettings = doc.matrix_view.columnWidthSettings();
                        } else {
                            doc.matrix_view.clearTableMeta();
                            doc.matrix_view.setColumnWidthSettings(m_colWidthSettings);
                        }
                    } else {
                        doc.struct_view.renderToolbarControls(
                            tb,
                            doc.root,
                            doc.inspect_data,
                            m_colWidthSettings,
                            m_cellViewMode,
                            m_structViewMode,
                            m_tableViewMode,
                            m_listColsMask,
                            m_savedListStatsMask
                        );
                        doc.matrix_view.setColumnWidthSettings(m_colWidthSettings);
                    }

                    if (!is_signal_doc) {
                        tb.Spacer();
                        if (doc.inspect_data.can_import_to_workspace && doc.root.isDataFile()) {
                            const bool is_var_container_root =
                                doc.path.empty() &&
                                doc.inspect_data.primary_column == InspectPrimaryColumn::Variables;
                            const keel::StringRef load_lbl = is_var_container_root
                                ? keel::StringRef("Load All to Workspace")
                                : keel::StringRef("Load to Workspace");
                            if (guikit::Button(ui, {
                                .text = load_lbl,
                                .icon = guikit::Icon::Download(),
                                .tooltip = is_var_container_root
                                    ? "Import all variables from this file into the Workspace"
                                    : "Import this inspected node into the Workspace",
                                .disabled = !session.isConnected(),
                                .size = guikit::UiSize::Sm,
                                .style = guikit::ButtonStyle::Soft,
                                .variant = guikit::UiVariant::Primary,
                                .compactText = "Load"
                            })) {
                                triggerImportNodeToWorkspace(ui, session, doc.root, doc.path.as_ref());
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
                    keel::discard(guikit::EmptyState(
                        ui,
                        doc.root.isDataFile() ? "Inspecting file..." : "Loading variable..."
                    ));
                }
                if (auto sb = guikit::StatusBar(ui, {.size = guikit::UiSize::Sm})) {
                    sb.Segment({.text = "Loading...", .priority = 10});
                    sb.Spacer();
                    if (!opts.window_metrics_text.empty()) {
                        sb.Segment({.text = opts.window_metrics_text, .priority = -1});
                    }
                }
            } else if (is_signal_doc) {
                doc.signal_view.render(
                    ui,
                    session,
                    doc.root,
                    doc.path.as_ref(),
                    doc.inspect_data,
                    !doc.path.empty() || !opts.can_escape_close,
                    opts.window_metrics_text
                );
                m_signalSettings = doc.signal_view.settings();
            } else if (doc.inspect_data.node_kind == InspectNodeKind::MatrixOrScalar) {
                doc.matrix_view.render(
                    ui,
                    session,
                    doc.root,
                    doc.path.as_ref(),
                    doc.inspect_data.self_meta,
                    {},
                    !doc.path.empty() || !opts.can_escape_close,
                    !session.isConnected() || doc.inspect_data.read_only || doc.root.isDataFile(),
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
                    scheduleNav(doc.root, next_path.as_ref(), true);
                };
                doc.matrix_view.render(
                    ui,
                    session,
                    doc.root,
                    doc.path.as_ref(),
                    doc.inspect_data.self_meta,
                    {},
                    !doc.path.empty() || !opts.can_escape_close,
                    !session.isConnected() || doc.inspect_data.read_only || doc.root.isDataFile(),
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
                    doc.root,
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
                        doc.root,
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
                            if (doc.inspect_data.primary_column == InspectPrimaryColumn::Variables) {
                                summary_text = ui.Format("{} {}", nf, nf == 1u ? "variable" : "variables");
                            } else if (doc.inspect_data.primary_column == InspectPrimaryColumn::Children) {
                                summary_text = ui.Format("{} {}", nf, nf == 1u ? "item" : "items");
                            } else {
                                summary_text = ui.Format("{} {}", nf, nf == 1u ? "field" : "fields");
                            }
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
                        case InspectNodeKind::Signal:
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

    if (m_doc != nullptr) {
        if (!is_signal_doc) {
            m_copySettings = m_doc->matrix_view.copySettings();
            m_statsSettings = m_doc->matrix_view.statsSettings();
            m_colWidthSettings = m_doc->matrix_view.columnWidthSettings();
        }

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
        navigateToTarget(&session, pending_nav_root, pending_nav_path.as_ref(), pending_nav_record_history);
    }
}

} // namespace numkit::ide
