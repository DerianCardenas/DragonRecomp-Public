#!/usr/bin/env bash
set -euo pipefail

# ============================================================
#   DragonRecomp Studio - Empaquetador Portable para Windows
#   Pensado para correr dentro de MSYS2/MinGW (shell `msys2 {0}`
#   en CI). Genera un .zip standalone con dragon-studio.exe, los
#   10 recompiladores, las DLL de MinGW/SDL3/zlib y los assets.
# ============================================================

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
cd "${REPO_ROOT}"

VERSION="${DRAGON_VERSION:-v1.0.0}"
BUILD_DIR="${REPO_ROOT}/build"
DIST_DIR="${REPO_ROOT}/dist"
PACKAGE_NAME="DragonRecomp-Studio-${VERSION}-windows-x64"
PACKAGE_DIR="${DIST_DIR}/${PACKAGE_NAME}"

echo "========================================================"
echo "  Empaquetando DragonRecomp Studio para Windows x64"
echo "  Version: ${VERSION}"
echo "  Destino: ${PACKAGE_DIR}"
echo "========================================================"

# 1. Binarios requeridos (ruta relativa a build/ -> nombre en el paquete)
BINARIES=(
    "studio/dragon-studio.exe:dragon-studio.exe"
    "nes/recompiler/nesrecomp.exe:nesrecomp.exe"
    "snes/recompiler/snesrecomp.exe:snesrecomp.exe"
    "gb/recompiler/gbrecomp.exe:gbrecomp.exe"
    "gba/recompiler/gbarecomp.exe:gbarecomp.exe"
    "sms/recompiler/smsrecomp.exe:smsrecomp.exe"
    "pce/recompiler/pcerecomp.exe:pcerecomp.exe"
    "md/recompiler/mdrecomp.exe:mdrecomp.exe"
    "nds/recompiler/ndsrecomp.exe:ndsrecomp.exe"
    "psp/recompiler/psprecomp.exe:psprecomp.exe"
    "ps1/recompiler/psxrecomp.exe:psxrecomp.exe"
)

MISSING=0
for entry in "${BINARIES[@]}"; do
    src="${BUILD_DIR}/${entry%%:*}"
    if [ ! -f "${src}" ]; then
        echo "  Falta: ${src}"
        MISSING=1
    fi
done
if [ "${MISSING}" -eq 1 ]; then
    echo "Error: compila primero con:"
    echo "  cmake --build build --target dragon-studio nesrecomp snesrecomp gbrecomp gbarecomp smsrecomp pcerecomp mdrecomp ndsrecomp psprecomp psxrecomp"
    exit 1
fi

# 2. Directorio limpio
rm -rf "${PACKAGE_DIR}"
mkdir -p "${PACKAGE_DIR}" "${PACKAGE_DIR}/assets"

echo "Copiando binarios principales..."
for entry in "${BINARIES[@]}"; do
    cp "${BUILD_DIR}/${entry%%:*}" "${PACKAGE_DIR}/${entry##*:}"
done

if command -v strip >/dev/null 2>&1; then
    echo "Reduciendo simbolos debug con strip..."
    for entry in "${BINARIES[@]}"; do
        strip --strip-unneeded "${PACKAGE_DIR}/${entry##*:}" 2>/dev/null || true
    done
fi

