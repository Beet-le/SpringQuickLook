#!/bin/bash
# Packages SpringQuickLook.Qt as a self-contained Linux portable folder + tar.gz.
# Mirrors scripts/pack-portable.ps1 on Windows (dynamic Qt, LGPL-compliant).
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="${BUILD_DIR:-$ROOT/build-linux}"
EXE="$BUILD/SpringQuickLook.Qt"

if [ ! -x "$EXE" ]; then
    echo "Executable missing, building first..."
    bash "$(dirname "$0")/build-linux.sh"
fi

DIST="$ROOT/dist/SpringQuickLook.Qt-portable-linux"
rm -rf "$DIST"
mkdir -p "$DIST/lib" "$DIST/plugins"

# Core binaries
cp "$EXE" "$DIST/"

# pdfium runtime (same layout as Windows: next to the executable)
PDFIUM=""
for cand in "$ROOT/third_party/pdfium/libpdfium.so" \
            "$HOME/dl/pdfium/lib/libpdfium.so" \
            "/usr/lib/libpdfium.so" \
            "/usr/local/lib/libpdfium.so"; do
    if [ -f "$cand" ]; then
        PDFIUM="$cand"
        cp "$cand" "$DIST/libpdfium.so"
        break
    fi
done
if [ -z "$PDFIUM" ]; then
    echo "libpdfium.so not found (put it in third_party/pdfium/)" >&2
    exit 1
fi

# bsdtar (libarchive) lists 7z/rar/cab/... archives like the Windows build.
if [ -x /usr/bin/bsdtar ]; then
    cp /usr/bin/bsdtar "$DIST/bsdtar"
fi

# Portable mode marker (settings live in UserData/ next to the exe)
touch "$DIST/portable.lock"

# Qt plugins: platform backends, image formats, icon engines, multimedia
# backends and (when present) Wayland integration plugins.
PLUGIN_ROOT=""
for cand in "$(qmake6 -query QT_INSTALL_PLUGINS 2>/dev/null || true)" \
            /usr/lib/x86_64-linux-gnu/qt6/plugins \
            /usr/lib/qt6/plugins; do
    if [ -n "$cand" ] && [ -d "$cand" ]; then
        PLUGIN_ROOT="$cand"
        break
    fi
done
if [ -z "$PLUGIN_ROOT" ]; then
    echo "Qt plugin directory not found" >&2
    exit 1
fi
for dir in platforms imageformats iconengines xcbglintegrations \
           multimedia tls networkinformation platforminputcontexts \
           wayland-decoration-client wayland-graphics-integration-client \
           wayland-shell-integration; do
    if [ -d "$PLUGIN_ROOT/$dir" ]; then
        cp -r "$PLUGIN_ROOT/$dir" "$DIST/plugins/"
    fi
done

# qt.conf points Qt at the bundled plugin directory (relative to the exe).
# Data/Translations/LibraryExecutables/Resources are only needed for
# Qt WebEngine; harmless otherwise.
QTCONF="[Paths]
Prefix = .
Plugins = plugins
Data = .
Translations = translations
LibraryExecutables = libexec
Resources = resources
"
printf '%s\n' "$QTCONF" > "$DIST/qt.conf"

