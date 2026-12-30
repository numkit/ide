#include <numkit/ide/views/widgets/figure/html_fallback_server.hpp>

#include <keel/format.h>
#include <keel/fs.h>
#include <keel/hash.h>
#include <keel/json.h>
#include <keel/number.h>
#include <keel/sync.h>
#include <keel/time.h>
#include <keel/utf8.h>
#include <keel/http.h>

namespace numkit::ide {

namespace {

[[nodiscard]] keel::StringRef guessMimeType(keel::StringRef path) noexcept {
    const keel::StringRef ext = keel::path_extension(path);
    if (keel::ascii_equals_ignore_case(ext, ".html") || keel::ascii_equals_ignore_case(ext, ".htm")) {
        return "text/html; charset=utf-8";
    }
    if (keel::ascii_equals_ignore_case(ext, ".js") || keel::ascii_equals_ignore_case(ext, ".mjs")) {
        return "text/javascript; charset=utf-8";
    }
    if (keel::ascii_equals_ignore_case(ext, ".css")) {
        return "text/css; charset=utf-8";
    }
    if (keel::ascii_equals_ignore_case(ext, ".json")) {
        return "application/json; charset=utf-8";
    }
    if (keel::ascii_equals_ignore_case(ext, ".svg")) {
        return "image/svg+xml";
    }
    if (keel::ascii_equals_ignore_case(ext, ".png")) {
        return "image/png";
    }
    if (keel::ascii_equals_ignore_case(ext, ".jpg") || keel::ascii_equals_ignore_case(ext, ".jpeg")) {
        return "image/jpeg";
    }
    if (keel::ascii_equals_ignore_case(ext, ".woff2")) {
        return "font/woff2";
    }
    return "application/octet-stream";
}

[[nodiscard]] bool isSafeRelativeSubpath(keel::StringRef rel) noexcept {
    if (rel.empty() || rel.starts_with("/") || rel.starts_with("\\")) return false;
    if (rel.find("..") != keel::StringRef::npos || rel.find(':') != keel::StringRef::npos) return false;
    return true;
}

[[nodiscard]] keel::String buildInjectedBridgeScript(keel::StringRef token, keel::u64 surface_id) {
    return keel::format(
        "<script>(function(){{"
        "if(window.__guikitFallbackInstalled)return;"
        "window.__guikitFallbackInstalled=true;"
        "const base='/{}/api';const sid='{}';"
        "const listeners=Object.create(null);let curData=null;let suppress=false;let lastSeq=0;"
        "function emit(t,ev){{const a=listeners[t];if(!a)return;for(let i=0;i<a.length;++i){{try{{a[i](ev);}}catch(e){{console.error(e);}}}}}}"
        "function postIn(obj){{fetch(base+'/in?sid='+sid,{{method:'POST',headers:{{'Content-Type':'application/json'}},body:JSON.stringify(obj)}}).catch(function(){{}});}}"
        "const comp={{"
        "addEventListener:function(t,fn){{if(typeof fn!=='function')return;(listeners[t]||(listeners[t]=[])).push(fn);}},"
        "removeEventListener:function(t,fn){{const a=listeners[t];if(!a)return;const k=a.indexOf(fn);if(k>=0)a.splice(k,1);}},"
        "sendEventToMATLAB:function(name,data){{postIn({{kind:'event',name:String(name||''),data:(data===undefined?null:data)}});}},"
        "get Data(){{return curData;}},"
        "set Data(v){{curData=v;if(!suppress){{postIn({{kind:'data',data:(v===undefined?null:v)}});emit('DataChanged',{{Data:curData}});}}}}"
        "}};"
        "window.__guikitHtmlComponent=comp;"
        "function poll(){{"
        "fetch(base+'/out?sid='+sid+'&after='+lastSeq).then(function(r){{return r.json();}}).then(function(p){{"
        "if(p&&p.hasData){{suppress=true;curData=p.data;suppress=false;emit('DataChanged',{{Data:curData}});}}"
        "if(p&&Array.isArray(p.events)){{for(let i=0;i<p.events.length;++i){{const e=p.events[i];if(e.seq>lastSeq)lastSeq=e.seq;emit(e.name,{{Name:e.name,Data:e.data}});}}}}"
        "}}).catch(function(){{}}).finally(function(){{setTimeout(poll,45);}});"
        "}}"
        "function boot(){{if(typeof window.setup==='function'){{try{{window.setup(comp);}}catch(e){{console.error(e);}}}}poll();}}"
        "if(document.readyState==='loading')document.addEventListener('DOMContentLoaded',boot,{{once:true}});else setTimeout(boot,0);"
        "}})();</script>",
        token,
        surface_id
    );
}

} // namespace

struct HtmlFallbackServer::Impl {
    struct SurfaceSlot {
        keel::u64 surface_id = 0u;
        keel::i32 fig_node_id = -1;
        keel::i32 node_id = -1;
        keel::String html_source{};
        keel::String base_dir{};
        keel::String entry_name{};
        keel::String data_json{};
        keel::String last_sent_data_json{};
        keel::Array<WireUiHtmlEvent> events{};
    };

