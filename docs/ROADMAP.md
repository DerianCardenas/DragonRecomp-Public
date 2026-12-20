# DragonRecomp — Roadmap Multi-Consola

Hoja de ruta oficial de expansión de **DragonRecomp** sobre la plataforma consolidada de **10 consolas en `main`** (**NES**, **SNES**, **GB/GBC**, **GBA**, **SMS/GG**, **PCE/TG-16**, **Genesis/MD**, **NDS**, **PSP**, **PS1** + **DragonRecomp Studio**) y el R&D v2.0 para **Nintendo 64 Genérico**.

> **Estado actual (2026-12-14, base `origin/main` `daeabce`, rama activa `feats-and-fixes-2026`):** Las **10 consolas** de Fases 1, 2 y 3.1 están integradas en `main` con build limpio (`296/296` targets, `0 warnings` en GCC 16.2.0, `61/61` CTests locales con Studio y `3/3` checks de CI headless). Tras la auditoría integral del `2026-12-14` ([`docs/audits/2026-12-14-code-review.md`](audits/2026-12-14-code-review.md)), se abrió la rama **`feats-and-fixes-2026`** para ejecutar una **Fase de Estabilización (Specs 006–008)** previa a N64: corregir defectos P0 de concurrencia/seguridad/empaquetado en Studio y `rom_locator` (**Spec 006**), arreglar ejecución nativa P0 en PS1/PSP/NDS y save states atómicos (**Spec 007**), y cerrar paridad de las 10 consolas (`PlatformDescriptor`, `FALLBACK`/`report.toml`/`--verify`, `SoftGpu3d`/`PspGe`, `Ps1BiosHle`/`Ps1Cdrom`, CI/Release con Windows+ZLIB y `common/frontend`, **Spec 008**). Completada esa fase se iniciará **Fase 3.2 (`n64recomp`, Spec 009)** por el hito **N64-A** sobre `common/mips` (VR4300i) y `common/gpu3d` v2 (`IGpu3dBackend` + 2-cycle combiner + `SDL3_GPU`/Vulkan).

---

## Flujo de Trabajo Estándar por Consola

Cada consola nueva se desarrolla siguiendo estrictamente este ciclo para mantener `main` estable en todo momento:

1. **Rama dedicada** (`feat/sms`, `feat/pce`, `feat/genesis`, `feat/nds`, `feat/psp`, `feat/ps1`, `feat/n64`).
2. **Investigación técnica profunda** (CPU, mapa de memoria, mappers, video, audio, interrupciones, timings y documentación de referencia).
3. **Creación de SPEC** (`docs/<CONSOLA>_SPEC.md`).
4. **Implementación** (runtime C++20, intérprete de referencia, recompilador estático C99, pruebas e integración en Studio).
5. **Pruebas de código** (CTest unitarios y diferenciales sin requerir ROMs, compilación limpia con `-Wall -Wextra`).
6. **Pruebas con ROMs reales** (en `roms/`, gitignored y nunca modificados: arranque, fallbacks, auto-aprendizaje y compilación nativa).
7. **Pruebas manuales** (jugabilidad, video, audio, save states y empaquetado portable).
8. **Validación final y subida/merge** a `main`.

---

## Matriz de Factibilidad y Reutilización