# 3. DLL de las que dependen los binarios (MinGW runtime, SDL3, zlib, ...).
#    Se resuelven con ldd y se copian solo las que viven en el prefijo MinGW,
#    nunca las del sistema (kernel32, user32, ...).
echo "Resolviendo DLL dependientes..."
MINGW_PREFIX_DIR="${MINGW_PREFIX:-/ucrt64}"
copy_dll_deps() {
    local target="$1"
    ldd "${target}" 2>/dev/null | awk '{print $3}' | while read -r dll; do
        [ -n "${dll}" ] || continue
        [ -f "${dll}" ] || continue
        case "${dll}" in
            "${MINGW_PREFIX_DIR}"/*)
                local base
                base="$(basename "${dll}")"
                if [ ! -f "${PACKAGE_DIR}/${base}" ]; then
                    cp "${dll}" "${PACKAGE_DIR}/${base}"
                    echo "  -> ${base}"
                fi
                ;;
        esac
    done
}

if command -v ldd >/dev/null 2>&1; then
    for entry in "${BINARIES[@]}"; do
        copy_dll_deps "${PACKAGE_DIR}/${entry##*:}"
    done
else
    echo "  Aviso: 'ldd' no disponible; el paquete dependera de las DLL del sistema."
fi

# 4. Assets y bases de conocimiento
echo "Copiando assets y configuraciones knowledge..."
cp -r "${REPO_ROOT}/assets"/* "${PACKAGE_DIR}/assets/"
cp -r "${REPO_ROOT}/knowledge" "${PACKAGE_DIR}/knowledge"

# 5. Lanzador portable
cat > "${PACKAGE_DIR}/run-studio.bat" << 'EOF'
@echo off
setlocal
set "PACKAGE_DIR=%~dp0"
set "PATH=%PACKAGE_DIR%;%PATH%"
start "" "%PACKAGE_DIR%dragon-studio.exe" %*
endlocal
EOF
unix2dos "${PACKAGE_DIR}/run-studio.bat" >/dev/null 2>&1 || true

# 6. README
cat > "${PACKAGE_DIR}/README.txt" << EOF
======================================================================
  DragonRecomp Studio ${VERSION} - Paquete Portable para Windows (x64)
======================================================================

Convierte tus juegos clasicos de 10 consolas en programas nativos de alto
rendimiento para PC.

Consolas soportadas:
  - Nintendo Entertainment System (NES / 6502)
  - Super Nintendo (SNES / 65816 / SPC700)
  - Game Boy & Game Boy Color (Sharp SM83)
  - Game Boy Advance (ARM7TDMI ARMv4T + Thumb)
  - Sega Master System & Game Gear (Zilog Z80 / VDP Mode 4 / SN76489 PSG)
  - PC Engine & TurboGrafx-16 (HuC6280 / HuC6270 VDC / HuC6260 VCE / PSG)
  - Sega Genesis & Mega Drive (M68000 + Z80 / VDP Mode 5 / YM2612 / PSG)
  - Nintendo DS (ARM946E-S + ARM7TDMI / 2D A-B / 3D GX / SPU de 16 canales)
  - PlayStation Portable (MIPS32 Allegrex + VFPU / GE 3D / sceAudio)
  - PlayStation 1 (R3000A + GTE / GPU / SPU ADPCM de 24 canales / CD-ROM)

COMO EJECUTAR EN WINDOWS:
  1. Haz doble clic en 'run-studio.bat'.
  2. Arrastra y suelta tu ROM o imagen de disco en la ventana:
     .nes, .sfc, .smc, .gb, .gbc, .gba, .sms, .gg, .pce, .sgx,
     .md, .gen, .smd, .nds, .iso, .cso, .pbp, .cue, .bin
  3. Haz clic en "Recompilar y Ejecutar".

REQUISITOS DEL SISTEMA:
  - Windows 10/11 x64
  - Un compilador C en el PATH para compilar los modulos C99 del juego
    (MinGW-w64, LLVM/clang o MSYS2). Studio tambien acepta las variables
    DRAGON_CC / DRAGON_CXX o DRAGON_TOOLCHAIN_DIR para ubicarlo.
  - SDL3 viene incluida en este paquete (SDL3.dll).

VARIABLES DE ENTORNO UTILES:
  - DRAGON_TOOLCHAIN_DIR  Carpeta de un MinGW/LLVM propio (raiz o su 'bin').
  - DRAGON_SDL3_DIR       Prefijo de SDL3 si quieres usar otra copia.
  - DRAGON_CC / DRAGON_CXX  Ruta directa al compilador C / C++.

======================================================================
EOF
unix2dos "${PACKAGE_DIR}/README.txt" >/dev/null 2>&1 || true

# 7. Comprimir
echo "Generando archivo comprimido..."
cd "${DIST_DIR}"
rm -f "${PACKAGE_NAME}.zip"
if command -v zip >/dev/null 2>&1; then
    zip -r -q "${PACKAGE_NAME}.zip" "${PACKAGE_NAME}"
else
    powershell -NoProfile -Command \
        "Compress-Archive -Path '${PACKAGE_NAME}' -DestinationPath '${PACKAGE_NAME}.zip' -Force"
fi
echo "  -> Creado: ${DIST_DIR}/${PACKAGE_NAME}.zip"

echo "========================================================"
echo "  Paquete Windows listo: ${PACKAGE_DIR}"
echo "========================================================"
