# Plan 009: Prerequisitos Arquitectónicos MIPS/GPU3D y Plan Incremental N64 (`N64-A` / `N64-B`)

> **Spec Asociada:** [Spec 009](spec.md)
> **Rama de trabajo sugerida tras Fase 1:** `feat/n64` (partiendo de `main` una vez mergeado `feats-and-fixes-2026`)

---

## 1. Orden de Ejecución y Gate de Entrada

> **Gate obligatorio:** No iniciar la implementación de código de esta spec hasta completar y verificar **Specs 006, 007 y 008** (al menos `PlatformDescriptor`, `common/frontend`, `common/report_writer`, `rom_locator` streaming y el fix del decoder `R3000A`).

### Etapa P1 — `common/mips` VR4300i (MIPS III completo)
- **Archivos:** `common/mips/include/dragon/mips.h`, `common/mips/src/decoder.cpp`, `common/mips/tests/mips_tests.cpp`.
- **Entregable:** decodificador completo de FPU `.D`/`.L`, COP0 64-bit, TLB, traps y perfiles estrictamente separados (`R3000A`, `Allegrex`, `R4300i`) con cobertura de tests unitarios.

### Etapa P2 — `common/gpu3d` v2 (`IGpu3dBackend` + 2-Cycle Combiner + `SDL3_GPU`)
- **Archivos:** `common/gpu3d/include/dragon/gpu3d.h`, `common/gpu3d/src/soft_gpu3d.cpp`, `common/gpu3d/src/sdl_gpu3d.cpp`, `common/gpu3d/tests/gpu3d_tests.cpp`.
- **Entregable:** interfaz `IGpu3dBackend`, soporte 2-cycle combiner + scissor + bilinear/3-point + fog + depth bias en `SoftGpu3d` determinístico, más backend acelerado `SDL3_GPU` seleccionable en runtime.

### Etapa N64-A — Runtime + Intérprete VR4300i + Tier-1 Fast3D HLE
- **Archivos:** `n64/runtime/`, `n64/tests/`, `knowledge/n64.toml`, `CMakeLists.txt` (`DRAGON_BUILD_N64`).
- **Sub-pasos:**
  1. Loader `.z64`/`.v64`/`.n64` por magic + CRC32 IPL3 (CIC 6101–6106) + HLE-IPL3.
  2. Bus RDRAM (4/8 MiB) + MMIO (`MI/PI/SI/VI/AI/SP/DPC`) + saves (EEPROM/SRAM/FlashRAM).
  3. Intérprete VR4300i 64-bit + FPU `.S`/`.D`/`.L` + COP0 + TLB LUT.
  4. Tier-1 Fast3D/F3DEX HLE conectado a `common/gpu3d` + audio HLE básico + `common/frontend`.
  5. Validación con `n64-systemtest` y prueba local (solo lectura) de *Super Mario 64* a 60 Hz.

### Etapa N64-B — Stage 1 Calibrado + `n64recomp` Estático + `--verify` + Studio
- **Archivos:** `n64/recompiler/`, `studio/src/platform_registry.cpp`, `docs/MILESTONES.md`, `docs/ROADMAP.md`.
- **Sub-pasos:**
  1. Stage 1: propagación CRT0 + recuperación de jump tables + legality gate + soporte SymbolPack opcional (oráculo diferencial).
  2. Emisor C99 `n64recomp` (`func_80XXXXXX`, MIPS III 64-bit, delay slots, branch-likely, back-edge yield, `report.toml`, `FALLBACK`).
  3. Despacho híbrido con invalidación por DMA overlays en PI/RDRAM.
  4. `--verify` lock-step (0 divergencias) e integración en Studio vía `PlatformDescriptor`.

---

## 2. Riesgos y Mitigaciones

| Riesgo | Mitigación |
|---|---|
| Complejidad de microcódigos RSP más allá de Fast3D/F3DEX2 (Factor 5, Rare, etc.) | Acotar N64-A explícitamente a Tier-1 Fast3D/F3DEX/F3DEX2 (cubre la gran mayoría del catálogo inicial, incl. SM64 y Zelda OoT/MM) y dejar microcódigos custom para iteraciones posteriores. |
| Divergencias de redondeo FPU o TLB entre intérprete y C99 nativo | Implementar helpers exactos de FPU/excepciones compartidos entre intérprete y código generado, validados con `--verify` y `n64-systemtest`. |
| Licencias de terceros (RT64 / N64Recomp MIT vs GPL) | Respetar estrictamente la frontera documentada en `.orchestrator/research/n64recomp-internals.md`: implementación clean-room en DragonRecomp y uso de SymbolPack solo como formato de intercambio/oráculo opcional. |
