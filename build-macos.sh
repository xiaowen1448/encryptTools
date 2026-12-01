#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

CONFIG="${CONFIG:-Release}"
SELF_CONTAINED="${SELF_CONTAINED:-true}"
BUILD_ALL="${BUILD_ALL:-0}"
CREATE_DMG="${CREATE_DMG:-0}"
PACKAGE_PKG="${PACKAGE_PKG:-1}"
SIGN_IDENTITY="${SIGN_IDENTITY:-}"
DIST="${SCRIPT_DIR}/publish/macos"
DESKTOP_PROJ="${SCRIPT_DIR}/EncryptTools.Desktop/EncryptTools.Desktop.csproj"
GCM_PROJ="${SCRIPT_DIR}/EncryptTools.GcmCli/EncryptTools.GcmCli.csproj"

if ! command -v dotnet >/dev/null 2>&1; then
  echo "[encryptTools] ERROR: dotnet SDK not found. Install .NET 8 SDK."
  exit 1
fi

detect_rid() {
  case "$(uname -m)" in
    arm64) echo "osx-arm64" ;;
    x86_64) echo "osx-x64" ;;
    *) echo "[encryptTools] ERROR: unsupported macOS architecture" >&2; exit 1 ;;
  esac
}

make_icns() {
  local resources_dir="$1"
  local iconset="${resources_dir}/encryptTools.iconset"
  if command -v sips >/dev/null 2>&1 && command -v iconutil >/dev/null 2>&1 && [[ -f "$SCRIPT_DIR/app2.png" ]]; then
    mkdir -p "$iconset"
    for size in 16 32 128 256 512; do
      sips -z "$size" "$size" "$SCRIPT_DIR/app2.png" --out "$iconset/icon_${size}x${size}.png" >/dev/null
      sips -z "$((size * 2))" "$((size * 2))" "$SCRIPT_DIR/app2.png" --out "$iconset/icon_${size}x${size}@2x.png" >/dev/null
    done
    iconutil -c icns "$iconset" -o "$resources_dir/encryptTools.icns"
    rm -rf "$iconset"
  elif [[ -f "$SCRIPT_DIR/app2.png" ]]; then
    cp -f "$SCRIPT_DIR/app2.png" "$resources_dir/encryptTools.png"
  fi
}

package_app() {
  local rid="$1"
  local publish_dir="${DIST}/.publish_${rid}"
  local out_dir="${DIST}/encryptTools_macos_${rid}"
  local app_path="${out_dir}/encryptTools.app"
  local gcm_dir="${DIST}/encryptTools_gcm_macos_${rid}"
  local pkg_path="${out_dir}.pkg"

  echo "[encryptTools] Publishing ${rid}..."
  rm -rf "$publish_dir" "$out_dir" "$gcm_dir" "$pkg_path"
  mkdir -p "$publish_dir" "$app_path/Contents/MacOS" "$app_path/Contents/Resources" "$gcm_dir"

  dotnet publish "$DESKTOP_PROJ" \
    -c "$CONFIG" -r "$rid" -f net8.0 \
    --self-contained "$SELF_CONTAINED" \
    -o "$publish_dir" \
    /p:PublishSingleFile=true \
    /p:IncludeNativeLibrariesForSelfExtract=true \
    /p:DebugType=None /p:DebugSymbols=false

  cp -a "$publish_dir/." "$app_path/Contents/MacOS/"
  chmod +x "$app_path/Contents/MacOS/encryptTools"
  make_icns "$app_path/Contents/Resources"

  local icon_file="encryptTools"
  [[ -f "$app_path/Contents/Resources/encryptTools.icns" ]] && icon_file="encryptTools.icns"
  [[ -f "$app_path/Contents/Resources/encryptTools.png" ]] && icon_file="encryptTools.png"

  cat > "$app_path/Contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleDevelopmentRegion</key><string>zh_CN</string>
  <key>CFBundleExecutable</key><string>encryptTools</string>
  <key>CFBundleIdentifier</key><string>com.xiaowen1448.encrypttools</string>
  <key>CFBundleInfoDictionaryVersion</key><string>6.0</string>
  <key>CFBundleName</key><string>encryptTools</string>
  <key>CFBundleDisplayName</key><string>encryptTools</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>1.0.0</string>
  <key>CFBundleVersion</key><string>1</string>
  <key>CFBundleIconFile</key><string>${icon_file}</string>
  <key>LSMinimumSystemVersion</key><string>11.0</string>
  <key>NSHighResolutionCapable</key><true/>
  <key>NSPrincipalClass</key><string>NSApplication</string>
</dict>
</plist>
EOF

  if [[ -n "$SIGN_IDENTITY" ]]; then
    codesign --force --deep --sign "$SIGN_IDENTITY" "$app_path"
  fi

  if [[ "$PACKAGE_PKG" == "1" ]] && command -v pkgbuild >/dev/null 2>&1; then
    echo "[encryptTools] Building PKG installer..."
    pkgbuild \
      --component "$app_path" \
      --install-location /Applications \
      --identifier com.xiaowen1448.encrypttools \
      --version 1.0.0 \
      "$pkg_path"
    if [[ -n "$SIGN_IDENTITY" ]] && command -v productsign >/dev/null 2>&1; then
      productsign --sign "$SIGN_IDENTITY" "$pkg_path" "${pkg_path}.signed"
      mv -f "${pkg_path}.signed" "$pkg_path"
    fi
  fi

  dotnet publish "$GCM_PROJ" \
    -c "$CONFIG" -r "$rid" -f net8.0 \
    --self-contained "$SELF_CONTAINED" \
    -o "$gcm_dir" \
    /p:PublishSingleFile=true \
    /p:IncludeNativeLibrariesForSelfExtract=true \
    /p:DebugType=None /p:DebugSymbols=false

  tar -czf "${out_dir}.tar.gz" -C "$out_dir" "encryptTools.app"

  if [[ "$CREATE_DMG" == "1" ]] && command -v hdiutil >/dev/null 2>&1; then
    local dmg_root="${DIST}/.dmg_${rid}"
    rm -rf "$dmg_root"
    mkdir -p "$dmg_root"
    cp -a "$app_path" "$dmg_root/"
    ln -s /Applications "$dmg_root/Applications"
    hdiutil create -volname encryptTools -srcfolder "$dmg_root" -ov -format UDZO "${out_dir}.dmg"
  fi

  echo "[encryptTools] App: $app_path"
  [[ -f "$pkg_path" ]] && echo "[encryptTools] PKG: $pkg_path"
}

if [[ "$BUILD_ALL" == "1" ]]; then
  package_app "osx-arm64"
  package_app "osx-x64"
else
  package_app "${RID:-$(detect_rid)}"
fi

echo "[encryptTools] Done."
