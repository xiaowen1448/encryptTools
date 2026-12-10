#!/usr/bin/env bash
set -euo pipefail
umask 022

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

CONFIG="${CONFIG:-Release}"
RID="${RID:-linux-x64}"
PACKAGE_DEB="${PACKAGE_DEB:-1}"
DIST="${SCRIPT_DIR}/publish/linux"
WORK_DIR="$(mktemp -d "${TMPDIR:-/tmp}/encrypttools-qt.XXXXXX")"
trap 'rm -rf "$WORK_DIR"' EXIT
BUILD_DIR="${WORK_DIR}/build"
APPDIR="${WORK_DIR}/encryptTools_${RID}.AppDir"
PORTABLE_DIR="${WORK_DIR}/encryptTools_${RID}"
ARCHIVE="${WORK_DIR}/encryptTools_${RID}.tar.gz"
ZIP_ARCHIVE="${WORK_DIR}/encryptTools_${RID}.zip"
DEB_FILE="${WORK_DIR}/encryptTools_${RID}.deb"
ICON_SOURCE="${SCRIPT_DIR}/app2.png"
VERSION="$(tr -d '\r\n' < "${SCRIPT_DIR}/VERSION")"

for tool in cmake make; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    echo "[encryptTools] ERROR: $tool not found."
    echo "[encryptTools] Ubuntu/Debian 请先安装构建依赖："
    echo "  sudo apt update"
    echo "  sudo apt install build-essential cmake qt6-base-dev qt6-svg-dev libssl-dev libarchive-dev"
    echo "[encryptTools] 然后重新执行：./build-qt.sh"
    exit 1
  fi
done
if [[ ! -f "$ICON_SOURCE" ]]; then
  echo "[encryptTools] ERROR: icon not found: $ICON_SOURCE"
  exit 1
fi
if [[ -z "$VERSION" ]]; then
  echo "[encryptTools] ERROR: VERSION file is empty."
  exit 1
fi
case "$RID" in
  linux-x64|linux-arm64) ;;
  *) echo "[encryptTools] ERROR: unsupported Linux RID: $RID"; exit 1 ;;
esac
case "$PACKAGE_DEB" in
  0|1) ;;
  *) echo "[encryptTools] ERROR: PACKAGE_DEB must be 0 or 1."; exit 1 ;;
esac

validate_desktop_entry() {
  if command -v desktop-file-validate >/dev/null 2>&1; then
    desktop-file-validate "$1"
  fi
}

write_desktop_entry() {
  local destination="$1" exec_path="$2" icon_value="$3"
  cat > "$destination" <<EOF
[Desktop Entry]
Type=Application
Version=1.0
Name=encryptTools
Comment=Cross-platform file and image encryption workspace
Exec=${exec_path}
TryExec=${exec_path}
Icon=${icon_value}
Terminal=false
Categories=Settings;Security;
Keywords=encrypt;decrypt;password;security;
StartupWMClass=encryptTools
EOF
}

install_app_icons() {
  local icon_root="$1" size target
  for size in 16 24 32 48 64 128 256; do
    target="${icon_root}/hicolor/${size}x${size}/apps"
    mkdir -p "$target"
    if command -v python3 >/dev/null 2>&1 && python3 -c 'import PIL' >/dev/null 2>&1; then
      python3 - "$ICON_SOURCE" "${target}/encryptTools.png" "$size" <<'PY'
import sys
from PIL import Image
Image.open(sys.argv[1]).resize((int(sys.argv[3]), int(sys.argv[3])), Image.Resampling.LANCZOS).save(sys.argv[2])
PY
    elif command -v magick >/dev/null 2>&1; then
      magick "$ICON_SOURCE" -resize "${size}x${size}" "${target}/encryptTools.png"
    elif command -v convert >/dev/null 2>&1; then
      convert "$ICON_SOURCE" -resize "${size}x${size}" "${target}/encryptTools.png"
    else
      cp -f "$ICON_SOURCE" "${target}/encryptTools.png"
    fi
  done
}

