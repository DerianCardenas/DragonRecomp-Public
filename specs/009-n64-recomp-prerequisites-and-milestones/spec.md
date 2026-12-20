# Spec 009: Prerequisitos Arquitectónicos MIPS/GPU3D y Plan Incremental Nintendo 64 (`n64recomp`) (Fase 2)

> **Estado:** PENDIENTE — **R&D Completado (`RD1`), implementación bloqueada por cierre de Fase 1 (Specs 006–008)**
> **Prioridad:** Fase 2 (Roadmap oficial 3.2 — único recompilador pendiente del roadmap activo)
> **Auditoría origen:** [`docs/audits/2026-12-14-code-review.md`](../../docs/audits/2026-12-14-code-review.md) (§1.4, §3 Fase 2)
> **Referencias R&D:**
> - [`docs/N64_GENERIC_RECOMP_SPEC.md`](../../docs/N64_GENERIC_RECOMP_SPEC.md) (v2.0)
> - `.orchestrator/research/n64recomp-internals.md`
> - `.orchestrator/research/n64-stage1-validation.md` (auditoría sobre 296 ROMs reales)
> **Dependencias:** Requiere Specs 006 (`rom_locator` streaming), 007 (estabilidad emisores MIPS) y 008 (`PlatformDescriptor`, `common/frontend`, `common/report_writer`, aislamiento de perfiles en `common/mips`).
> **Nota sobre Nintendo Switch (`nxrecomp`):** Solo fase exploratoria (`docs/SWITCH_RECOMP_NOTES.md`); explícitamente pospuesto hasta consolidar N64 y el backend acelerado de `common/gpu3d`.

---

## 1. Resumen Ejecutivo y Estrategia

Nintendo 64 (`n64recomp` + `n64_runtime`) es el único recompilador pendiente del Roadmap oficial de DragonRecomp. La investigación previa (**RD1**) y la auditoría del `2026-12-14` establecieron que **no debe arrancarse directamente con el lifter estático** sin cerrar antes tres cimientos compartidos y dividir la entrega de N64 en dos hitos incrementales verificables:

1. **Prerequisito 1 — `common/mips` para VR4300i (MIPS III 64-bit completo):** añadir FPU doble precisión (`.D`), conversiones 64-bit (`.L`), COP0 64-bit (`dmfc0`/`dmtc0`), instrucciones TLB y traps, manteniendo estricta separación entre `R3000A` / `Allegrex` / `R4300i`.
2. **Prerequisito 2 — `common/gpu3d` v2 (`IGpu3dBackend` + 2-cycle Color Combiner + SDL3_GPU/Vulkan):** definir la abstracción que conserva `SoftGpu3d` determinístico para CI/headless/golden-hash y añade un backend acelerado por GPU, junto con scissor, filtrado bilineal/N64 3-point, fog, depth bias y Color Combiner de 2 ciclos.
3. **Hito N64-A — Runtime + Intérprete VR4300i + Tier-1 Fast3D HLE:** entregar ejecución jugable y determinística (`n64-systemtest` en CI + *Super Mario 64* a 60 Hz) validando el bus, periféricos, TLB y pipeline gráfico antes de añadir complejidad de recompilación estática.
4. **Hito N64-B — Stage 1 Calibrado + `n64recomp` Estático + `--verify`:** construir Stage 1 calibrado con las métricas reales de las 296 ROMs (`.orchestrator/research/n64-stage1-validation.md`), recuperación de jump tables, legality gate, exportación opcional SymbolPack (compatible con N64Recomp MIT como oráculo diferencial), despacho híbrido con overlays DMA y verificación `--verify` con 0 divergencias.

---

## 2. Estado Actual (Ya Trabajado vs. Pendiente)

### Ya completado en `main` (`daeabce`)
- [x] **RD1 — Spec arquitectónica v2.0:** `docs/N64_GENERIC_RECOMP_SPEC.md` (arquitectura de 2 capas, overlays DMA, HLE RSP/RDP).
- [x] **Investigación N64Recomp/RT64/N64ModernRuntime:** `.orchestrator/research/n64recomp-internals.md` (fronteras de licencia MIT vs GPL-3.0, diseño del hito **N64-A** y formato SymbolPack como oráculo diferencial).
- [x] **Validación independiente de Stage 1 sobre 296 ROMs reales:** `.orchestrator/research/n64-stage1-validation.md` — confirmó detección magic/CIC al 100% y mejora de CRT0 en **192/296 ROMs** (mediana `15 → 839.5` instrucciones, máx. `14,885`), identificando la necesidad de recuperación completa de jump tables y semillas adicionales para escalar al rango superior (`docs/N64_GENERIC_RECOMP_SPEC.md` §2.5).
- [x] **Base compartida MIPS y GPU3D:** `common/mips` (base R3000A/Allegrex + esqueleto R4300i) y `common/gpu3d` (`SoftGpu3d` CPU determinístico).

