# Tasks 008: Paridad de Plataformas, Refactor Studio, 3D/PS1, CI y Rendimiento (Fase 1 — Bloque C / P1–P2)

> **Spec Asociada:** [Spec 008](spec.md)
> **Estado:** PENDIENTE (`0` completadas del alcance nuevo; base previa marcada `[x]`)

---

## Base ya completada en `main` (`daeabce`)

- [x] **0.1** `report.toml` emitido en 5/10 recompiladores (`nes`, `snes`, `gb`, `gba`, `md`).
- [x] **0.2** `--verify` lock-step en 2/10 runtimes (`nes`, `snes`).
- [x] **0.3** `SoftGpu3d` `DepthFunc` 8 modos + `CLEARMODE` y `PspGe` `GU_SPRITES` + swizzle-stride (PR #2).
- [x] **0.4** CI hosted 3/3 en verde (`linux-clang`, `linux-gcc`, `windows-mingw`).

---

## Fase C1: `PlatformDescriptor`, Studio UI/Biblioteca, Scripts y CI/Release (P1)

- [ ] **1.1 Crear `PlatformDescriptor` / `PlatformRegistry` (`studio/include/studio/platform_registry.h`, `studio/src/platform_registry.cpp`)**
  - [ ] Definir tabla única para las 10 plataformas (`nes`, `snes`, `gb`, `gbc`, `gba`, `sms`, `gg`, `pce`, `md`, `nds`, `psp`, `ps1`).
  - [ ] Reemplazar >12 cadenas `if/else if` en `app.cpp`, `library.cpp`, `library_view.cpp`, `studio_views.cpp`, `pipeline.cpp`, `packager.cpp`, `cover_manager.cpp`, `rom_detector.cpp`.
- [ ] **1.2 Completar soporte NDS/PSP/PS1 en Studio**
  - [ ] Corregir `console_tab_for_platform()` (`app.cpp:289-303`), filtro y modal de importación manual (`app.cpp:316-318, 359-407, 641-674`).
  - [ ] Corregir `platform_color()` y `platform_short()` (`library_view.cpp:38-80`).
  - [ ] Corregir `kExcludedExts` y búsqueda SHA-1 (`library.cpp:101-106, 680`).
  - [ ] Corregir ramas `run_worker()` (`pipeline.cpp:1588-1591`), `optimize_and_recompile()` (`pipeline.cpp:2212`) y controles por consola en `README.txt` (`packager.cpp:344-358, 393-407`).
- [ ] **1.3 Limpieza de rutas personales, workflows, scripts y código muerto**
  - [ ] Eliminar rutas hardcodeadas (`C:\Users\devel\tools\...`, `SDL3-3.4.20`, Wine/Proton) en `pipeline.cpp`, `packager.cpp` y `run-studio.bat`.
  - [ ] Actualizar `run-studio.bat`, `scripts/package-studio.sh:151-183` y `CMakeLists.txt:5` para las 10 consolas.
  - [ ] Actualizar `.github/workflows/release.yml:61` (añadir `mdrecomp`, `ndsrecomp`, `psprecomp`, `psxrecomp` + job Windows MinGW con ZLIB) y `.github/workflows/ci.yml` (ZLIB en `windows-mingw` + validación Studio si aplica).
  - [ ] Eliminar `studio/ui_prototypes/` y quitar fullscreen forzado al arranque (`studio/src/app.cpp:113,118`).

---

## Fase C2: Observabilidad (`FALLBACK`, `report.toml`), Decoder `R3000A` y Runtimes Limpios (P1)

- [ ] **2.1 Formato único `FALLBACK` en 10/10 consolas**
  - [ ] Estandarizar `FALLBACK` en `stderr` en `{sms,pce,md,nds,psp,ps1}/runtime/src/bus.cpp`.
  - [ ] Actualizar parser unificado en `studio/src/pipeline.cpp:1785-1839` + test unitario.
- [ ] **2.2 `common/report_writer` (`report.toml` en 10/10 recompiladores)**
  - [ ] Crear `common/report_writer` e integrarlo en `smsrecomp`, `pcerecomp`, `ndsrecomp`, `psprecomp`, `psxrecomp`.
- [ ] **2.3 Aislamiento de perfil `R3000A` en `common/mips/src/decoder.cpp`**
  - [ ] Bloquear fuga de opcodes Allegrex/VFPU (`:108-112, 126-130, 170-180, 476-487, 602-633`) cuando `profile == MipsProfile::R3000A` + tests en `dragon_mips_tests`.
- [ ] **2.4 Opciones de emisor y limpieza de estado `static`**
  - [ ] Honrar `config.split_every` y `config.interpreter_only` en `{nds,psp,ps1}/recompiler/src/emitter.cpp`.
  - [ ] Eliminar `static` mutables en `gba/runtime/src/runtime.cpp:129`, `psp/runtime/src/hle.cpp:572`, `common/src/log.cpp:8`.
  - [ ] Añadir límite de profundidad IRQ en `md_runtime_dispatch`.

---

## Fase C3: `SoftGpu3d`, `PspGe` y Completitud de PS1 (P1/P2)

- [ ] **3.1 Fixes y optimizaciones de `SoftGpu3d` (`common/gpu3d/src/soft_gpu3d.cpp`)**
  - [ ] Fix `out_a == 0` en `BlendMode::Opaque` (`:295`), recorte por `viewport_`/scissor (`:217-224`), regla top-left fill (`:243-245`), interpolación perspective-correct de color (`:267-270`).
  - [ ] Optimizar `rasterize_clipped` (`:235-333`): edge stepping incremental, enteros fijos y máscara potencia-de-2 en `wrap_coord`.
  - [ ] Tests en `dragon_gpu3d_tests`.
- [ ] **3.2 Fixes y optimizaciones de `PspGe` (`psp/runtime/src/ge.cpp`)**
  - [ ] Aplicar `vp_xscale_/yscale_/zscale_/xcenter_/ycenter_/zcenter_` (`0x42..0x47`), `offset_x_/y_` (`0x4C/0x4D`), `blend_mode_` (`0xDF`), `CLUTFORMAT` (`0xC5` shift/mask/start), scissor (`0xD4/0xD5`) y validar `list_id >= 0`.
  - [ ] Reutilizar `std::vector<Vertex3D>` y añadir caché/dirty-flag de texturas en `decode_texture()` (`:500-577, 718`).
  - [ ] Tests en `psp_ge_unit_tests`.
- [ ] **3.3 Ampliación de PS1 (`Ps1BiosHle` y `Ps1Cdrom`)**
  - [ ] Implementar tabla `C(xx)`, heap/threads/events/RCnt en `ps1/runtime/src/bios_hle.cpp`.
  - [ ] Implementar secuencia `INT3→INT1`/`INT2` y soporte XA-ADPCM/CDDA en `ps1/runtime/src/cdrom.cpp`.
  - [ ] Tests unitarios + validación E2E (solo lectura) con 2 juegos comerciales PS1 si disponibles localmente.

---

## Fase C4: Cierre de Spec 003 (P1)

- [ ] **4.1 Extender `--verify` lock-step a GB, GBA, SMS, PCE, MD, NDS, PSP y PS1**
  - [ ] Exponer `fallback_count()` público y modo `--verify` en los 8 runtimes restantes.
- [ ] **4.2 Tests Nivel 0 y configs TOML curados**
  - [ ] Añadir tests sintéticos E2E Nivel 0 en GB y GBA (`specs/003-ci-e2e-verificacion/tasks.md` 3.3–3.4).
  - [ ] Añadir configs TOML curados para títulos verificados de consolas pendientes y actualizar `specs/003-ci-e2e-verificacion/tasks.md`.

---

## Fase C5: Optimizaciones de Rendimiento y `common/frontend` (P2)

- [ ] **5.1 Caché de Biblioteca en Studio UI (`studio/src/library_view.cpp:263-265`)**
  - [ ] Cachear `ready_state` y ruta ejecutable en `LibraryEntry` (actualizar solo al cargar/modificar o pulsar "Refrescar").
- [ ] **5.2 Caché incremental `.o` en `Pipeline` (`studio/src/pipeline.cpp:600-624, 1636`)**
  - [ ] Emitir fuentes a directorio staging y escribir solo `.c`/`.h` modificados para preservar `.o` vigentes.
- [ ] **5.3 Disc I/O persistente y caché LRU CSO (`psp/runtime/src/loader.cpp:454`, `ps1/runtime/src/loader.cpp:277`)**
  - [ ] Mantener `std::ifstream` persistente + caché LRU de bloques CSO descomprimidos.
- [ ] **5.4 Despacho nativo rápido y PSP resume-entries**
  - [ ] Reemplazar `std::unordered_map` por tabla plana ordenada + caché directa de 4096 entradas en MD, NDS, PSP y PS1.
  - [ ] Implementar tabla de resume-entries nativos en `psp/recompiler/src/emitter.cpp` + `psp/runtime/src/runtime.cpp` (según `.orchestrator/research/psp-lifecycle-runtime.md`).
- [ ] **5.5 Extraer `common/frontend` (`dragon::SdlHost`)**
  - [ ] Crear `common/frontend/` con ventana, VSync, aspecto F8, CRT F9, fullscreen F11, save states F5/F7 + slots 0–9, audio stream, gamepads y CLI flags.
  - [ ] Migrar los 10 `*/runtime/src/frontend.cpp` sobre `dragon::SdlHost` y verificar CTests + arranque sin regresiones.