    keel::Mutex mutex{};
    keel::http::HttpServer server{};
    keel::String token{};
    bool started = false;
    bool start_failed = false;
    keel::Array<SurfaceSlot> slots{};
    keel::Array<guikit::plot::UiEventPayload> incoming{};

    bool ensureStarted() {
        if (started) return server.is_running();
        if (start_failed) return false;

        const keel::u64 t0 = keel::hash_u64(keel::monotonic_ns() ^ reinterpret_cast<keel::usize>(this));
        const keel::u64 t1 = keel::hash_u64(t0 ^ 0x9e3779b97f4a7c15ULL);
        token = keel::format("{:016x}{:016x}", t0, t1);

        keel::http::HttpServerConfig cfg{};
        cfg.bind_host = keel::String::from("127.0.0.1");
        cfg.port = 0u;
        cfg.max_clients = 16u;
        cfg.io_timeout_ms = 5000u;

        Impl* self = this;
        auto srv_res = keel::http::HttpServer::create(
            cfg,
            [self](const keel::http::HttpServerRequest& req, keel::http::HttpServerResponse& resp) {
                self->handleHttp(req, resp);
            }
        );
        if (srv_res.is_err()) {
            start_failed = true;
            return false;
        }
        server = keel::move(srv_res.value());
        if (server.start().is_err()) {
            start_failed = true;
            return false;
        }
        started = true;
        return true;
    }

    SurfaceSlot* findSlotLocked(keel::u64 sid) noexcept {
        for (keel::usize i = 0u; i < slots.size(); ++i) {
            if (slots[i].surface_id == sid) return &slots[i];
        }
        return nullptr;
    }