make_zip() {
  if command -v zip >/dev/null 2>&1; then
    (cd "$WORK_DIR" && zip -qry "$ZIP_ARCHIVE" "$(basename "$PORTABLE_DIR")")
  elif command -v python3 >/dev/null 2>&1; then
    python3 - "$PORTABLE_DIR" "$ZIP_ARCHIVE" <<'PY'
import os, sys, zipfile
source, destination = sys.argv[1:]
base = os.path.dirname(source)
with zipfile.ZipFile(destination, "w", zipfile.ZIP_DEFLATED) as archive:
    for root, directories, files in os.walk(source):
        directories.sort()
        for name in sorted(files):
            path = os.path.join(root, name)
            archive.write(path, os.path.relpath(path, base))
PY
  else
    echo "[encryptTools] ERROR: ZIP output requires zip or python3."
    exit 1
  fi
}

bundle_portable_runtime() {
  local binary="$1" root="$2" plugins_dir="${3:-}"
  mkdir -p "$root/lib" "$root/plugins"
  cp -f "$binary" "$root/encryptTools"
  cat > "$root/qt.conf" <<'EOF'
[Paths]
Prefix=.
Libraries=lib
Plugins=plugins
EOF
  local libraries=()
  if command -v ldd >/dev/null 2>&1; then
    while IFS= read -r library; do libraries+=("$library"); done < <(
      ldd "$binary" 2>/dev/null | awk '/=> \// {print $3} /^\s*\// {print $1}' | sort -u
    )
  fi
  if [[ -n "$plugins_dir" && -d "$plugins_dir" ]]; then
    for subdir in platforms imageformats iconengines platforminputcontexts platformthemes \
      wayland-shell-integration xcb-gl-integration networkinformation tls styles generic; do
      [[ -d "$plugins_dir/$subdir" ]] && cp -a "$plugins_dir/$subdir" "$root/plugins/"
    done
    while IFS= read -r plugin; do libraries+=("$plugin"); done < <(
      find "$root/plugins" -type f -name '*.so' -print0 | xargs -0 -r ldd 2>/dev/null |
        awk '/=> \// {print $3} /^\s*\// {print $1}' | sort -u
    )
  fi
  for library in "${libraries[@]}"; do
    [[ -f "$library" ]] || continue
    local name
    name="$(basename "$library")"
    case "$name" in
      libc.so.*|libm.so.*|libpthread.so.*|libdl.so.*|librt.so.*|libresolv.so.*|libutil.so.*|ld-linux*.so*|libgcc_s.so.*|libstdc++.so.*) continue ;;
    esac
    cp -Lf "$library" "$root/lib/$name"
  done
  if command -v ldd >/dev/null 2>&1; then
    local runtime_file
    while IFS= read -r -d '' runtime_file; do
      if LD_LIBRARY_PATH="$root/lib" ldd "$runtime_file" 2>/dev/null | grep -q "not found"; then
        echo "[encryptTools] ERROR: unresolved runtime dependency: $runtime_file"
        LD_LIBRARY_PATH="$root/lib" ldd "$runtime_file" 2>/dev/null | grep "not found" >&2
        exit 1
      fi
    done < <({ printf '%s\0' "$root/encryptTools"; \
      find "$root/lib" "$root/plugins" -type f \( -name '*.so' -o -name '*.so.*' \) -print0; })
  fi
  chmod 755 "$root/encryptTools"
  find "$root/lib" "$root/plugins" -type f -exec chmod 755 {} +
}

write_deb_launcher() {
  local destination="$1"
  cat > "$destination" <<'EOF'
#!/bin/sh
HERE="/usr/lib/encryptTools"
export LD_LIBRARY_PATH="$HERE/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export QT_PLUGIN_PATH="$HERE/plugins"
exec "$HERE/encryptTools" "$@"
EOF
  chmod 755 "$destination"
}

find_qt_plugins_dir() {
  local candidate
  if [[ -n "${QT_ROOT_DIR:-}" ]]; then
    for candidate in "$QT_ROOT_DIR/lib/qt6/plugins" "$QT_ROOT_DIR/plugins" "$QT_ROOT_DIR/lib/plugins"; do
      [[ -d "$candidate" ]] && { echo "$candidate"; return 0; }
    done
  fi
  if command -v qmake6 >/dev/null 2>&1; then
    qmake6 -query QT_INSTALL_PLUGINS 2>/dev/null && return 0
  fi
  if command -v qtpaths6 >/dev/null 2>&1; then
    qtpaths6 --query QT_INSTALL_PLUGINS 2>/dev/null && return 0
  fi
  return 1
}

