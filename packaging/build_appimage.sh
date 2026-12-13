#!/usr/bin/env bash
# ============================================================================
# RFE 1.1.0-beta — Linux AppImage Packaging Script (100% Native X11 + Vulkan)
# Usage: ./packaging/build_appimage.sh <game_build_dir> [output_dir]
# ============================================================================
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
BUILD_DIR="${1:-${REPO_ROOT}/build}"
OUT_DIR="${2:-${BUILD_DIR}/dist}"
APPDIR="${OUT_DIR}/RFE.AppDir"

if [[ ! -x "${BUILD_DIR}/everest_1to1" ]]; then
    echo "[RFE Packaging] ERROR: '${BUILD_DIR}/everest_1to1' not found. Build the project first!" >&2
    exit 1
fi

echo "[RFE Packaging] Assembling ${APPDIR} ..."
rm -rf "${APPDIR}"
mkdir -p "${APPDIR}/usr/bin" "${APPDIR}/usr/share/applications" "${APPDIR}/usr/share/icons/hicolor/scalable/apps"

cp -a "${BUILD_DIR}/everest_1to1" "${APPDIR}/usr/bin/"
[[ -d "${BUILD_DIR}/shaders" ]] && cp -a "${BUILD_DIR}/shaders" "${APPDIR}/usr/bin/"
[[ -d "${BUILD_DIR}/plugins" ]] && cp -a "${BUILD_DIR}/plugins" "${APPDIR}/usr/bin/"
[[ -d "${BUILD_DIR}/assets"  ]] && cp -a "${BUILD_DIR}/assets"  "${APPDIR}/usr/bin/"

cp "${SCRIPT_DIR}/rfe.desktop" "${APPDIR}/rfe.desktop"
cp "${SCRIPT_DIR}/rfe.desktop" "${APPDIR}/usr/share/applications/rfe.desktop"
cp "${SCRIPT_DIR}/rfe.svg"     "${APPDIR}/rfe.svg"
cp "${SCRIPT_DIR}/rfe.svg"     "${APPDIR}/usr/share/icons/hicolor/scalable/apps/rfe.svg"

cat > "${APPDIR}/AppRun" << 'EOF'
#!/usr/bin/env bash
HERE="$(dirname "$(readlink -f "$0")")"
export RFE_APPDIR="${HERE}/usr/bin"
export PATH="${HERE}/usr/bin:${PATH}"
exec "${HERE}/usr/bin/everest_1to1" "$@"
EOF
chmod +x "${APPDIR}/AppRun"

if command -v appimagetool >/dev/null 2>&1; then
    ARCH=x86_64 appimagetool "${APPDIR}" "${OUT_DIR}/RFE-1.1.0-beta-x86_64.AppImage"
    echo "[RFE Packaging] Built AppImage -> ${OUT_DIR}/RFE-1.1.0-beta-x86_64.AppImage"
else
    tar -czf "${OUT_DIR}/RFE-1.1.0-beta-AppDir-linux-x86_64.tar.gz" -C "${OUT_DIR}" RFE.AppDir
    echo "[RFE Packaging] 'appimagetool' not installed -> archived ready AppDir to ${OUT_DIR}/RFE-1.1.0-beta-AppDir-linux-x86_64.tar.gz"
fi
