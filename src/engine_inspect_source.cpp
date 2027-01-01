#include <numkit/ide/engine_inspect_source.hpp>

#include <keel/arena.h>
#include <keel/complex.h>
#include <keel/format.h>
#include <keel/fs.h>
#include <keel/math.h>
#include <keel/memory.h>
#include <numkit/ide/value_formatter.hpp>

namespace numkit::ide {

namespace {

[[nodiscard]] guikit::inspector::InspectDType toGuikitDType(
    WireDType dt,
    VarKind vk = VarKind::Matrix
) noexcept {
    using Gk = guikit::inspector::InspectDType;
    switch (dt) {
        case WireDType::Float64:    return Gk::Float64;
        case WireDType::Float32:    return Gk::Float32;
        case WireDType::Complex64:  return Gk::Complex64;
        case WireDType::Logical:    return Gk::Logical;
        case WireDType::Char:       return Gk::Char;
        case WireDType::Int8:       return Gk::Int8;
        case WireDType::Int16:      return Gk::Int16;
        case WireDType::Int32:      return Gk::Int32;
        case WireDType::Int64:      return Gk::Int64;
        case WireDType::UInt8:      return Gk::UInt8;
        case WireDType::UInt16:     return Gk::UInt16;
        case WireDType::UInt32:     return Gk::UInt32;
        case WireDType::UInt64:     return Gk::UInt64;
        case WireDType::String:     return Gk::String;
        case WireDType::Cell:       return Gk::Cell;
        case WireDType::Struct:     return Gk::Struct;
        case WireDType::Object:     return Gk::Object;
        case WireDType::FuncHandle: return Gk::Opaque;
        case WireDType::Empty:
        default:
            if (vk == VarKind::Struct) return Gk::Struct;
            if (vk == VarKind::Cell)   return Gk::Cell;
            if (vk == VarKind::String) return Gk::String;
            return Gk::Float64;
    }
}

[[nodiscard]] guikit::inspector::InspectNodeKind classifyChildKind(
    const WorkspaceVarEntry& entry
) noexcept {
    using GkKind = guikit::inspector::InspectNodeKind;
    if (entry.class_name == "table" || entry.class_name == "timetable") {
        return GkKind::Table;
    }
    if (entry.kind == VarKind::Struct ||
        entry.kind == VarKind::Cell ||
        entry.dtype == WireDType::Struct ||
        entry.dtype == WireDType::Cell ||
        entry.class_name == "group") {
        return GkKind::Container;
    }
    return GkKind::Tensor;
}

[[nodiscard]] SliceSpec toEngineSliceSpec(
    const guikit::inspector::InspectSliceSpec& gkSlice
) {
    SliceSpec out{};
    out.row_dim = gkSlice.rowDim;
    out.col_dim = gkSlice.colDim;
    out.indices.reserve(gkSlice.fixedIndices.size());
    for (keel::usize i = 0u; i < gkSlice.fixedIndices.size(); ++i) {
        out.indices.push_back(gkSlice.fixedIndices[i]);
    }
    return out;
}

[[nodiscard]] InspectStep toDefaultEngineStep(
    const guikit::inspector::InspectStep& step,
    bool isDataFile
) {
    InspectStep out{};
    if (step.kind == guikit::inspector::InspectStepKind::Index) {
        out.kind = StepKind::CellElem;
        out.index = step.index;
        return out;
    }
    out.kind = isDataFile ? StepKind::ChildNode : StepKind::Field;
    out.field_name = step.name.clone();
    return out;
}

template <typename T>
[[nodiscard]] bool readColMajorScalar(
    const VarTileResponse& resp,
    keel::u32 r,
    keel::u32 c,
    T& outVal
) noexcept {
    const keel::usize idx = keel::as<keel::usize>(c) * resp.tile_rows + r;
    const keel::usize off = idx * sizeof(T);
    if (off + sizeof(T) > resp.raw_bytes.size()) {
        return false;
    }
    keel::mem_copy(&outVal, resp.raw_bytes.data() + off, sizeof(T));
    return true;
}

void cloneTensorTile(
    const guikit::inspector::InspectTensorTile& src,
    guikit::inspector::InspectTensorTile& dst
) {
    dst.startRow = src.startRow;
    dst.startCol = src.startCol;
    dst.rowCount = src.rowCount;
    dst.colCount = src.colCount;
    dst.isComplex = src.isComplex;
    dst.hasStrings = src.hasStrings;
    dst.realValues = src.realValues.clone();
    dst.imagValues = src.imagValues.clone();
    dst.stringValues.clear();
    dst.stringValues.reserve(src.stringValues.size());
    for (keel::usize i = 0u; i < src.stringValues.size(); ++i) {
        dst.stringValues.push_back(src.stringValues[i].clone());
    }
    dst.rowNames.clear();
    dst.rowNames.reserve(src.rowNames.size());
    for (keel::usize i = 0u; i < src.rowNames.size(); ++i) {
        dst.rowNames.push_back(src.rowNames[i].clone());
    }
}

void convertVarTileToGuikit(
    const VarTileResponse& src,
    guikit::inspector::InspectTensorTile& dst
) {
    dst = guikit::inspector::InspectTensorTile{};
    dst.startRow = src.row0;
    dst.startCol = src.col0;
    dst.rowCount = src.tile_rows;
    dst.colCount = src.tile_cols;

    const keel::usize total = keel::as<keel::usize>(src.tile_rows) * src.tile_cols;
    if (total == 0u) {
        return;
    }

    if (!src.row_labels.empty()) {
        dst.rowNames.reserve(src.row_labels.size());
        for (keel::usize i = 0u; i < src.row_labels.size(); ++i) {
            dst.rowNames.push_back(src.row_labels[i].clone());
        }
    }

    if (src.dtype == WireDType::Complex64) {
        dst.isComplex = true;
        dst.realValues.resize(total, 0.0);
        dst.imagValues.resize(total, 0.0);
        for (keel::u32 r = 0u; r < src.tile_rows; ++r) {
            for (keel::u32 c = 0u; c < src.tile_cols; ++c) {
                keel::c64 z{};
                if (readColMajorScalar(src, r, c, z)) {
                    const keel::usize rm = keel::as<keel::usize>(r) * src.tile_cols + c;
                    dst.realValues[rm] = z.re;
                    dst.imagValues[rm] = z.im;
                }
            }
        }
        return;
    }

    if (src.dtype == WireDType::Char) {
        dst.hasStrings = true;
        dst.stringValues.resize(total);
        for (keel::u32 r = 0u; r < src.tile_rows; ++r) {
            for (keel::u32 c = 0u; c < src.tile_cols; ++c) {
                keel::u8 ch = 0u;
                const keel::usize rm = keel::as<keel::usize>(r) * src.tile_cols + c;
                if (readColMajorScalar(src, r, c, ch) && ch >= 32u) {
                    char buf[2] = {keel::as<char>(ch), '\0'};
                    dst.stringValues[rm] = keel::String::from(keel::StringRef(buf, 1u));
                }
            }
        }
        return;
    }

    if (!src.string_cells.empty() || wire_dtype_elem_bytes(src.dtype) == 0u) {
        dst.hasStrings = true;
        dst.stringValues.resize(total);
        for (keel::u32 r = 0u; r < src.tile_rows; ++r) {
            for (keel::u32 c = 0u; c < src.tile_cols; ++c) {
                const keel::usize cm = keel::as<keel::usize>(c) * src.tile_rows + r;
                const keel::usize rm = keel::as<keel::usize>(r) * src.tile_cols + c;
                if (cm < src.string_cells.size()) {
                    dst.stringValues[rm] = src.string_cells[cm].clone();
                }
            }
        }
        return;
    }

    dst.realValues.resize(total, 0.0);
    for (keel::u32 r = 0u; r < src.tile_rows; ++r) {
        for (keel::u32 c = 0u; c < src.tile_cols; ++c) {
            keel::f64 val = 0.0;
            switch (src.dtype) {
                case WireDType::Float64: {
                    keel::f64 v = 0.0;
                    if (readColMajorScalar(src, r, c, v)) val = v;
                    break;
                }
                case WireDType::Float32: {
                    keel::f32 v = 0.0f;
                    if (readColMajorScalar(src, r, c, v)) val = keel::as<keel::f64>(v);
                    break;
                }
                case WireDType::Logical:
                case WireDType::UInt8: {
                    keel::u8 v = 0u;
                    if (readColMajorScalar(src, r, c, v)) val = keel::as<keel::f64>(v);
                    break;
                }
                case WireDType::Int8: {
                    keel::i8 v = 0;
                    if (readColMajorScalar(src, r, c, v)) val = keel::as<keel::f64>(v);
                    break;
                }
                case WireDType::Int16: {
                    keel::i16 v = 0;
                    if (readColMajorScalar(src, r, c, v)) val = keel::as<keel::f64>(v);
                    break;
                }
                case WireDType::UInt16: {
                    keel::u16 v = 0u;
                    if (readColMajorScalar(src, r, c, v)) val = keel::as<keel::f64>(v);
                    break;
                }
                case WireDType::Int32: {
                    keel::i32 v = 0;
                    if (readColMajorScalar(src, r, c, v)) val = keel::as<keel::f64>(v);
                    break;
                }
                case WireDType::UInt32: {
                    keel::u32 v = 0u;
                    if (readColMajorScalar(src, r, c, v)) val = keel::as<keel::f64>(v);
                    break;
                }
                case WireDType::Int64: {
                    keel::i64 v = 0;
                    if (readColMajorScalar(src, r, c, v)) val = keel::as<keel::f64>(v);
                    break;
                }
                case WireDType::UInt64: {
                    keel::u64 v = 0u;
                    if (readColMajorScalar(src, r, c, v)) val = keel::as<keel::f64>(v);
                    break;
                }
                default:
                    break;
            }
            dst.realValues[keel::as<keel::usize>(r) * src.tile_cols + c] = val;
        }
    }
}

[[nodiscard]] guikit::inspector::InspectNodeSnapshot buildSnapshotFromResponse(
    const InspectRoot& root,
    keel::ArrayRef<InspectStep> engPath,
    const InspectPathResponse& ir
) {
    using namespace guikit::inspector;
    InspectNodeSnapshot snap{};
    snap.ok = true;
    snap.title = formatInspectDisplayTitle(root, engPath);
    snap.formatBadge = root.isDataFile()
        ? keel::String::from("FILE")
        : keel::String::from("WORKSPACE");

    keel::Arena scratch(4096u);
    const keel::StringRef dimsText = formatDims(ir.self_meta.dims.as_ref(), scratch);
    const keel::StringRef bytesText = formatBytes(ir.self_meta.bytes, scratch);
    snap.subtitle = ir.self_meta.class_name.empty()
        ? keel::format("{} · {}", dimsText, bytesText)
        : keel::format("{} {} · {}", dimsText, ir.self_meta.class_name, bytesText);

    switch (ir.node_kind) {
        case numkit::ide::InspectNodeKind::MatrixOrScalar: {
            snap.kind = guikit::inspector::InspectNodeKind::Tensor;
            snap.viewMask |= InspectViewMask::Tensor;
            snap.tensor.dtype = toGuikitDType(ir.self_meta.dtype, ir.self_meta.kind);
            snap.tensor.isComplex = (ir.self_meta.dtype == WireDType::Complex64);
            snap.tensor.readOnly = ir.read_only || root.isDataFile();
            snap.tensor.dims.reserve(ir.self_meta.dims.size());
            for (keel::usize i = 0u; i < ir.self_meta.dims.size(); ++i) {
                snap.tensor.dims.push_back(ir.self_meta.dims[i]);
            }
            break;
        }
        case numkit::ide::InspectNodeKind::Table: {
            snap.kind = guikit::inspector::InspectNodeKind::Table;
            snap.viewMask |= InspectViewMask::Tensor;
            if (!ir.children.empty()) {
                snap.viewMask |= InspectViewMask::Container;
            }
            snap.tensor.dtype = InspectDType::Table;
            snap.tensor.readOnly = ir.read_only || root.isDataFile();
            snap.tensor.isTable = true;
            snap.tensor.hasRowNames = ir.has_row_names || ir.is_timetable;
            snap.tensor.dims.reserve(ir.self_meta.dims.size());
            for (keel::usize i = 0u; i < ir.self_meta.dims.size(); ++i) {
                snap.tensor.dims.push_back(ir.self_meta.dims[i]);
            }
            snap.tensor.tableColumns.reserve(ir.table_columns.size());
            for (keel::usize i = 0u; i < ir.table_columns.size(); ++i) {
                InspectTableColumn col{};
                col.name = ir.table_columns[i].name.clone();
                col.typeLabel = ir.table_columns[i].class_name.clone();
                col.unitLabel = ir.table_columns[i].units.clone();
                snap.tensor.tableColumns.push_back(keel::move(col));
            }
            break;
        }
        case numkit::ide::InspectNodeKind::Signal: {
            snap.kind = guikit::inspector::InspectNodeKind::Signal;
            snap.viewMask |= InspectViewMask::Signal;
            if (!ir.children.empty()) {
                snap.viewMask |= InspectViewMask::Container;
            }
            snap.signal.sampleRate = ir.signal_meta.sample_rate_hz > 0.0
                ? ir.signal_meta.sample_rate_hz
                : 48000.0;
            snap.signal.totalFrames = ir.signal_meta.total_frames;
            snap.signal.channels = keel::max<keel::u32>(1u, ir.signal_meta.channels);
            snap.signal.bitsPerSample = ir.signal_meta.bits_per_sample;
            snap.signal.durationSec = ir.signal_meta.duration_sec;
            snap.signal.formatLabel = ir.signal_meta.format_label.clone();
            snap.signal.encodingLabel = ir.signal_meta.encoding_label.clone();
            snap.signal.overviewCols = ir.signal_meta.overview_buckets_per_channel;
            snap.signal.overviewBuckets.reserve(ir.signal_meta.overview_buckets.size());
            for (keel::usize i = 0u; i < ir.signal_meta.overview_buckets.size(); ++i) {
                const WireSignalOverviewBucket& b = ir.signal_meta.overview_buckets[i];
                snap.signal.overviewBuckets.push_back(guikit::SignalOverviewBucket{
                    .minVal = b.min_val,
                    .maxVal = b.max_val,
                    .rmsVal = keel::max(0.0f, b.rms_val)
                });
            }
            break;
        }
        case numkit::ide::InspectNodeKind::StructScalar:
        case numkit::ide::InspectNodeKind::StructArray:
        case numkit::ide::InspectNodeKind::CellArray:
        default: {
            snap.kind = guikit::inspector::InspectNodeKind::Container;
            snap.viewMask |= InspectViewMask::Container;
            break;
        }
    }

    if (ir.node_kind == numkit::ide::InspectNodeKind::StructArray) {
        const keel::usize nf = ir.fields.size();
        const keel::u64 inferred = (nf > 0u) ? keel::as<keel::u64>(ir.children.size() / nf) : 0u;
        const keel::u64 count = keel::min<keel::u64>(
            keel::max<keel::u64>(ir.self_meta.numel, inferred),
            256u
        );
        snap.children.reserve(keel::as<keel::usize>(count));
        for (keel::u64 i = 0u; i < count; ++i) {
            InspectChildItem item{};
            item.name = keel::format("({})", i + 1u);
            item.step.kind = InspectStepKind::Index;
            item.step.index = i;
            item.kind = guikit::inspector::InspectNodeKind::Container;
            item.dtype = InspectDType::Struct;
            item.typeLabel = keel::String::from("struct");
            item.dimsLabel = keel::String::from("1x1");
            item.preview = keel::format("{} fields", nf);
            item.canDrill = true;
            snap.children.push_back(keel::move(item));
        }
    } else if (ir.node_kind == numkit::ide::InspectNodeKind::CellArray) {
        const keel::u64 count = keel::min<keel::u64>(
            keel::max<keel::u64>(ir.self_meta.numel, ir.children.size()),
            256u
        );
        snap.children.reserve(keel::as<keel::usize>(count));
        for (keel::u64 i = 0u; i < count; ++i) {
            InspectChildItem item{};
            item.name = keel::format("{{{}}}", i + 1u);
            item.step.kind = InspectStepKind::Index;
            item.step.index = i;
            if (i < ir.children.size()) {
                const WorkspaceVarEntry& ce = ir.children[keel::as<keel::usize>(i)];
                item.kind = classifyChildKind(ce);
                item.dtype = toGuikitDType(ce.dtype, ce.kind);
                item.typeLabel = ce.class_name.clone();
                item.dimsLabel = keel::String::from(formatDims(ce.dims.as_ref(), scratch));
                item.preview = ce.preview.clone();
                item.byteSize = ce.bytes;
                item.canDrill = ce.can_drill;
                if (ce.stats.has_basic) {
                    item.hasStats = true;
                    item.minVal = ce.stats.min_val;
                    item.maxVal = ce.stats.max_val;
                    item.meanVal = ce.stats.mean_val;
                }
            } else {
                item.kind = guikit::inspector::InspectNodeKind::Tensor;
                item.canDrill = true;
            }
            snap.children.push_back(keel::move(item));
        }
    } else {
        snap.children.reserve(ir.children.size());
        for (keel::usize i = 0u; i < ir.children.size(); ++i) {
            const WorkspaceVarEntry& ce = ir.children[i];
            InspectChildItem item{};
            keel::StringRef cleanName = ce.name.as_ref();
            while (!cleanName.empty() && cleanName[0] == '/') {
                cleanName = cleanName.substr(1u);
            }
            item.name = keel::String::from(cleanName.empty() ? ce.name.as_ref() : cleanName);
            item.step.kind = InspectStepKind::Child;
            item.step.name = item.name.clone();
            item.kind = classifyChildKind(ce);
            item.dtype = toGuikitDType(ce.dtype, ce.kind);
            item.typeLabel = ce.class_name.clone();
            item.dimsLabel = keel::String::from(formatDims(ce.dims.as_ref(), scratch));
            item.preview = ce.preview.clone();
            item.byteSize = ce.bytes;
            item.canDrill = ce.can_drill;
            if (ce.stats.has_basic) {
                item.hasStats = true;
                item.minVal = ce.stats.min_val;
                item.maxVal = ce.stats.max_val;
                item.meanVal = ce.stats.mean_val;
            }
            snap.children.push_back(keel::move(item));
        }
    }

    return snap;
}

} // namespace

EngineInspectSource::EngineInspectSource(
    EngineSession& session,
    InspectRootKind defaultRootKind
)
    : m_session(session)
    , m_defaultRootKind(defaultRootKind) {}

EngineInspectSource::~EngineInspectSource() noexcept {
    if (m_alive) {
        *m_alive = false;
    }
}

void EngineInspectSource::ClearCache() noexcept {
    m_nodes.clear();
    m_tiles.clear();
    m_stats.clear();
    m_signals.clear();
    ++m_asyncRev;
}

bool EngineInspectSource::Pump() noexcept {
    m_session.poll();
    const keel::u64 wsGen = m_session.workspaceGeneration();
    const keel::u64 fileGen = m_session.dataFileWatcherGeneration();
    bool changed = m_dirty;
    m_dirty = false;
    if (wsGen != m_lastSeenWsGen || fileGen != m_lastSeenFileGen) {
        m_lastSeenWsGen = wsGen;
        m_lastSeenFileGen = fileGen;
        changed = true;
    }
    return changed;
}

keel::u64 EngineInspectSource::Generation() const noexcept {
    return m_asyncRev +
           m_session.workspaceGeneration() * 65537ULL +
           m_session.dataFileWatcherGeneration() * 131071ULL;
}

InspectRoot EngineInspectSource::ResolveRoot(keel::StringRef rootUri) const {
    static constexpr keel::StringRef kVarPrefix = "var://";
    static constexpr keel::StringRef kFilePrefix = "file://";
    if (rootUri.size() >= kVarPrefix.size() &&
        keel::ascii_equals_ignore_case(rootUri.substr(0u, kVarPrefix.size()), kVarPrefix)) {
        return InspectRoot::workspaceVar(rootUri.substr(kVarPrefix.size()));
    }
    if (rootUri.size() >= kFilePrefix.size() &&
        keel::ascii_equals_ignore_case(rootUri.substr(0u, kFilePrefix.size()), kFilePrefix)) {
        return InspectRoot::dataFile(keel::path_normalize(rootUri.substr(kFilePrefix.size())).as_ref());
    }
    if (m_defaultRootKind == InspectRootKind::DataFile ||
        rootUri.contains('/') ||
        rootUri.contains('\\')) {
        return InspectRoot::dataFile(keel::path_normalize(rootUri).as_ref());
    }
    return InspectRoot::workspaceVar(rootUri);
}

keel::Array<InspectStep> EngineInspectSource::ResolveEnginePath(
    const InspectRoot& root,
    keel::ArrayRef<guikit::inspector::InspectStep> gkPath
) const {
    keel::Array<InspectStep> out{};
    out.reserve(gkPath.size());
    for (keel::usize depth = 0u; depth < gkPath.size(); ++depth) {
        const guikit::inspector::InspectStep& gkStep = gkPath[depth];
        InspectStep resolved = toDefaultEngineStep(gkStep, root.isDataFile());

        // Refine step kind (`StructElem` vs `CellElem`, or `ChildNode` vs `Attribute` vs `DecodedView`)
        // from cached parent `InspectPathResponse` when available.
        const keel::String parentKey = guikit::inspector::FormatInspectPathKey(
            root.target.as_ref(),
            keel::ArrayRef<guikit::inspector::InspectStep>(gkPath.data(), depth)
        );
        for (keel::usize i = 0u; i < m_nodes.size(); ++i) {
            if (m_nodes[i].ready && m_nodes[i].key == parentKey) {
                const InspectPathResponse& pir = m_nodes[i].rawResp;
                if (gkStep.kind == guikit::inspector::InspectStepKind::Index) {
                    if (pir.node_kind == InspectNodeKind::StructArray) {
                        resolved.kind = StepKind::StructElem;
                    } else {
                        resolved.kind = StepKind::CellElem;
                    }
                } else {
                    for (keel::usize c = 0u; c < pir.children.size(); ++c) {
                        keel::StringRef cname = pir.children[c].name.as_ref();
                        while (!cname.empty() && cname[0] == '/') {
                            cname = cname.substr(1u);
                        }
                        if (cname == gkStep.name.as_ref() || pir.children[c].name == gkStep.name) {
                            resolved.kind = pir.children[c].step_kind;
                            resolved.field_name = pir.children[c].name.clone();
                            break;
                        }
                    }
                }
                break;
            }
        }
        out.push_back(keel::move(resolved));
    }
    return out;
}

bool EngineInspectSource::QueryNode(
    keel::StringRef rootUri,
    keel::ArrayRef<guikit::inspector::InspectStep> path,
    guikit::inspector::InspectNodeSnapshot& outSnapshot,
    bool& outPending
) {
    outPending = false;
    const InspectRoot root = ResolveRoot(rootUri);
    if (root.empty() || !m_session.isConnected()) {
        outSnapshot = {};
        outSnapshot.ok = false;
        outSnapshot.errorMsg = keel::String::from(
            root.empty() ? "No target selected" : "Engine disconnected"
        );
        return false;
    }

    const keel::u64 targetGen = m_session.inspectTargetGeneration(root);
    const keel::String key = guikit::inspector::FormatInspectPathKey(root.target.as_ref(), path);

    NodeCacheEntry* entry = nullptr;
    for (keel::usize i = 0u; i < m_nodes.size(); ++i) {
        if (m_nodes[i].key == key) {
            entry = &m_nodes[i];
            break;
        }
    }
    if (entry != nullptr && entry->targetGen == targetGen) {
        if (entry->ready) {
            outSnapshot = entry->snapshot.Clone();
            return outSnapshot.ok;
        }
        if (entry->pending) {
            outPending = true;
            return false;
        }
    }

    if (entry == nullptr) {
        if (m_nodes.size() >= 64u) {
            m_nodes.erase(0u);
        }
        NodeCacheEntry fresh{};
        fresh.key = key.clone();
        m_nodes.push_back(keel::move(fresh));
        entry = &m_nodes.back();
    }
    entry->targetGen = targetGen;
    entry->pending = true;
    entry->ready = false;

    InspectPathRequest req{};
    req.root = root.clone();
    req.path = ResolveEnginePath(root, path);
    req.stats_target = InspectStatsTarget::StructAndCell;
    req.stats_scope = VarStatsScope::BasicOnly;

    keel::Arc<bool> alive = m_alive;
    EngineInspectSource* self = this;
    keel::String keyCopy = key.clone();
    InspectRoot rootCopy = root.clone();
    keel::Array<InspectStep> engPathCopy{};
    engPathCopy.reserve(req.path.size());
    for (keel::usize i = 0u; i < req.path.size(); ++i) {
        engPathCopy.push_back(req.path[i].clone());
    }

    const keel::u32 rid = m_session.requestInspect(
        req,
        [alive, self, targetGen,
         keyCopy = keel::move(keyCopy),
         rootCopy = keel::move(rootCopy),
         engPathCopy = keel::move(engPathCopy)](
            keel::u32,
            bool ok,
            InspectPathResponse ir,
            keel::StringRef err
        ) {
            if (!*alive) return;
            for (keel::usize i = 0u; i < self->m_nodes.size(); ++i) {
                if (self->m_nodes[i].key == keyCopy && self->m_nodes[i].targetGen == targetGen) {
                    self->m_nodes[i].pending = false;
                    self->m_nodes[i].ready = true;
                    if (ok) {
                        self->m_nodes[i].snapshot = buildSnapshotFromResponse(
                            rootCopy,
                            engPathCopy.as_ref(),
                            ir
                        );
                        self->m_nodes[i].rawResp = keel::move(ir);
                    } else {
                        self->m_nodes[i].snapshot = {};
                        self->m_nodes[i].snapshot.ok = false;
                        self->m_nodes[i].snapshot.errorMsg = keel::String::from(
                            err.empty() ? keel::StringRef("Failed to inspect target") : err
                        );
                    }
                    ++self->m_asyncRev;
                    self->m_dirty = true;
                    break;
                }
            }
        }
    );
    if (rid == 0u) {
        entry->pending = false;
        return false;
    }
    outPending = true;
    return false;
}

bool EngineInspectSource::QueryTensorTile(
    keel::StringRef rootUri,
    keel::ArrayRef<guikit::inspector::InspectStep> path,
    const guikit::inspector::InspectSliceSpec& slice,
    keel::u64 startRow,
    keel::u64 startCol,
    keel::u32 rowCount,
    keel::u32 colCount,
    guikit::inspector::InspectTensorTile& outTile,
    bool& outPending
) {
    outPending = false;
    const InspectRoot root = ResolveRoot(rootUri);
    if (root.empty() || !m_session.isConnected() || rowCount == 0u || colCount == 0u) {
        return false;
    }

    const keel::u64 targetGen = m_session.inspectTargetGeneration(root);
    const keel::String key = guikit::inspector::FormatInspectPathKey(root.target.as_ref(), path);
    const keel::u64 sliceHash = slice.HashKey();

    TileCacheEntry* entry = nullptr;
    for (keel::usize i = 0u; i < m_tiles.size(); ++i) {
        TileCacheEntry& cand = m_tiles[i];
        if (cand.key == key &&
            cand.sliceHash == sliceHash &&
            cand.startRow == startRow &&
            cand.startCol == startCol &&
            cand.reqRows == rowCount &&
            cand.reqCols == colCount) {
            entry = &cand;
            break;
        }
    }
    if (entry != nullptr && entry->targetGen == targetGen) {
        if (entry->ready) {
            cloneTensorTile(entry->tile, outTile);
            return true;
        }
        if (entry->pending) {
            outPending = true;
            return false;
        }
    }

    if (entry == nullptr) {
        if (m_tiles.size() >= 64u) {
            m_tiles.erase(0u);
        }
        TileCacheEntry fresh{};
        fresh.key = key.clone();
        fresh.sliceHash = sliceHash;
        fresh.startRow = startRow;
        fresh.startCol = startCol;
        fresh.reqRows = rowCount;
        fresh.reqCols = colCount;
        m_tiles.push_back(keel::move(fresh));
        entry = &m_tiles.back();
    }
    entry->targetGen = targetGen;
    entry->pending = true;
    entry->ready = false;

    VarTileRequest req{};
    req.root = root.clone();
    req.path = ResolveEnginePath(root, path);
    req.row0 = startRow;
    req.col0 = startCol;
    req.rows = rowCount;
    req.cols = colCount;
    req.slice = toEngineSliceSpec(slice);

    keel::Arc<bool> alive = m_alive;
    EngineInspectSource* self = this;
    keel::String keyCopy = key.clone();
    const keel::u32 rid = m_session.requestTile(
        req,
        [alive, self, targetGen, sliceHash, startRow, startCol, rowCount, colCount,
         keyCopy = keel::move(keyCopy)](
            keel::u32,
            bool ok,
            VarTileResponse resp,
            keel::StringRef
        ) {
            if (!*alive) return;
            for (keel::usize i = 0u; i < self->m_tiles.size(); ++i) {
                TileCacheEntry& cand = self->m_tiles[i];
                if (cand.key == keyCopy &&
                    cand.targetGen == targetGen &&
                    cand.sliceHash == sliceHash &&
                    cand.startRow == startRow &&
                    cand.startCol == startCol &&
                    cand.reqRows == rowCount &&
                    cand.reqCols == colCount) {
                    cand.pending = false;
                    if (ok) {
                        convertVarTileToGuikit(resp, cand.tile);
                        cand.ready = true;
                    }
                    ++self->m_asyncRev;
                    self->m_dirty = true;
                    break;
                }
            }
        }
    );
    if (rid == 0u) {
        entry->pending = false;
        return false;
    }
    outPending = true;
    return false;
}

bool EngineInspectSource::QueryTensorStats(
    keel::StringRef rootUri,
    keel::ArrayRef<guikit::inspector::InspectStep> path,
    const guikit::inspector::InspectSliceSpec& slice,
    guikit::inspector::InspectTensorStats& outStats,
    bool& outPending
) {
    outPending = false;
    const InspectRoot root = ResolveRoot(rootUri);
    if (root.empty() || !m_session.isConnected()) {
        return false;
    }

    const keel::u64 targetGen = m_session.inspectTargetGeneration(root);
    const keel::String key = guikit::inspector::FormatInspectPathKey(root.target.as_ref(), path);
    const keel::u64 sliceHash = slice.HashKey();

    StatsCacheEntry* entry = nullptr;
    for (keel::usize i = 0u; i < m_stats.size(); ++i) {
        if (m_stats[i].key == key && m_stats[i].sliceHash == sliceHash) {
            entry = &m_stats[i];
            break;
        }
    }
    if (entry != nullptr && entry->targetGen == targetGen) {
        if (entry->ready) {
            outStats = entry->stats;
            return outStats.valid;
        }
        if (entry->pending) {
            outPending = true;
            return false;
        }
    }

    if (entry == nullptr) {
        if (m_stats.size() >= 32u) {
            m_stats.erase(0u);
        }
        StatsCacheEntry fresh{};
        fresh.key = key.clone();
        fresh.sliceHash = sliceHash;
        m_stats.push_back(keel::move(fresh));
        entry = &m_stats.back();
    }
    entry->targetGen = targetGen;
    entry->pending = true;
    entry->ready = false;

    VarStatsRequest req{};
    req.root = root.clone();
    req.path = ResolveEnginePath(root, path);
    req.page = 0;
    req.slice = toEngineSliceSpec(slice);
    req.scope = VarStatsScope::BasicOnly;

    keel::Arc<bool> alive = m_alive;
    EngineInspectSource* self = this;
    keel::String keyCopy = key.clone();
    const keel::u32 rid = m_session.requestStats(
        req,
        [alive, self, targetGen, sliceHash, keyCopy = keel::move(keyCopy)](
            keel::u32,
            bool ok,
            VarStatsResponse resp,
            keel::StringRef
        ) {
            if (!*alive) return;
            for (keel::usize i = 0u; i < self->m_stats.size(); ++i) {
                StatsCacheEntry& cand = self->m_stats[i];
                if (cand.key == keyCopy &&
                    cand.targetGen == targetGen &&
                    cand.sliceHash == sliceHash) {
                    cand.pending = false;
                    cand.ready = true;
                    cand.stats = {};
                    if (ok && resp.stats.has_basic) {
                        cand.stats.valid = true;
                        cand.stats.finiteCount = resp.stats.finite_count;
                        cand.stats.nanCount = resp.stats.has_nan ? 1u : 0u;
                        cand.stats.minVal = resp.stats.min_val;
                        cand.stats.maxVal = resp.stats.max_val;
                        cand.stats.meanVal = resp.stats.mean_val;
                        cand.stats.stdVal = resp.stats.std_val;
                    }
                    ++self->m_asyncRev;
                    self->m_dirty = true;
                    break;
                }
            }
        }
    );
    if (rid == 0u) {
        entry->pending = false;
        return false;
    }
    outPending = true;
    return false;
}

bool EngineInspectSource::QuerySignalWindow(
    keel::StringRef rootUri,
    keel::ArrayRef<guikit::inspector::InspectStep> path,
    keel::u64 startFrame,
    keel::u32 frameCount,
    guikit::inspector::InspectSignalWindow& outWindow,
    bool& outPending
) {
    outPending = false;
    const InspectRoot root = ResolveRoot(rootUri);
    if (root.empty() || !m_session.isConnected() || frameCount == 0u) {
        return false;
    }

    const keel::u64 targetGen = m_session.inspectTargetGeneration(root);
    const keel::String key = guikit::inspector::FormatInspectPathKey(root.target.as_ref(), path);

    SignalCacheEntry* entry = nullptr;
    for (keel::usize i = 0u; i < m_signals.size(); ++i) {
        SignalCacheEntry& cand = m_signals[i];
        if (cand.key == key &&
            cand.startFrame == startFrame &&
            cand.reqFrames == frameCount) {
            entry = &cand;
            break;
        }
    }
    if (entry != nullptr && entry->targetGen == targetGen) {
        if (entry->ready) {
            outWindow.startFrame = entry->window.startFrame;
            outWindow.frameCount = entry->window.frameCount;
            outWindow.channels = entry->window.channels;
            outWindow.planarSamples = entry->window.planarSamples.clone();
            return true;
        }
        if (entry->pending) {
            outPending = true;
            return false;
        }
    }

    if (entry == nullptr) {
        if (m_signals.size() >= 16u) {
            m_signals.erase(0u);
        }
        SignalCacheEntry fresh{};
        fresh.key = key.clone();
        fresh.startFrame = startFrame;
        fresh.reqFrames = frameCount;
        m_signals.push_back(keel::move(fresh));
        entry = &m_signals.back();
    }
    entry->targetGen = targetGen;
    entry->pending = true;
    entry->ready = false;

    GetSignalWindowRequest req{};
    req.root = root.clone();
    req.path = ResolveEnginePath(root, path);
    req.start_frame = startFrame;
    req.frame_count = frameCount;
    req.channel = -1;

    keel::Arc<bool> alive = m_alive;
    EngineInspectSource* self = this;
    keel::String keyCopy = key.clone();
    const keel::u32 rid = m_session.requestSignalWindow(
        req,
        [alive, self, targetGen, startFrame, frameCount, keyCopy = keel::move(keyCopy)](
            keel::u32,
            bool ok,
            GetSignalWindowResponse resp,
            keel::StringRef
        ) {
            if (!*alive) return;
            for (keel::usize i = 0u; i < self->m_signals.size(); ++i) {
                SignalCacheEntry& cand = self->m_signals[i];
                if (cand.key == keyCopy &&
                    cand.targetGen == targetGen &&
                    cand.startFrame == startFrame &&
                    cand.reqFrames == frameCount) {
                    cand.pending = false;
                    if (ok) {
                        cand.window.startFrame = resp.start_frame;
                        cand.window.frameCount = keel::as<keel::u32>(resp.frame_count);
                        cand.window.channels = resp.returned_channels;
                        cand.window.planarSamples = keel::move(resp.planar_samples);
                        cand.ready = true;
                    }
                    ++self->m_asyncRev;
                    self->m_dirty = true;
                    break;
                }
            }
        }
    );
    if (rid == 0u) {
        entry->pending = false;
        return false;
    }
    outPending = true;
    return false;
}

bool EngineInspectSource::QueryImagePlane(
    keel::StringRef rootUri,
    keel::ArrayRef<guikit::inspector::InspectStep> path,
    keel::u32 pageIndex,
    guikit::inspector::InspectImagePlane& outPlane,
    bool& outPending
) {
    keel::discard(rootUri);
    keel::discard(path);
    keel::discard(pageIndex);
    outPlane = {};
    outPending = false;
    return false;
}

bool EngineInspectSource::CommitTensorCell(
    keel::StringRef rootUri,
    keel::ArrayRef<guikit::inspector::InspectStep> path,
    const guikit::inspector::InspectSliceSpec& slice,
    keel::u64 row,
    keel::u64 col,
    keel::StringRef newValueText,
    keel::String& outError
) {
    const InspectRoot root = ResolveRoot(rootUri);
    if (!root.isWorkspaceVar()) {
        outError = keel::String::from("Data files are read-only");
        return false;
    }
    if (!m_session.isConnected()) {
        outError = keel::String::from("Engine disconnected");
        return false;
    }

    WireDType dtype = WireDType::Float64;
    const keel::String key = guikit::inspector::FormatInspectPathKey(root.target.as_ref(), path);
    for (keel::usize i = 0u; i < m_nodes.size(); ++i) {
        if (m_nodes[i].ready && m_nodes[i].key == key) {
            dtype = m_nodes[i].rawResp.self_meta.dtype;
            break;
        }
    }

    MutateVarRequest req{};
    req.kind = MutateKind::SetCellExpr;
    req.root = root.clone();
    req.path = ResolveEnginePath(root, path);
    req.row = row;
    req.col = col;
    req.new_name = formatCellInputToRhs(newValueText, dtype);
    req.slice = toEngineSliceSpec(slice);

    keel::Arc<bool> alive = m_alive;
    EngineInspectSource* self = this;
    const keel::u32 rid = m_session.mutateVar(
        req,
        [alive, self](keel::u32, MutateVarResponse) {
            if (!*alive) return;
            ++self->m_asyncRev;
            self->m_dirty = true;
        }
    );
    if (rid == 0u) {
        outError = keel::String::from("Failed to dispatch cell update");
        return false;
    }
    return true;
}

} // namespace numkit::ide
