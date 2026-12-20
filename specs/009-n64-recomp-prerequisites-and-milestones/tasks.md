# Tasks 009: Prerequisitos MIPS/GPU3D y Plan Incremental Nintendo 64 (Fase 2)

> **Spec Asociada:** [Spec 009](spec.md)
> **Estado:** PENDIENTE — R&D (`RD1`) completado `[x]`; implementación bloqueada hasta cerrar Fase 1 (Specs 006–008)

---

## R&D ya completado en `main` (`daeabce`)

- [x] **0.1** `docs/N64_GENERIC_RECOMP_SPEC.md` v2.0 (arquitectura genérica 2 capas, overlays DMA, HLE RSP/RDP).
- [x] **0.2** `.orchestrator/research/n64recomp-internals.md` (estudio N64Recomp/RT64/N64ModernRuntime, fronteras de licencia y propuesta de hito **N64-A**).
- [x] **0.3** `.orchestrator/research/n64-stage1-validation.md` (auditoría sobre 296 ROMs reales: magic/CIC 100%, CRT0 mejora 192/296 ROMs, mediana `15 → 839.5`, máx. `14,885`, recalibración §2.5).

---

## Prerequisitos Compartidos (Antes de abrir `n64/`)

- [ ] **1.1 Gate Fase 1 completado**
  - [ ] Spec 006 (`rom_locator` streaming), Spec 007 (estabilidad emisores MIPS) y Spec 008 (`PlatformDescriptor`, `common/frontend`, `common/report_writer`, fix perfil `R3000A`) completados.
- [ ] **1.2 Extender `common/mips` para VR4300i (MIPS III completo)**
  - [ ] Añadir FPU doble precisión `.D` (`rs=0x11`: `add.d`, `sub.d`, `mul.d`, `div.d`, `sqrt.d`, `abs.d`, `mov.d`, `neg.d`, `c.cond.d`, `cvt.*`).
  - [ ] Añadir conversiones 64-bit `.L` (`rs=0x15`) + `dmfc1`/`dmtc1`/`ldc1`/`sdc1`.
  - [ ] Añadir COP0 64-bit (`dmfc0`, `dmtc0`), TLB (`tlbr`, `tlbwi`, `tlbwr`, `tlbp`, `eret`) y traps (`tge`/`tgeu`/`tlt`/`tltu`/`teq`/`tne` + inmediatas).
  - [ ] Verificar separación estricta `R3000A` / `Allegrex` / `R4300i` en `dragon_mips_tests`.
- [ ] **1.3 Evolucionar `common/gpu3d` v2**
  - [ ] Definir interfaz `IGpu3dBackend` conservando `SoftGpu3d` determinístico para CI/headless/golden-hash.
  - [ ] Añadir scissor rect, filtrado bilineal / N64 3-point, fog, depth bias y **Color Combiner configurable de 2 ciclos**.
  - [ ] Implementar backend acelerado `SDL3_GPU` / Vulkan con fallback limpio a `SoftGpu3d` + tests en `dragon_gpu3d_tests`.

---

## Hito N64-A: Runtime + Intérprete VR4300i + Tier-1 Fast3D HLE

- [ ] **2.1 Esqueleto `n64/` y Loader por magic**
  - [ ] Crear `knowledge/n64.toml`, opción `-DDRAGON_BUILD_N64=ON` en `CMakeLists.txt` y `n64/runtime/`.
  - [ ] Implementar loader por magic bytes (`.z64`/`.v64`/`.n64` con byte-swap automático), detección CIC por CRC32 de IPL3 (6101–6106) y **HLE-IPL3**.
- [ ] **2.2 Bus big-endian RDRAM/MMIO y Periféricos**
  - [ ] Implementar RDRAM 4/8 MiB y MMIO `MI`, `PI` (DMA + SRAM/FlashRAM), `SI` (PIF/controles/EEPROM), `VI`, `AI`, `SP`, `DPC`.
- [ ] **2.3 Intérprete VR4300i + TLB LUT**
  - [ ] Implementar GPR 64-bit, `HI`/`LO`, FPU `.S`/`.D`/`.W`/`.L`, COP0 (Count/Compare/excepciones) y TLB 32 entradas con LUT rápida.
- [ ] **2.4 Tier-1 Fast3D HLE, Audio y Frontend**
  - [ ] Implementar traductor Tier-1 Fast3D/F3DEX sobre `common/gpu3d` v2 (matrices, vértices, TMEM, combiner 2 ciclos, triángulos/rectángulos).
  - [ ] Implementar salida de audio AI / HLE básico y conectar frontend vía `common/frontend` (`dragon::SdlHost`).
- [ ] **2.5 Verificación Hito N64-A**
  - [ ] Suites unitarias `n64_cpu_unit_tests`, `n64_tlb_unit_tests`, `n64_loader_unit_tests`, `n64_fast3d_unit_tests` en verde.
  - [ ] Validar `n64-systemtest` en CI y *Super Mario 64* a 60 Hz determinístico en entorno local (solo lectura sobre `roms/`).

---

## Hito N64-B: Stage 1 Calibrado + `n64recomp` Estático + `--verify`

- [ ] **3.1 Stage 1 calibrado (`n64/recompiler/`)**
  - [ ] Implementar análisis CRT0 + escaneo de prólogos + recuperación completa de jump tables + compuerta de legalidad `R4300i`.
  - [ ] Añadir exportación/importación opcional en formato **SymbolPack** (oráculo diferencial compatible con N64Recomp MIT).
- [ ] **3.2 Emisor C99 `n64recomp` y Despacho Híbrido DMA**
  - [ ] Emitir funciones `func_80XXXXXX` (MIPS III 64-bit, FPU, delay slots, branch-likely, back-edge yield, `report.toml`, `FALLBACK`).
  - [ ] Implementar despacho híbrido con detección/invalidación de overlays cargados vía PI DMA.
- [ ] **3.3 `--verify`, Integración Studio y Cierre**
  - [ ] Implementar `--verify` lock-step (0 divergencias en `n64_recomp_unit_tests` y prueba local SM64).
  - [ ] Registrar N64 en `PlatformDescriptor` (Studio), `Packager`, `rom_locator` (por magic) y CI/Release.
  - [ ] Actualizar `docs/MILESTONES.md` y `docs/ROADMAP.md` al completar cada hito.
