// SPDX-License-Identifier: 0BSD
// NumKit Web IDE Service Worker: Cross-Origin Isolation (COOP/COEP/CORP) + Offline Cache.

'use strict';

const BUILD_ID = '__NUMKIT_BUILD_ID__';
const APP_CACHE = 'numkit-app-' + BUILD_ID;
const PKG_CACHE = 'numkit-pkg-v1';

self.addEventListener('install', (event) => {
    event.waitUntil((async () => {
        await caches.open(APP_CACHE);
        const clients = await self.clients.matchAll({ type: 'window', includeUncontrolled: true });
        const hasActiveController = Boolean(self.registration && self.registration.active) && clients.length > 0;
        if (!hasActiveController) {
            await self.skipWaiting();
        }
    })());
});

self.addEventListener('message', (event) => {
    if (!event.data) return;
    if (event.data.type === 'NUMKIT_SKIP_WAITING') {
        self.skipWaiting();
    } else if (event.data.type === 'NUMKIT_GET_BUILD_ID' && event.ports && event.ports[0]) {
        event.ports[0].postMessage({ buildId: BUILD_ID });
    }
});

self.addEventListener('activate', (event) => {
    event.waitUntil((async () => {
        const keys = await caches.keys();
        await Promise.all(
            keys.map((key) => {
                if ((key.startsWith('numkit-app-') || key.startsWith('numkit-wasm-')) && key !== APP_CACHE) {
                    return caches.delete(key);
                }
                return Promise.resolve(false);
            })
        );
        await self.clients.claim();
    })());
});

function isNullBodyStatus(status) {
    return status === 101 || status === 204 || status === 205 || status === 304;
}

function withIsolationHeaders(res, pathname) {
    if (!res || res.status === 0 || res.type === 'opaque' || res.type === 'opaqueredirect') {
        return res;
    }
    const headers = new Headers(res.headers);
    headers.set('Cross-Origin-Opener-Policy', 'same-origin');
    headers.set('Cross-Origin-Embedder-Policy', 'require-corp');
    headers.set('Cross-Origin-Resource-Policy', 'same-origin');
    if (pathname.endsWith('.wasm')) {
        headers.set('Content-Type', 'application/wasm');
    }
    const body = isNullBodyStatus(res.status) ? null : res.body;
    return new Response(body, {
        status: res.status,
        statusText: res.statusText,
        headers: headers
    });
}

function isNetworkFirstPath(request, pathname) {
    if (request.mode === 'navigate') {
        return true;
    }
    return pathname.endsWith('/') ||
           pathname.endsWith('/index.html') ||
           pathname.endsWith('/manifest.webmanifest') ||
           pathname.endsWith('/registry.json') ||
           pathname.endsWith('/index.json');
}

function isCoreStaticAsset(pathname) {
    return pathname.endsWith('.wasm') ||
           pathname.endsWith('.js') ||
           pathname.endsWith('.data') ||
           pathname.endsWith('.png') ||
           pathname.endsWith('.ico') ||
           pathname.endsWith('.svg');
}

async function handlePackageFetch(request, pathname) {
    const cache = await caches.open(PKG_CACHE);
    const cached = await cache.match(request);
    if (cached) {
        return withIsolationHeaders(cached, pathname);
    }
    const netRes = await fetch(request);
    if (netRes && netRes.ok && netRes.status === 200) {
        await cache.put(request, netRes.clone());
    }
    return withIsolationHeaders(netRes, pathname);
}

async function handleNetworkFirst(request, pathname) {
    const cache = await caches.open(APP_CACHE);
    try {
        const netReq = new Request(request, { cache: 'no-cache' });
        const netRes = await fetch(netReq);
        if (netRes && netRes.ok && netRes.status === 200) {
            await cache.put(request, netRes.clone());
        }
        return withIsolationHeaders(netRes, pathname);
    } catch (_err) {
        const cached = await cache.match(request);
        if (cached) {
            return withIsolationHeaders(cached, pathname);
        }
        if (request.mode === 'navigate') {
            const fallbackIndex = await cache.match(new URL('./index.html', self.registration.scope).href) ||
                                  await cache.match(new URL('./', self.registration.scope).href);
            if (fallbackIndex) {
                return withIsolationHeaders(fallbackIndex, '/index.html');
            }
        }
        throw _err;
    }
}

async function handleCacheFirst(request, pathname) {
    const cache = await caches.open(APP_CACHE);
    const cached = await cache.match(request);
    if (cached) {
        return withIsolationHeaders(cached, pathname);
    }
    const netRes = await fetch(request);
    if (netRes && netRes.ok && netRes.status === 200) {
        await cache.put(request, netRes.clone());
    }
    return withIsolationHeaders(netRes, pathname);
}

self.addEventListener('fetch', (event) => {
    const request = event.request;
    if (request.method !== 'GET') {
        return;
    }
    if (request.cache === 'only-if-cached' && request.mode !== 'same-origin') {
        return;
    }
    let url;
    try {
        url = new URL(request.url);
    } catch (_e) {
        return;
    }
    if (url.protocol !== 'http:' && url.protocol !== 'https:') {
        return;
    }
    if (url.origin !== self.location.origin) {
        return;
    }

    const pathname = url.pathname;
    if (pathname === new URL('./sw.js', self.registration.scope).pathname) {
        return;
    }

    if (pathname.endsWith('.nkpkg')) {
        event.respondWith(handlePackageFetch(request, pathname));
        return;
    }
    if (isNetworkFirstPath(request, pathname)) {
        event.respondWith(handleNetworkFirst(request, pathname));
        return;
    }
    if (isCoreStaticAsset(pathname)) {
        event.respondWith(handleCacheFirst(request, pathname));
        return;
    }
    event.respondWith(handleNetworkFirst(request, pathname));
});