### Pendiente (alcance de esta spec)
- [ ] **Prerequisito MIPS III:** completar VR4300i en `common/mips`.
- [ ] **Prerequisito GPU3D v2:** `IGpu3dBackend`, features RDP/Fast3D (2-cycle combiner, scissor, bilinear/3-point, fog, depth bias) y backend acelerado `SDL3_GPU` / Vulkan.
- [ ] **Hito N64-A:** `n64/runtime` completo (loader por magic + CIC/HLE-IPL3, bus RDRAM/MMIO, intérprete VR4300i + TLB LUT, Tier-1 Fast3D HLE, audio AI, `common/frontend`).
- [ ] **Hito N64-B:** `n64/recompiler` (`n64recomp` Stage 1 calibrado + emisor C99 + overlays DMA + SymbolPack opcional + `--verify` + integración Studio vía `PlatformDescriptor`).

---

## 3. Requisitos Técnicos Detallados

### 3.1 Prerequisito 1: `common/mips` (VR4300i / MIPS III)
- **Archivos:** `common/mips/include/dragon/mips.h`, `common/mips/src/decoder.cpp`, `common/mips/tests/mips_tests.cpp`.
- **Requisitos:**
  - FPU doble precisión `.D` (`rs = 0x11`): `add.d`, `sub.d`, `mul.d`, `div.d`, `sqrt.d`, `abs.d`, `mov.d`, `neg.d`, `c.cond.d`, `cvt.s.d`, `cvt.w.d`, `cvt.l.d`, `round/trunc/ceil/floor.{w,l}.d`.
  - Conversiones 64-bit `.L` (`rs = 0x15`): `cvt.s.l`, `cvt.d.l`, más `cvt.l.s`, `cvt.w.s`, `dmfc1`, `dmtc1`, `ldc1`, `sdc1`.
  - COP0 de 64 bits (`dmfc0`, `dmtc0`) e instrucciones TLB (`tlbr`, `tlbwi`, `tlbwr`, `tlbp`, `eret`).
  - Traps (`tge`, `tgeu`, `tlt`, `tltu`, `teq`, `tne` y variantes inmediatas `tgei`, `tgeiu`, `tlti`, `tltiu`, `teqi`, `tnei`) + `ll`/`sc`/`lld`/`scd`/`cache`/`sync`.
  - Separación estricta de perfiles `R3000A` / `Allegrex` / `R4300i` para que la compuerta de legalidad de Stage 1 N64 no produzca falsos positivos.

### 3.2 Prerequisito 2: `common/gpu3d` v2 (`IGpu3dBackend` + RDP Features + SDL3_GPU/Vulkan)
- **Archivos:** `common/gpu3d/include/dragon/gpu3d.h`, `common/gpu3d/src/soft_gpu3d.cpp`, nuevo backend `common/gpu3d/src/sdl_gpu3d.cpp` (o Vulkan), `common/gpu3d/tests/gpu3d_tests.cpp`.
- **Requisitos:**
  - Introducir interfaz `IGpu3dBackend` manteniendo **`SoftGpu3d` 100% determinístico** como backend de referencia para CI headless y golden-hash.
  - Añadir primitivas de estado requeridas por N64 (y beneficiosas para NDS/PSP):
    - Scissor rect arbitrario.
    - Filtrado bilineal y modo N64 3-point texture filtering.
    - Fog (lineal por vértice/profundidad) y depth bias / decal mode.
    - **Color Combiner configurable de 2 ciclos** (`(A - B) * C + D` en ciclo 1 y ciclo 2 para RGB y Alpha, soportando `COMBINED`, `TEX0`, `TEX1`, `PRIMITIVE`, `SHADE`, `ENVIRONMENT`, `NOISE`).
  - Implementar backend acelerado sobre **`SDL3_GPU`** (con fallback automático a `SoftGpu3d` en headless/CI o hardware sin soporte), reutilizable también por NDS y PSP.