    void handleHttp(const keel::http::HttpServerRequest& req, keel::http::HttpServerResponse& resp) {
        const keel::String prefix = keel::format("/{}/", token);
        if (!req.path.as_ref().starts_with(prefix.as_ref())) {
            resp.status_code = 403;
            resp.set_text("Forbidden");
            return;
        }
        const keel::StringRef tail = req.path.as_ref().substr(prefix.size());

        if (tail == "api/out" && req.method == keel::http::HttpMethod::Get) {
            const auto params = keel::http::parse_query_string(req.query.as_ref());
            keel::u64 sid = 0u;
            keel::u64 after = 0u;
            for (keel::usize i = 0u; i < params.size(); ++i) {
                if (params[i].key.as_ref() == "sid") {
                    if (auto p = keel::parse_u64(params[i].value.as_ref()); p.is_ok()) sid = p.value();
                } else if (params[i].key.as_ref() == "after") {
                    if (auto p = keel::parse_u64(params[i].value.as_ref()); p.is_ok()) after = p.value();
                }
            }
            keel::String body;
            keel::json::Writer w(body, keel::json::WriteOptions::compact());
            w.begin_object();
            {
                keel::LockGuard<keel::Mutex> lock(mutex);
                SurfaceSlot* slot = findSlotLocked(sid);
                if (slot != nullptr) {
                    const bool send_data = !slot->data_json.empty() &&
                                           (after == 0u || slot->data_json != slot->last_sent_data_json);
                    if (send_data) {
                        slot->last_sent_data_json = slot->data_json.clone();
                        w.key("hasData");
                        w.bool_value(true);
                        w.key("data");
                        w.raw_json(slot->data_json.as_ref());
                    } else {
                        w.key("hasData");
                        w.bool_value(false);
                    }
                    w.key("events");
                    w.begin_array();
                    for (keel::usize i = 0u; i < slot->events.size(); ++i) {
                        if (slot->events[i].seq <= after) continue;
                        w.begin_object();
                        w.key("seq");
                        w.uint_value(slot->events[i].seq);
                        w.key("name");
                        w.string_value(slot->events[i].name.as_ref());
                        w.key("data");
                        w.raw_json(slot->events[i].data_json.empty()
                            ? keel::StringRef("null")
                            : slot->events[i].data_json.as_ref());
                        w.end_object();
                    }
                    w.end_array();
                }
            }
            w.end_object();
            w.finish();
            resp.set_header("Cache-Control", "no-store");
            resp.set_json(body.as_ref());
            return;
        }

        if (tail == "api/in" && req.method == keel::http::HttpMethod::Post) {
            const auto params = keel::http::parse_query_string(req.query.as_ref());
            keel::u64 sid = 0u;
            for (keel::usize i = 0u; i < params.size(); ++i) {
                if (params[i].key.as_ref() == "sid") {
                    if (auto p = keel::parse_u64(params[i].value.as_ref()); p.is_ok()) sid = p.value();
                }
            }
            auto doc_res = keel::json::parse(req.body_as_text());
            if (doc_res.is_ok()) {
                const keel::json::ValueView root = doc_res.value().root();
                if (root.is_object()) {
                    const keel::StringRef kind = root["kind"].str_or("");
                    keel::LockGuard<keel::Mutex> lock(mutex);
                    if (const SurfaceSlot* slot = findSlotLocked(sid); slot != nullptr) {
                        guikit::plot::UiEventPayload ev;
                        ev.figNodeId = slot->fig_node_id;
                        ev.nodeId = slot->node_id;
                        const keel::json::ValueView data_ref = root["data"];
                        const keel::String data_json = data_ref.exists()
                            ? keel::json::to_string(data_ref, keel::json::WriteOptions::compact())
                            : keel::String::from("null");
                        if (kind == "data") {
                            ev.kind = guikit::plot::UiEventKind::HtmlDataChanged;
                            ev.jsonVal = data_json.clone();
                            incoming.push_back(keel::move(ev));
                        } else if (kind == "event") {
                            ev.kind = guikit::plot::UiEventKind::HtmlEvent;
                            ev.textVal = keel::String::from(root["name"].str_or(""));
                            ev.jsonVal = data_json.clone();
                            if (!ev.textVal.empty()) {
                                incoming.push_back(keel::move(ev));
                            }
                        }
                    }
                }
            }
            resp.set_json("{\"ok\":true}");
            return;
        }

        if (tail.starts_with("s/")) {
            const keel::StringRef rest = tail.substr(2u);
            const keel::usize slash = rest.find('/');
            if (slash == keel::StringRef::npos) {
                resp.status_code = 404;
                resp.set_text("Not Found");
                return;
            }
            const auto sid_res = keel::parse_u64(rest.substr(0u, slash));
            const keel::StringRef rel_path = rest.substr(slash + 1u);
            if (sid_res.is_err() || !isSafeRelativeSubpath(rel_path)) {
                resp.status_code = 400;
                resp.set_text("Bad Request");
                return;
            }

            keel::String html_src;
            keel::String base_dir;
            keel::String entry_name;
            {
                keel::LockGuard<keel::Mutex> lock(mutex);
                if (const SurfaceSlot* slot = findSlotLocked(sid_res.value()); slot != nullptr) {
                    html_src = slot->html_source.clone();
                    base_dir = slot->base_dir.clone();
                    entry_name = slot->entry_name.clone();
                }
            }
            if (html_src.empty()) {
                resp.status_code = 404;
                resp.set_text("Surface Not Found");
                return;
            }

            const keel::String bridge = buildInjectedBridgeScript(token.as_ref(), sid_res.value());
            if (rel_path == entry_name.as_ref()) {
                keel::String html_body;
                if (html_src.as_ref().trim().starts_with("<")) {
                    html_body = html_src.clone();
                } else if (auto bytes = keel::fs_read_file(html_src.as_ref()); bytes.is_ok()) {
                    html_body = keel::String::from(keel::StringRef(
                        reinterpret_cast<const char*>(bytes.value().data()),
                        bytes.value().size()
                    ));
                }
                if (html_body.empty()) {
                    resp.status_code = 404;
                    resp.set_text("HTML Source Not Found");
                    return;
                }
                keel::String patched;
                patched.reserve(html_body.size() + bridge.size() + 16u);
                const keel::usize head_pos = html_body.as_ref().find("<head>");
                if (head_pos != keel::StringRef::npos) {
                    patched.append(html_body.as_ref().substr(0u, head_pos + 6u));
                    patched.append(bridge.as_ref());
                    patched.append(html_body.as_ref().substr(head_pos + 6u));
                } else {
                    patched.append(bridge.as_ref());
                    patched.append(html_body.as_ref());
                }
                resp.set_header("Cache-Control", "no-store");
                resp.set_text(patched.as_ref(), "text/html; charset=utf-8");
                return;
            }

            if (!base_dir.empty()) {
                const keel::String disk_path = keel::path_join(base_dir.as_ref(), rel_path);
                if (auto bytes = keel::fs_read_file(disk_path.as_ref()); bytes.is_ok()) {
                    resp.set_bytes(bytes.value().as_ref(), guessMimeType(rel_path));
                    return;
                }
            }
        }

        resp.status_code = 404;
        resp.set_text("Not Found");
    }
};

HtmlFallbackServer::HtmlFallbackServer() : m_impl(keel::make_unique<Impl>()) {}
HtmlFallbackServer::~HtmlFallbackServer() noexcept = default;

void HtmlFallbackServer::syncSceneAndInjectUrls(
    const FigureViewResponse& wire,
    guikit::plot::FigureSceneView& scene,
    keel::Arena& arena
) {
    if (!m_impl) return;
    bool any_html = false;
    for (keel::usize i = 0u; i < scene.uiNodes.size(); ++i) {
        if (scene.uiNodes[i].kind == guikit::plot::UiWidgetKind::Html && scene.uiNodes[i].visible) {
            any_html = true;
            break;
        }
    }
    if (!any_html || !m_impl->ensureStarted()) return;

    auto mutable_nodes = arena.alloc_slice<guikit::plot::UiNodeView>(scene.uiNodes.size());
    for (keel::usize i = 0u; i < scene.uiNodes.size(); ++i) {
        mutable_nodes[i] = scene.uiNodes[i];
    }

    const keel::u16 port = m_impl->server.port();
    keel::LockGuard<keel::Mutex> lock(m_impl->mutex);
    for (keel::usize i = 0u; i < mutable_nodes.size() && i < wire.ui_nodes.size(); ++i) {
        guikit::plot::UiNodeView& u = mutable_nodes[i];
        if (u.kind != guikit::plot::UiWidgetKind::Html || !u.visible) continue;
        const WireUiNodeData& wu = wire.ui_nodes[i];
        const keel::StringRef raw_src = !wu.html_source.empty() ? wu.html_source.as_ref() : wu.text.as_ref();
        if (raw_src.empty() ||
            raw_src.starts_with_ignore_ascii_case("http://") ||
            raw_src.starts_with_ignore_ascii_case("https://")) {
            continue;
        }

        const keel::u64 sid =
            (keel::as<keel::u64>(keel::as<keel::u32>(wire.fig_node_id)) << 32u) |
            keel::as<keel::u32>(u.nodeId);
        Impl::SurfaceSlot* slot = m_impl->findSlotLocked(sid);
        if (slot == nullptr) {
            m_impl->slots.push_back(Impl::SurfaceSlot{});
            slot = &m_impl->slots.back();
            slot->surface_id = sid;
        }
        slot->fig_node_id = wire.fig_node_id;
        slot->node_id = u.nodeId;
        slot->html_source = keel::String::from(raw_src);
        if (raw_src.trim().starts_with("<")) {
            slot->base_dir.clear();
            slot->entry_name = keel::String::from("index.html");
        } else {
            slot->base_dir = keel::String::from(keel::path_dirname(raw_src));
            const keel::StringRef base = keel::path_basename(raw_src);
            slot->entry_name = keel::String::from(base.empty() ? keel::StringRef("index.html") : base);
        }
        slot->data_json = wu.html_data_json.clone();
        for (keel::usize k = 0u; k < wu.html_events.size(); ++k) {
            const keel::u64 seq = wu.html_events[k].seq;
            bool exists = false;
            for (keel::usize m = 0u; m < slot->events.size(); ++m) {
                if (slot->events[m].seq == seq) { exists = true; break; }
            }
            if (!exists) {
                if (slot->events.size() >= 128u) {
                    slot->events.erase(0u);
                }
                WireUiHtmlEvent copy;
                copy.seq = seq;
                copy.name = wu.html_events[k].name.clone();
                copy.data_json = wu.html_events[k].data_json.clone();
                slot->events.push_back(keel::move(copy));
            }
        }

        u.url = keel::format_arena(
            arena,
            "http://127.0.0.1:{}/{}/s/{}/{}",
            port,
            m_impl->token,
            sid,
            slot->entry_name
        );
    }
    scene.uiNodes = keel::ArrayRef<guikit::plot::UiNodeView>(mutable_nodes.data(), mutable_nodes.size());
}

void HtmlFallbackServer::drainIncomingEvents(keel::Array<guikit::plot::UiEventPayload>& out_events) {
    if (!m_impl || !m_impl->started) return;
    keel::LockGuard<keel::Mutex> lock(m_impl->mutex);
    for (keel::usize i = 0u; i < m_impl->incoming.size(); ++i) {
        out_events.push_back(keel::move(m_impl->incoming[i]));
    }
    m_impl->incoming.clear();
}

} // namespace numkit::ide