echo "[encryptTools] Configuring Qt6 ${RID}..."
rm -rf "${DIST}/encryptTools_${RID}.AppDir" "${DIST}/encryptTools_${RID}" \
  "${DIST}/encryptTools_${RID}.tar.gz" "${DIST}/encryptTools_${RID}.zip" "${DIST}/encryptTools_${RID}.deb"
mkdir -p "$DIST" "$APPDIR/usr/bin" "$APPDIR/usr/share/applications" "$PORTABLE_DIR"

read -r -a CMAKE_EXTRA_ARGS <<< "${CMAKE_EXTRA_ARGS:-}"
QT_PREFIX_ARGS=()
if [[ -n "${QT_ROOT_DIR:-}" ]]; then
  QT_PREFIX_ARGS+=("-DCMAKE_PREFIX_PATH=${QT_ROOT_DIR}")
fi
cmake -S "${SCRIPT_DIR}/EncryptTools.Qt" -B "$BUILD_DIR" \
  -DCMAKE_BUILD_TYPE="$CONFIG" -DBUILD_TESTING=OFF "${QT_PREFIX_ARGS[@]}" "${CMAKE_EXTRA_ARGS[@]}"
cmake --build "$BUILD_DIR" --parallel

BINARY="${BUILD_DIR}/encryptTools"
[[ -x "$BINARY" ]] || { echo "[encryptTools] ERROR: binary not found."; exit 1; }

cp -f "$BINARY" "$APPDIR/usr/bin/encryptTools"
chmod 755 "$APPDIR/usr/bin/encryptTools"
cat > "$APPDIR/AppRun" <<'EOF'
#!/usr/bin/env bash
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
exec "$HERE/usr/bin/encryptTools" "$@"
EOF
chmod 755 "$APPDIR/AppRun"
write_desktop_entry "$APPDIR/usr/share/applications/encryptTools.desktop" "AppRun" "encryptTools"
validate_desktop_entry "$APPDIR/usr/share/applications/encryptTools.desktop"
install_app_icons "$APPDIR/usr/share/icons"
chmod 644 "$APPDIR/usr/share/applications/encryptTools.desktop"
find "$APPDIR/usr/share/icons/hicolor" -type f -exec chmod 644 {} +
tar -czf "$ARCHIVE" -C "$WORK_DIR" "$(basename "$APPDIR")"

if ! QT_PLUGINS_DIR="$(find_qt_plugins_dir)"; then
  echo "[encryptTools] ERROR: unable to locate Qt6 plugins. Set QT_ROOT_DIR or install qmake6/qtpaths6."
  exit 1
fi
bundle_portable_runtime "$BINARY" "$PORTABLE_DIR" "$QT_PLUGINS_DIR"
cp -f "$ICON_SOURCE" "$PORTABLE_DIR/encryptTools.png"
cat > "$PORTABLE_DIR/README.txt" <<'EOF'
encryptTools Qt6 便携版

运行：
  ./encryptTools

便携版目录可写时，日志和密码文件优先保存在程序目录。
安装版或程序目录不可写时，日志和密码文件保存在用户数据目录的 encryptTools 下。
EOF
chmod 644 "$PORTABLE_DIR/README.txt" "$PORTABLE_DIR/encryptTools.png" "$PORTABLE_DIR/qt.conf"
make_zip