# Qt WebEngine runtime (resources + locales + helper process) when the
# executable was linked against Qt6WebEngine.
HAS_WEBENGINE=0
if ldd "$EXE" 2>/dev/null | grep -q 'libQt6WebEngine'; then
    HAS_WEBENGINE=1
    QTDATA="$(qmake6 -query QT_INSTALL_DATA 2>/dev/null || true)"
    QTLIBEXECS="$(qmake6 -query QT_INSTALL_LIBEXECS 2>/dev/null || true)"
    QTTRANS="$(qmake6 -query QT_INSTALL_TRANSLATIONS 2>/dev/null || true)"

    RES_SRC=""
    for cand in "$QTDATA/resources" /usr/share/qt6/resources \
                /usr/lib/x86_64-linux-gnu/qt6/resources; do
        if [ -f "$cand/qtwebengine_resources.pak" ]; then
            RES_SRC="$cand"
            break
        fi
    done
    if [ -n "$RES_SRC" ]; then
        mkdir -p "$DIST/resources"
        cp -L "$RES_SRC"/*.pak "$RES_SRC"/icudtl.dat "$DIST/resources/" 2>/dev/null || true
        [ -f "$RES_SRC/v8_context_snapshot.bin" ] && \
            cp -L "$RES_SRC/v8_context_snapshot.bin" "$DIST/resources/"
    else
        echo "Qt WebEngine resources not found; HTML preview falls back to QTextBrowser" >&2
    fi

    LOC_SRC=""
    for cand in "$QTTRANS/qtwebengine_locales" /usr/share/qt6/translations/qtwebengine_locales; do
        if [ -d "$cand" ]; then
            LOC_SRC="$cand"
            break
        fi
    done
    if [ -n "$LOC_SRC" ]; then
        mkdir -p "$DIST/translations"
        cp -r "$LOC_SRC" "$DIST/translations/"
    fi

    PROC_SRC=""
    for cand in "$QTLIBEXECS/QtWebEngineProcess" \
                /usr/lib/qt6/libexec/QtWebEngineProcess \
                /usr/lib/x86_64-linux-gnu/qt6/libexec/QtWebEngineProcess \
                /usr/libexec/qt6/QtWebEngineProcess; do
        if [ -x "$cand" ]; then
            PROC_SRC="$cand"
            break
        fi
    done
    if [ -n "$PROC_SRC" ]; then
        mkdir -p "$DIST/libexec"
        cp -L "$PROC_SRC" "$DIST/libexec/QtWebEngineProcess"
        chmod +x "$DIST/libexec/QtWebEngineProcess"
    else
        echo "QtWebEngineProcess helper not found" >&2
    fi
fi

# Collect non-system shared library dependencies recursively.
# Base system libraries (glibc/libstdc++/GPU/X11 core) stay on the host.
EXCLUDE='ld-linux|/libc\.so|/libm\.so|/libdl\.so|/libpthread\.so|/librt\.so|libstdc\+\+\.so|libgcc_s\.so|libGL\.so|libGLX\.so|libEGL\.so|libGLdispatch\.so|libOpenGL\.so|libdrm\.so|libX11\.so|libxcb\.so|libOpenGLES\.so'
declare -A SEEN
queue=("$DIST/SpringQuickLook.Qt")
for p in "$DIST"/plugins/*/*.so; do
    [ -f "$p" ] && queue+=("$p")
done
for extra in "$DIST/bsdtar" "$DIST/libexec/QtWebEngineProcess"; do
    [ -f "$extra" ] && queue+=("$extra")
done
while [ "${#queue[@]}" -gt 0 ]; do
    f="${queue[0]}"
    queue=("${queue[@]:1}")
    while read -r dep; do
        [ -z "$dep" ] && continue
        base="$(basename "$dep")"
        if echo "$dep" | grep -Eq "$EXCLUDE"; then
            continue
        fi
        if [ -n "${SEEN[$base]:-}" ]; then
            continue
        fi
        SEEN[$base]=1
        cp -L "$dep" "$DIST/lib/$base"
        queue+=("$DIST/lib/$base")
    done < <(ldd "$f" 2>/dev/null | grep -oE '/[^ ()]+\.so[0-9.]*' | sort -u)
done

# Launcher that wires LD_LIBRARY_PATH to the bundled libraries and points
# Qt WebEngine at its bundled helper process.
cat > "$DIST/SpringQuickLook.sh" <<'EOF'
#!/bin/bash
DIR="$(cd "$(dirname "$0")" && pwd)"
export LD_LIBRARY_PATH="$DIR/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
if [ -x "$DIR/libexec/QtWebEngineProcess" ]; then
    export QTWEBENGINEPROCESS_PATH="$DIR/libexec/QtWebEngineProcess"
    export QTWEBENGINE_RESOURCES_PATH="$DIR/resources"
    export QTWEBENGINE_LOCALES_PATH="$DIR/translations/qtwebengine_locales"
    # Local preview content only; the Chromium sandbox often cannot start on
    # AppArmor-restricted distributions (Ubuntu 24.04+).
    export QTWEBENGINE_DISABLE_SANDBOX="${QTWEBENGINE_DISABLE_SANDBOX:-1}"
fi
exec "$DIR/SpringQuickLook.Qt" "$@"
EOF
chmod +x "$DIST/SpringQuickLook.sh"

lib_count=$(find "$DIST/lib" -type f | wc -l)
size=$(du -sm "$DIST" | cut -f1)
echo "Portable package: $DIST"
echo "Bundled libraries: $lib_count, webengine: $HAS_WEBENGINE, total size: ${size} MB"

tar -czf "$ROOT/dist/SpringQuickLook.Qt-portable-linux.tar.gz" -C "$ROOT/dist" \
    "$(basename "$DIST")"
echo "Archive: $ROOT/dist/SpringQuickLook.Qt-portable-linux.tar.gz ($(du -sm "$ROOT/dist/SpringQuickLook.Qt-portable-linux.tar.gz" | cut -f1) MB)"
