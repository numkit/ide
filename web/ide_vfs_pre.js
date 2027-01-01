// SPDX-License-Identifier: 0BSD
// web/ide_vfs_pre.js — Persistent IndexedDB (IDBFS) mounts for NumKit Web IDE.
// Runs before `main()` via `Module['preRun']` + `addRunDependency` so session state,
// theme, layout, open tabs, installed `.nkpkg` packages, and user workspace files
// are restored before frame 0.
(function() {
    var root = (typeof window !== 'undefined') ? window : (typeof globalThis !== 'undefined' ? globalThis : self);

    function reportPhase(label, pct) {
        if (root && typeof root.__numkitReportBootPhase === 'function') {
            root.__numkitReportBootPhase(label, pct);
        }
    }

    var syncTimer = null;
    var syncInFlight = false;
    var syncDirtyAgain = false;

    function runSyncNow() {
        if (typeof FS === 'undefined' || typeof FS.syncfs !== 'function') {
            return;
        }
        if (syncInFlight) {
            syncDirtyAgain = true;
            return;
        }
        syncInFlight = true;
        syncDirtyAgain = false;
        FS.syncfs(false, function() {
            syncInFlight = false;
            if (syncDirtyAgain) {
                syncDirtyAgain = false;
                root.__guikitScheduleIdbfsSync();
            }
        });
    }

    root.__guikitScheduleIdbfsSync = function() {
        if (syncTimer !== null) {
            clearTimeout(syncTimer);
        }
        syncTimer = setTimeout(function() {
            syncTimer = null;
            runSyncNow();
        }, 180);
    };

    root.__numkitFlushIdbfsImmediate = function() {
        if (syncTimer !== null) {
            clearTimeout(syncTimer);
            syncTimer = null;
        }
        runSyncNow();
    };

    if (typeof window !== 'undefined') {
        window.addEventListener('pagehide', root.__numkitFlushIdbfsImmediate);
        window.addEventListener('beforeunload', root.__numkitFlushIdbfsImmediate);
        document.addEventListener('visibilitychange', function() {
            if (document.visibilityState === 'hidden') {
                root.__numkitFlushIdbfsImmediate();
            }
        });
    }

    function ensureDir(path) {
        try {
            FS.mkdirTree(path);
        } catch (e) {}
    }

    function snapshotEmbeddedDir(dirPath, outList) {
        var names = [];
        try {
            names = FS.readdir(dirPath);
        } catch (e) {
            return;
        }
        for (var i = 0; i < names.length; ++i) {
            var name = names[i];
            if (name === '.' || name === '..') continue;
            var full = (dirPath === '/') ? ('/' + name) : (dirPath + '/' + name);
            var st;
            try {
                st = FS.stat(full);
            } catch (e) {
                continue;
            }
            if (FS.isDir(st.mode)) {
                snapshotEmbeddedDir(full, outList);
            } else {
                try {
                    outList.push({ path: full, data: FS.readFile(full) });
                } catch (e) {}
            }
        }
    }

    function removeTree(dirPath) {
        var names = [];
        try {
            names = FS.readdir(dirPath);
        } catch (e) {
            return;
        }
        for (var i = 0; i < names.length; ++i) {
            var name = names[i];
            if (name === '.' || name === '..') continue;
            var full = (dirPath === '/') ? ('/' + name) : (dirPath + '/' + name);
            var st;
            try {
                st = FS.stat(full);
            } catch (e) {
                continue;
            }
            if (FS.isDir(st.mode)) {
                removeTree(full);
            } else {
                try { FS.unlink(full); } catch (e) {}
            }
        }
        try { FS.rmdir(dirPath); } catch (e) {}
    }

    var starterSeededDone = false;

    function seedStarterProjectFiles() {
        if (starterSeededDone || typeof FS === 'undefined') {
            return;
        }
        starterSeededDone = true;

        ensureDir('/home/user/projects');
        ensureDir('/home/user/.config/numkit');
        ensureDir('/home/user/.numkit/modules');

        var builtinRoot = '/.builtin_starter';
        var builtinFiles = [];
        snapshotEmbeddedDir(builtinRoot, builtinFiles);
        if (builtinFiles.length > 0) {
            var markerPath = '/home/user/.config/numkit/seeded_projects.json';
            var seeded = {};
            try {
                var raw = FS.readFile(markerPath, { encoding: 'utf8' });
                var arr = JSON.parse(raw);
                if (Array.isArray(arr)) {
                    for (var k = 0; k < arr.length; ++k) seeded[arr[k]] = true;
                }
            } catch (e) {}

            var needFlush = false;
            var seededChanged = false;
            for (var i = 0; i < builtinFiles.length; ++i) {
                var item = builtinFiles[i];
                var rel = item.path.substring(builtinRoot.length);
                var dst = '/home/user/projects' + rel;
                if (seeded[dst]) continue;
                var exists = false;
                try { FS.stat(dst); exists = true; } catch (e) {}
                if (!exists) {
                    var slash = dst.lastIndexOf('/');
                    if (slash > 0) ensureDir(dst.substring(0, slash));
                    try {
                        FS.writeFile(dst, item.data);
                        needFlush = true;
                    } catch (e) {}
                }
                seeded[dst] = true;
                seededChanged = true;
            }
            if (seededChanged) {
                try {
                    FS.writeFile(markerPath, JSON.stringify(Object.keys(seeded).sort(), null, 2));
                    needFlush = true;
                } catch (e) {}
            }
            removeTree(builtinRoot);
            if (needFlush) root.__guikitScheduleIdbfsSync();
        }
    }

    if (typeof Module !== 'undefined') {
        Module['preRun'] = Module['preRun'] || [];
        Module['preRun'].push(function() {
            if (typeof ENV !== 'undefined') {
                ENV['HOME'] = '/home/user';
            }
            if (typeof FS === 'undefined') {
                return;
            }

            ensureDir('/home/user');

            if (typeof IDBFS === 'undefined') {
                seedStarterProjectFiles();
                return;
            }

            reportPhase('Restoring local home directory...', 88);

            try { FS.mount(IDBFS, {}, '/home/user'); } catch (e) {}

            if (typeof addRunDependency === 'function') {
                addRunDependency('numkit_idbfs_init');
            }
            try {
                FS.syncfs(true, function(/*err*/) {
                    try {
                        seedStarterProjectFiles();
                    } catch (e) {}
                    reportPhase('Initializing WebGL2...', 96);
                    if (typeof removeRunDependency === 'function') {
                        removeRunDependency('numkit_idbfs_init');
                    }
                });
            } catch (e) {
                try {
                    seedStarterProjectFiles();
                } catch (e2) {}
                reportPhase('Initializing WebGL2...', 96);
                if (typeof removeRunDependency === 'function') {
                    removeRunDependency('numkit_idbfs_init');
                }
            }
        });

        var prevOnRuntimeInit = Module['onRuntimeInitialized'];
        Module['onRuntimeInitialized'] = function() {
            try {
                seedStarterProjectFiles();
            } catch (e) {}
            if (typeof prevOnRuntimeInit === 'function') {
                return prevOnRuntimeInit.apply(this, arguments);
            }
        };
    }
})();