| Fase | Consola / Objetivo | Rama | Estado | Factibilidad | Dificultad | Pieza clave reutilizada / creada | Esfuerzo Est. |
| :--- | :--- | :--- | :---: | :---: | :---: | :--- | :---: |
| **1** | **Sega Master System** *(+ Game Gear)* | `feat/sms` *(mergeada)* | ✅ **Done** | **95% Muy Alta** | Baja | Reutiliza `gb/` (SM83) → **Crea Core Z80** | 2–3 semanas |
| **1** | **PC Engine / TurboGrafx-16** | `feat/pce` *(mergeada)* | ✅ **Done** | **95% Muy Alta** | Baja | Reutiliza `nes/` (6502) → **Crea Core HuC6280** | 2–3 semanas |
| **1** | **R&D: Arquitectura N64 Genérico** | `docs/n64-rd` *(mergeada)* | ✅ **Done** | **100% (Estudio)** | Media | Diseño v2.0 + validación Stage 1 en 296 ROMs y estudio N64Recomp (`.orchestrator/research/`) | 1–2 semanas |
| **2** | **Sega Genesis / Mega Drive** | `feat/genesis` *(mergeada)* | ✅ **Done** | **90% Muy Alta** | Media | Reutiliza **Core Z80** (F1) → **Crea Core 68000** | 4–6 semanas |
| **2** | **Nintendo DS** | `feat/nds` *(mergeada)* | ⚠️ **Prototipo / Estabilizar** | **80% Alta** | Alta | Reutiliza **ARM7TDMI** (`gba/`) → **Crea `common/gpu3d` (`SoftGpu3d`)** *(lifting C99 real + dispatch en Spec 007)* | 8–12 semanas |
| **2** | **PSP (PlayStation Portable)** | `feat/psp` + PR #2 *(mergeada)* | ✅ **Boot Comercial** | **80% Alta** | Alta | Reutiliza **`common/gpu3d`** → **Crea `common/mips` + HLE NIDs** *(pulido emisor/save-states/GE en Specs 007–008)* | 10–14 semanas |
| **3** | **PlayStation 1 (PSX)** | `feat/ps1` *(mergeada)* | ⚠️ **Alpha / Estabilizar** | **90% Muy Alta** | Media | Reutiliza **`common/mips`** + GTE COP2 + GPU software propia + BIOS HLE mínimo *(fixes nativo/BIOS/CD-ROM en Specs 007–008)* | 5–8 semanas |
| **3.1b** | **Estabilización 10 Consolas & Studio (Specs 006–008)** | `feats-and-fixes-2026` *(activa)* | 🚧 **En curso (Specs)** | **95% Muy Alta** | Media | Estabilidad/seguridad Studio, `rom_locator` streaming, fixes P0 PS1/PSP/NDS, `PlatformDescriptor`, `common/frontend`, CI/Release | 6–8 semanas |
| **3.2** | **Nintendo 64 (Recomp Genérico, Spec 009)** | `feat/n64` *(tras Fase 3.1b)* | ⏳ **Pendiente** | **70% Media-Alta** | Muy Alta | Extiende **`common/mips`** (VR4300i) + **`common/gpu3d` v2** (`IGpu3dBackend` / `SDL3_GPU`) + hitos **N64-A / N64-B** | 10–14 semanas |

---

## FASE 1 — Victorias Rápidas, Cimientos SEGA y R&D N64

### 1.1 `smsrecomp` — Sega Master System (+ Game Gear) (`feat/sms`)
- **CPU:** Zilog Z80 (3.58 MHz) — evoluciona la experiencia de `gb/` (SM83) y construye el core Z80 reutilizable para Sega Genesis.
- **Video:** VDP TMS9918A extendido (Mode 4, 256×192 / 256×224, scroll X/Y por registro, interrupción de línea, 64 sprites; Game Gear 160×144 con paleta RGB 12-bit).
- **Audio:** SN76489 PSG (3 ondas cuadradas + 1 ruido) + soporte opcional YM2413 FM.
- **Mappers:** Sega Mapper (`$FFFC–$FFFF`), Codemasters (`$0000/$4000/$8000`) y Korean.

### 1.2 `pcerecomp` — PC Engine / TurboGrafx-16 (`feat/pce`)
- **CPU:** Hudson HuC6280 (7.16 MHz) — 65C02 extendido con MMU de 8 páginas de 8 KB (`MPR0–MPR7`), reutilizando gran parte de `nes/`.
- **Video:** HuC6270 (VDC) + HuC6260 (VCE), 1 plano de fondo + 64 sprites, paleta 9-bit.
- **Audio:** PSG wavetable de 6 canales (32 muestras de 5 bits).

### 1.3 R&D: N64 Genérico (`docs/N64_GENERIC_RECOMP_SPEC.md`)
- Especificación arquitectónica para lograr recompilación genérica de `.z64` sin exigir archivos ELF de decompilación manual:
  - Escaneo de prólogos MIPS + análisis CFG desde el entrypoint.
  - Manejo híbrido de overlays DMA en RDRAM con intérprete MIPS64 fallback + auto-aprendizaje.
  - HLE de microcódigos RSP estándar (`Fast3D`, `F3DEX`, `F3DEX2`, `S2DEX`) + fallback RSP.
- **Validación adicional (`.orchestrator/research/`):**
  - `n64-stage1-validation.md`: auditoría independiente sobre 296 ROMs reales confirma magic/CIC al 100% y mejora CRT0 en **192/296 ROMs** (mediana **15 → 839.5** instrucciones, máx. **14,885**), sin reproducir aún **22,664–135,289** en un primer pase sin tablas de salto completas ni semillas adicionales.
  - `n64recomp-internals.md`: estudio de referencia de N64Recomp/RT64/N64ModernRuntime (fronteras de licencia MIT vs GPL-3.0) y propuesta de arrancar Fase 3.2 por el hito **N64-A** (intérprete VR4300i + Tier-1 Fast3D HLE en `common/gpu3d`).

---

