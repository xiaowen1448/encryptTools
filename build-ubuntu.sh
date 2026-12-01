#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

CONFIG="${CONFIG:-Release}"
RID="${RID:-linux-x64}"
SELF_CONTAINED="${SELF_CONTAINED:-true}"
PACKAGE_DEB="${PACKAGE_DEB:-1}"
DIST="${SCRIPT_DIR}/publish/linux"
PUBLISH_DIR="${DIST}/.publish_${RID}"
APPDIR="${DIST}/encryptTools_${RID}.AppDir"
GCM_DIR="${DIST}/encryptTools_gcm_${RID}"
ARCHIVE="${DIST}/encryptTools_${RID}.tar.gz"
DESKTOP_PROJ="${SCRIPT_DIR}/EncryptTools.Desktop/EncryptTools.Desktop.csproj"
GCM_PROJ="${SCRIPT_DIR}/EncryptTools.GcmCli/EncryptTools.GcmCli.csproj"

if ! command -v dotnet >/dev/null 2>&1; then
  echo "[encryptTools] ERROR: dotnet SDK not found. Install .NET 8 SDK."
  exit 1
fi

echo "[encryptTools] Publishing Desktop (${RID}, self-contained=${SELF_CONTAINED})..."
rm -rf "$PUBLISH_DIR" "$APPDIR" "$GCM_DIR" "$ARCHIVE"
mkdir -p "$PUBLISH_DIR" "$APPDIR/usr/bin" "$APPDIR/usr/share/applications" "$APPDIR/usr/share/icons/hicolor/256x256/apps" "$GCM_DIR"

dotnet publish "$DESKTOP_PROJ" \
  -c "$CONFIG" -r "$RID" -f net8.0 \
  --self-contained "$SELF_CONTAINED" \
  -o "$PUBLISH_DIR" \
  /p:PublishSingleFile=true \
  /p:IncludeNativeLibrariesForSelfExtract=true \
  /p:DebugType=None /p:DebugSymbols=false

cp -a "$PUBLISH_DIR/." "$APPDIR/usr/bin/"
chmod +x "$APPDIR/usr/bin/encryptTools"

cat > "$APPDIR/AppRun" <<'EOF'
#!/usr/bin/env bash
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
exec "$HERE/usr/bin/encryptTools" "$@"
EOF
chmod +x "$APPDIR/AppRun"

cat > "$APPDIR/usr/share/applications/encryptTools.desktop" <<'EOF'
[Desktop Entry]
Name=encryptTools
Comment=Cross-platform file and image encryption workspace
Exec=encryptTools
Icon=encryptTools
Type=Application
Categories=Utility;Security;
Terminal=false
EOF

if [[ -f "$SCRIPT_DIR/app2.png" ]]; then
  cp -f "$SCRIPT_DIR/app2.png" "$APPDIR/usr/share/icons/hicolor/256x256/apps/encryptTools.png"
fi

tar -czf "$ARCHIVE" -C "$DIST" "$(basename "$APPDIR")"

dotnet publish "$GCM_PROJ" \
  -c "$CONFIG" -r "$RID" -f net8.0 \
  --self-contained "$SELF_CONTAINED" \
  -o "$GCM_DIR" \
  /p:PublishSingleFile=true \
  /p:IncludeNativeLibrariesForSelfExtract=true \
  /p:DebugType=None /p:DebugSymbols=false

if [[ "$PACKAGE_DEB" == "1" ]] && command -v dpkg-deb >/dev/null 2>&1; then
  case "$RID" in
    linux-x64) DEB_ARCH="amd64" ;;
    linux-arm64) DEB_ARCH="arm64" ;;
    *) DEB_ARCH="" ;;
  esac
  if [[ -n "$DEB_ARCH" ]]; then
    PKG_ROOT="${DIST}/.deb_${RID}"
    rm -rf "$PKG_ROOT"
    mkdir -p "$PKG_ROOT/usr/lib/encryptTools" "$PKG_ROOT/usr/bin" "$PKG_ROOT/usr/share/applications" "$PKG_ROOT/usr/share/icons/hicolor/256x256/apps" "$PKG_ROOT/DEBIAN"
    cp -a "$PUBLISH_DIR/." "$PKG_ROOT/usr/lib/encryptTools/"
    cp -f "$GCM_DIR/EncryptTools.GcmCli" "$PKG_ROOT/usr/lib/encryptTools/EncryptTools.GcmCli"
    chmod +x "$PKG_ROOT/usr/lib/encryptTools/EncryptTools.GcmCli"
    ln -sf /usr/lib/encryptTools/encryptTools "$PKG_ROOT/usr/bin/encryptTools"
    ln -sf /usr/lib/encryptTools/EncryptTools.GcmCli "$PKG_ROOT/usr/bin/encrypttools-cli"
    cp -f "$APPDIR/usr/share/applications/encryptTools.desktop" "$PKG_ROOT/usr/share/applications/"
    cp -f "$APPDIR/usr/share/icons/hicolor/256x256/apps/encryptTools.png" "$PKG_ROOT/usr/share/icons/hicolor/256x256/apps/"
    cat > "$PKG_ROOT/DEBIAN/control" <<EOF
Package: encrypttools
Version: 1.0.0
Section: utils
Priority: optional
Architecture: ${DEB_ARCH}
Maintainer: xiaowen1448
Description: Cross-platform file and image encryption workspace
EOF
    dpkg-deb --build "$PKG_ROOT" "${DIST}/encryptTools_${RID}.deb"
  fi
fi

echo
echo "[encryptTools] Done."
echo "AppDir: $APPDIR"
echo "Archive: $ARCHIVE"
echo "CLI: $GCM_DIR"
if [[ "$PACKAGE_DEB" == "1" && -f "${DIST}/encryptTools_${RID}.deb" ]]; then
  echo "DEB: ${DIST}/encryptTools_${RID}.deb"
fi