if [[ "$PACKAGE_DEB" == "1" ]]; then
  if ! command -v dpkg-deb >/dev/null 2>&1; then
    echo "[encryptTools] ERROR: dpkg-deb not found."
    exit 1
  fi
  case "$RID" in
    linux-x64) DEB_ARCH="amd64" ;;
    linux-arm64) DEB_ARCH="arm64" ;;
    *) echo "[encryptTools] ERROR: unsupported DEB RID: $RID"; exit 1 ;;
  esac
  PKG_ROOT="${WORK_DIR}/.deb_${RID}"
  DEB_RUNTIME="${PKG_ROOT}/usr/lib/encryptTools"
  mkdir -p "$PKG_ROOT/usr/bin" "$PKG_ROOT/usr/share/applications" "$PKG_ROOT/DEBIAN"
  bundle_portable_runtime "$BINARY" "$DEB_RUNTIME" "$QT_PLUGINS_DIR"
  write_deb_launcher "$PKG_ROOT/usr/bin/encryptTools"
  write_desktop_entry "$PKG_ROOT/usr/share/applications/encryptTools.desktop" "/usr/bin/encryptTools" "/usr/share/icons/hicolor/256x256/apps/encryptTools.png"
  validate_desktop_entry "$PKG_ROOT/usr/share/applications/encryptTools.desktop"
  install_app_icons "$PKG_ROOT/usr/share/icons"
  cat > "$PKG_ROOT/DEBIAN/control" <<EOF
Package: encrypttools
Version: ${VERSION}
Section: utils
Priority: optional
Architecture: ${DEB_ARCH}
Maintainer: xiaowen1448
Depends: libc6, libgcc-s1, libstdc++6
Description: Cross-platform file and image encryption workspace
 Secure file and image encryption tools with a graphical workspace.
EOF
  cat > "$PKG_ROOT/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
if command -v update-desktop-database >/dev/null 2>&1; then
  update-desktop-database /usr/share/applications || true
fi
if command -v gtk-update-icon-cache >/dev/null 2>&1; then
  gtk-update-icon-cache -f -t /usr/share/icons/hicolor || true
fi
exit 0
EOF
  cat > "$PKG_ROOT/DEBIAN/postrm" <<'EOF'
#!/bin/sh
set -e
if [ "$1" = "remove" ] || [ "$1" = "purge" ]; then
  if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database /usr/share/applications || true
  fi
  if command -v gtk-update-icon-cache >/dev/null 2>&1; then
    gtk-update-icon-cache -f -t /usr/share/icons/hicolor || true
  fi
fi
exit 0
EOF
  chmod 755 "$PKG_ROOT" "$PKG_ROOT/DEBIAN" "$PKG_ROOT/usr" "$PKG_ROOT/usr/bin" "$PKG_ROOT/usr/lib" "$PKG_ROOT/usr/lib/encryptTools" "$PKG_ROOT/usr/share" "$PKG_ROOT/usr/share/applications"
  find "$PKG_ROOT" -type d -exec chmod 755 {} +
  find "$PKG_ROOT" -type f -exec chmod 644 {} +
  chmod 755 "$PKG_ROOT/usr/bin/encryptTools" "$PKG_ROOT/usr/lib/encryptTools/encryptTools" \
    "$PKG_ROOT/DEBIAN/postinst" "$PKG_ROOT/DEBIAN/postrm"
  find "$PKG_ROOT/usr/lib/encryptTools/lib" "$PKG_ROOT/usr/lib/encryptTools/plugins" \
    -type f -name '*.so*' -exec chmod 755 {} +
  dpkg-deb --root-owner-group --build "$PKG_ROOT" "$DEB_FILE"
fi

cp -a "$APPDIR" "$PORTABLE_DIR" "$ARCHIVE" "$ZIP_ARCHIVE" "$DIST/"
[[ -f "$DEB_FILE" ]] && cp -f "$DEB_FILE" "${DIST}/$(basename "$DEB_FILE")"
(
  cd "$DIST"
  sha256sum "$(basename "$ARCHIVE")" "$(basename "$ZIP_ARCHIVE")" > SHA256SUMS
  [[ -f "$(basename "$DEB_FILE")" ]] && sha256sum "$(basename "$DEB_FILE")" >> SHA256SUMS
)

echo "[encryptTools] Done."
echo "AppDir: ${DIST}/$(basename "$APPDIR")"
echo "Archive: ${DIST}/$(basename "$ARCHIVE")"
echo "ZIP: ${DIST}/$(basename "$ZIP_ARCHIVE")"
[[ -f "${DIST}/$(basename "$DEB_FILE")" ]] && echo "DEB: ${DIST}/$(basename "$DEB_FILE")"