### 3.3 Hito N64-A: Runtime + Intérprete VR4300i + Tier-1 Fast3D HLE
- **Archivos nuevos:** `n64/runtime/`, `n64/tests/`, `knowledge/n64.toml`.
- **Requisitos:**
  - **Loader por magic bytes (nunca por extensión):** detectar `.z64` (`0x80371240`), `.v64` (`0x37804012` byte-swapped), `.n64` (`0x40123780` little-endian) y normalizar a big-endian en memoria; calcular CRC32 de IPL3 para detectar CIC (`6101`, `6102`, `6103`, `6105`, `6106`) y ejecutar **HLE-IPL3** (inicialización de registros, copia de primer MiB desde ROM a `boot_pc` en RDRAM).
  - **Bus big-endian RDRAM / MMIO:** 4/8 MiB RDRAM + acceso big-endian limpio + registros `MI`, `PI` (DMA cart↔RDRAM + SRAM/FlashRAM), `SI` (PIF/controles/EEPROM 4K/16K), `VI` (resolución/VSync/framebuffer), `AI` (audio DMA 44.1/48 kHz), `SP` (DMEM/IMEM/RSP task HLE), `DPC` (RDP status).
  - **Intérprete VR4300i:** registros 64-bit GPR, `HI`/`LO`, FPU (FR=0 y FR=1, `.S`/`.D`/`.W`/`.L`), COP0 completo (Count/Compare timer IRQ, Status/Cause/EPC, excepciones) y **TLB de 32 entradas con LUT rápida** por página de 4 KiB.
  - **Tier-1 Fast3D HLE:** parser de display lists RSP (`Fast3D` / `F3DEX` / `F3DEX2` base: matriz stack MVP, vértices, luces direccionales/ambiente, texturas TMEM RGBA16/RGBA32/CI4/CI8/IA/I, combiner de 2 ciclos, `G_TRI1`/`G_TRI2`/`G_TEXRECT`) conectado a `common/gpu3d`.
  - **Audio RSP HLE básico:** soporte inicial de `ABI1`/`ABI2` (Fast3D / SM64 audio) o salida AI DMA directa.
  - **Frontend:** montado directamente sobre `common/frontend` (`dragon::SdlHost`).

### 3.4 Hito N64-B: Stage 1 Calibrado + `n64recomp` Estático + Studio
- **Archivos nuevos:** `n64/recompiler/`, integración declarativa en `studio/src/platform_registry.cpp`.
- **Requisitos:**
  - **Stage 1 calibrado (`.orchestrator/research/n64-stage1-validation.md`):**
    - Propagación de constantes desde CRT0 + detección de prólogos/epílogos MIPS64 + **recuperación completa de jump tables** (`lui`/`addiu`/`lw`/`jr`) + compuerta de legalidad estricta sobre `MipsProfile::R4300i`.
    - Exportación/importación opcional en formato **SymbolPack** (compatible con `N64Recomp` MIT como oráculo diferencial de validación, respetando separación de licencias).
  - **Emisor C99 `n64recomp` (`func_80XXXXXX`):**
    - Levantamiento MIPS III 64-bit + FPU `.S`/`.D` + delay slots + branch-likely + poll de ciclos en back-edges + despacho híbrido para overlays DMA en RDRAM (invalidación de caché de funciones cuando PI DMA sobreescribe código).
    - Emisión de `generated/report.toml` vía `common/report_writer` y `FALLBACK` unificado en `stderr`.
  - **Verificación `--verify`:** lock-step intérprete vs código C99 nativo con **0 divergencias**.
  - **Integración Studio:** añadir una sola entrada en `PlatformDescriptor` + `Packager` + `rom_locator` (detección por magic).

---

## 4. Criterios de Aceptación Verificables

1. **Prerequisito `common/mips`:** `dragon_mips_tests` cubre el 100% de opcodes VR4300i añadidos (`.D`, `.L`, `dmfc0`/`dmtc0`, TLB, traps) y confirma 0 falsos positivos entre perfiles `R3000A`, `Allegrex` y `R4300i`.
2. **Prerequisito `common/gpu3d`:** `dragon_gpu3d_tests` valida el Color Combiner de 2 ciclos, scissor, fog, filtrado bilineal/3-point y paridad entre `SoftGpu3d` y el backend `SDL3_GPU` cuando haya GPU disponible (CI sigue corriendo determinísticamente en `SoftGpu3d`).
3. **Hito N64-A:**
   - `n64_cpu_unit_tests`, `n64_tlb_unit_tests`, `n64_loader_unit_tests`, `n64_fast3d_unit_tests` en verde sin ROMs comerciales.
   - `n64-systemtest` (ROM pública de prueba, si licenciada/disponible en Nivel 1) pasa en CI.
   - En entorno local (solo lectura sobre `roms/`): *Super Mario 64* arranca y renderiza de forma determinística a 60 Hz en intérprete + Tier-1 Fast3D HLE.
4. **Hito N64-B:**
   - Re-ejecución de la métrica de Stage 1 mejora significativamente sobre la línea base (`mediana 839.5 / máx. 14,885`) gracias a recuperación de jump tables y semillas.
   - `n64_recomp_unit_tests` verifica lifting MIPS III 64-bit, overlays DMA y 0 divergencias en `--verify`.
   - En entorno local (solo lectura): *Super Mario 64* compila a C99 nativo y supera `--verify` con 0 divergencias.
5. **Build limpio:** 0 warnings en Linux (Clang/GCC) y Windows (MinGW) y 100% CTests en verde.