## FASE 2 — Consolas Estrella (16-bit + Portátiles 3D)

### 2.1 `mdrecomp` — Sega Genesis / Mega Drive (`feat/genesis`)
- Nuevo lifter **Motorola 68000** en C++20/C99 + **Core Z80** de Fase 1 + VDP 2D (Planos A/B/Window, 80 sprites, H-Int/V-Int, DMA) + YM2612 FM + SN76489 PSG.

### 2.2 `ndsrecomp` — Nintendo DS (`feat/nds` → estabilización en Specs 007–008)
- Reutiliza **ARM7TDMI** de `gba/` y añade runtime **ARM946E-S (ARMv5TE)** + sincronización IPC FIFO + doble pantalla/táctil + NitroFS.
- Introduce el **rasterizador 3D compartido `common/gpu3d` (`SoftGpu3d`, 100% CPU determinístico)** para el motor 3D GX. *(Nota de auditoría `2026-12-14`: el backend acelerado `SDL3_GPU`/Vulkan aún no existe y queda planificado en Spec 009; `ndsrecomp` actualmente actúa ~95% como wrapper de `nds_runtime_step`, pendiente de lifting C99 real y fix de `nds_runtime_dispatch` en Spec 007).*

### 2.3 `psprecomp` — PlayStation Portable (`feat/psp` + PR #2)
- Construye el **Lifter MIPS compartido (`common/mips` — Allegrex + VFPU)**, cargador ELF/PRX/ISO (incl. cola multi-`R_MIPS_HI16`, deduplicación `PT_PRXRELOC`/`SHT_PRXRELOC` y `EBOOT.OLD` Prometheus), ciclo de vida `module_start` + `kModuleReturnStub`, capa **HLE de NIDs/Syscalls** con scheduling cooperativo vblank-aware (`ThreadMan`, `IoFileMgr` async, `sceAudio`/`AudioOutput2`, `VTimer`, `sceUtilitySavedata`/`MsgDialog`, `sceCtrl`, `sceGe`) y traductor de Display Lists del GE (reversed-Z, `CLEARMODE`, `GU_SPRITES`, swizzle-stride) conectado al Backend GPU 3D compartido.
- **Verificado en ISOs reales (solo lectura, PR #2 `33818a8`):** *Capcom Classics Collection Reloaded* (120 frames) y *Corpse Party* (400 frames) arrancan y renderizan con salida **bit-exacta** (SHA-256 idéntico entre intérprete y nativo).
- Investigación de ciclo de vida y descifrado `~PSP` (sidecar externo opcional, sin claves ni código GPL en el repo) documentada en `.orchestrator/research/psp-lifecycle-runtime.md` y `.orchestrator/research/psp-decrypt-imports.md`.

---

## FASE 3 — Cosecha MIPS 3D Clásica

### 3.1 `psxrecomp` — PlayStation 1 (`feat/ps1` → estabilización en Specs 007–008)
- Reutiliza el **decodificador MIPS compartido** (`common/mips`, perfil R3000A) + coprocesador GTE + rasterizador software propio (`ps1/runtime/src/gpu.cpp`, VRAM 1024×512 BGR555) + `Ps1BiosHle` propio mínimo + SPU ADPCM + lector `.cue`/`.bin`/`.iso`/`PS-X EXE`. *(Nota de auditoría `2026-12-14`: no usa OpenBIOS ni `common/gpu3d`; los fixes P0 de ejecución nativa y la ampliación de `Ps1BiosHle` tabla `C(xx)` / `Ps1Cdrom` `INT3→INT1` están especificados en Specs 007 y 008).*

### 3.2 `n64recomp` — Nintendo 64 Genérico (`feat/n64`, Spec 009)
- Prerequisitos antes de abrir `n64/`: completar **VR4300i** en `common/mips` (FPU `.D`/`.L`, COP0 64-bit, TLB, traps) y evolucionar **`common/gpu3d` v2** (`IGpu3dBackend` conservando `SoftGpu3d` determinístico + 2-cycle Color Combiner + backend acelerado `SDL3_GPU`/Vulkan), además de `PlatformDescriptor` y `common/frontend` (Spec 008).
- Entrega en dos hitos incrementales (**Spec 009**): **N64-A** (loader por magic + CIC/HLE-IPL3, bus RDRAM/MMIO, intérprete VR4300i + TLB LUT, Tier-1 Fast3D HLE; meta: `n64-systemtest` + SM64 a 60 Hz) y **N64-B** (Stage 1 calibrado con `.orchestrator/research/n64-stage1-validation.md` + jump tables + SymbolPack opcional + `n64recomp` estático + overlays DMA + `--verify`).
