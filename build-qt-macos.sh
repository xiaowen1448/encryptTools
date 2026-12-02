#!/usr/bin/env bash
set -euo pipefail
umask 022

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

CONFIG="${CONFIG:-Release}"
CREATE_DMG="${CREATE_DMG:-0}"
PACKAGE_PKG="${PACKAGE_PKG:-1}"
SIGN_IDENTITY="${SIGN_IDENTITY:-}"
DIST="${SCRIPT_DIR}/publish/macos"
VERSION="$(tr -d '\r\n' < "${SCRIPT_DIR}/VERSION")"

detect_rid() {
  case "$(uname -m)" in
    arm64) echo "osx-arm64" ;;
    x86_64) echo "osx-x64" ;;
    *) echo "[encryptTools] ERROR: unsupported macOS architecture" >&2; exit 1 ;;
  esac
}

RID="${RID:-$(detect_rid)}"
case "$RID" in
  osx-arm64) CMAKE_ARCH="arm64" ;;
  osx-x64) CMAKE_ARCH="x86_64" ;;
  *) echo "[encryptTools] ERROR: unsupported macOS RID: $RID"; exit 1 ;;
esac
case "$CREATE_DMG" in 0|1) ;; *) echo "[encryptTools] ERROR: CREATE_DMG must be 0 or 1."; exit 1 ;; esac
case "$PACKAGE_PKG" in 0|1) ;; *) echo "[encryptTools] ERROR: PACKAGE_PKG must be 0 or 1."; exit 1 ;; esac
[[ -n "$VERSION" ]] || { echo "[encryptTools] ERROR: VERSION file is empty."; exit 1; }

for tool in cmake; do
  command -v "$tool" >/dev/null 2>&1 || { echo "[encryptTools] ERROR: $tool not found."; exit 1; }
done
MACDEPLOYQT="${MACDEPLOYQT:-macdeployqt}"
if ! command -v "$MACDEPLOYQT" >/dev/null 2>&1 && [[ -n "${QT_ROOT_DIR:-}" && -x "${QT_ROOT_DIR}/bin/macdeployqt" ]]; then
  MACDEPLOYQT="${QT_ROOT_DIR}/bin/macdeployqt"
fi
command -v "$MACDEPLOYQT" >/dev/null 2>&1 || { echo "[encryptTools] ERROR: macdeployqt not found. Set QT_ROOT_DIR."; exit 1; }
if [[ "$PACKAGE_PKG" == "1" ]]; then
  command -v pkgbuild >/dev/null 2>&1 || { echo "[encryptTools] ERROR: pkgbuild not found."; exit 1; }
fi
if [[ "$CREATE_DMG" == "1" ]]; then
  command -v hdiutil >/dev/null 2>&1 || { echo "[encryptTools] ERROR: hdiutil not found."; exit 1; }
fi

BUILD_DIR="${SCRIPT_DIR}/build-qt-${RID}"
OUT_DIR="${DIST}/encryptTools_macos_${RID}"
APP_PATH="${OUT_DIR}/encryptTools.app"
PKG_PATH="${OUT_DIR}.pkg"
DMG_PATH="${OUT_DIR}.dmg"
rm -rf "$BUILD_DIR" "$OUT_DIR" "$PKG_PATH" "$DMG_PATH"
mkdir -p "$OUT_DIR"

echo "[encryptTools] Configuring ${RID}..."
QT_PREFIX_ARGS=()
[[ -n "${QT_ROOT_DIR:-}" ]] && QT_PREFIX_ARGS+=("-DCMAKE_PREFIX_PATH=${QT_ROOT_DIR}")
DEPLOYMENT_ARGS=()
[[ -n "${MACOSX_DEPLOYMENT_TARGET:-}" ]] && DEPLOYMENT_ARGS+=("-DCMAKE_OSX_DEPLOYMENT_TARGET=${MACOSX_DEPLOYMENT_TARGET}")
cmake -S "${SCRIPT_DIR}/EncryptTools.Qt" -B "$BUILD_DIR" \
  -DCMAKE_BUILD_TYPE="$CONFIG" -DBUILD_TESTING=OFF \
  -DCMAKE_OSX_ARCHITECTURES="$CMAKE_ARCH" \
  "${QT_PREFIX_ARGS[@]}" "${DEPLOYMENT_ARGS[@]}"
cmake --build "$BUILD_DIR" --parallel

cp -a "${BUILD_DIR}/encryptTools.app" "$OUT_DIR/"
"$MACDEPLOYQT" "$APP_PATH"

if [[ -n "$SIGN_IDENTITY" ]]; then
  codesign --force --deep --options runtime --sign "$SIGN_IDENTITY" "$APP_PATH"
fi

if [[ "$PACKAGE_PKG" == "1" ]]; then
  pkgbuild --component "$APP_PATH" --install-location /Applications \
    --identifier com.xiaowen1448.encrypttools --version "$VERSION" "$PKG_PATH"
  if [[ -n "$SIGN_IDENTITY" ]]; then
    productsign --sign "$SIGN_IDENTITY" "$PKG_PATH" "${PKG_PATH}.signed"
    mv -f "${PKG_PATH}.signed" "$PKG_PATH"
  fi
fi

tar -czf "${OUT_DIR}.tar.gz" -C "$OUT_DIR" "encryptTools.app"
if [[ "$CREATE_DMG" == "1" ]]; then
  DMG_ROOT="${DIST}/.dmg_${RID}"
  rm -rf "$DMG_ROOT"
  mkdir -p "$DMG_ROOT"
  cp -a "$APP_PATH" "$DMG_ROOT/"
  ln -s /Applications "$DMG_ROOT/Applications"
  hdiutil create -volname encryptTools -srcfolder "$DMG_ROOT" -ov -format UDZO "$DMG_PATH"
fi

(
  cd "$DIST"
  sha256sum "$(basename "${OUT_DIR}.tar.gz")" > SHA256SUMS
  [[ -f "$(basename "$PKG_PATH")" ]] && sha256sum "$(basename "$PKG_PATH")" >> SHA256SUMS
  [[ -f "$(basename "$DMG_PATH")" ]] && sha256sum "$(basename "$DMG_PATH")" >> SHA256SUMS
)

echo "[encryptTools] Done."
echo "App: $APP_PATH"
echo "Archive: ${OUT_DIR}.tar.gz"
[[ -f "$PKG_PATH" ]] && echo "PKG: $PKG_PATH"
[[ -f "$DMG_PATH" ]] && echo "DMG: $DMG_PATH"
