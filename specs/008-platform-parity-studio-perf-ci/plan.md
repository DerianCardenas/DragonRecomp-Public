# Plan 008: Paridad de Plataformas, Refactor Studio, 3D/PS1, Cierre Spec 003, CI y Rendimiento

> **Spec Asociada:** [Spec 008](spec.md)
> **Rama de trabajo:** `feats-and-fixes-2026`

---

## 1. Fases de Implementación

### Fase C1 — `PlatformDescriptor` y Limpieza de Studio + Scripts/CI (P1)
- **Archivos:**
  - `studio/include/studio/platform_registry.h` (nuevo), `studio/src/platform_registry.cpp` (nuevo)
  - `studio/src/{app,library,library_view,studio_views,pipeline,packager,cover_manager,rom_detector}.cpp`
  - `.github/workflows/{ci,release}.yml`, `scripts/package-studio.sh`, `run-studio.bat`, `CMakeLists.txt`
  - Eliminar `studio/ui_prototypes/`
- **Detalles:** consolidar metadatos de las 10 consolas, completar NDS/PSP/PS1 en UI/importador/biblioteca/README, remover rutas hardcodeadas y fullscreen forzado, actualizar workflows y scripts.

### Fase C2 — Observabilidad (`FALLBACK`, `report.toml`), Decoder `R3000A` y Runtimes Limpios (P1)
- **Archivos:**
  - `common/include/dragon/report_writer.h` (nuevo), `common/src/report_writer.cpp` (nuevo)
  - `common/mips/src/decoder.cpp`, `common/mips/tests/mips_tests.cpp`
  - `{sms,pce,md,nds,psp,ps1}/runtime/src/bus.cpp`, `{sms,pce,nds,psp,ps1}/recompiler/src/`
  - `gba/runtime/src/runtime.cpp`, `psp/runtime/src/hle.cpp`, `common/src/log.cpp`
- **Detalles:** estandarizar `FALLBACK` stderr y parser de Studio, emitir `report.toml` en 10/10 recompiladores, aislar perfil `R3000A`, respetar `split_every`/`interpreter_only`, eliminar `static` mutables y limitar recursión IRQ en MD.

### Fase C3 — `SoftGpu3d` / `PspGe` (Fixes P1 + Optimizaciones P2) y PS1 BIOS/CD-ROM (P1)
- **Archivos:**
  - `common/gpu3d/src/soft_gpu3d.cpp`, `common/gpu3d/tests/gpu3d_tests.cpp`
  - `psp/runtime/src/ge.cpp`, `psp/tests/ge_unit_tests.cpp`
  - `ps1/runtime/src/{bios_hle,cdrom}.cpp`, `ps1/tests/spu_bios_unit_tests.cpp`
- **Detalles:** corregir bugs de renderizado en `SoftGpu3d` y `PspGe`, optimizar rasterizador y caché de texturas, ampliar `Ps1BiosHle` (`C(xx)`, heap/threads/events/RCnt) y `Ps1Cdrom` (`INT3→INT1`, XA/CDDA).

### Fase C4 — Cierre Spec 003 (`--verify` 10/10, Nivel 0 GB/GBA, Configs TOML) (P1)
- **Archivos:**
  - `common/include/dragon/verify_harness.h` (nuevo)
  - `{gb,gba,sms,pce,md,nds,psp,ps1}/runtime/src/frontend.cpp`
  - `{gb,gba}/tests/` (tests sintéticos Nivel 0)
  - `specs/003-ci-e2e-verificacion/tasks.md`
- **Detalles:** extender `--verify` lock-step a los 8 runtimes restantes y cerrar pendientes trazables de Spec 003.

### Fase C5 — Optimizaciones P2 y `common/frontend` (`dragon::SdlHost`) (P2)
- **Archivos:**
  - `studio/src/{library_view,pipeline}.cpp`
  - `psp/runtime/src/loader.cpp`, `ps1/runtime/src/loader.cpp`
  - `{md,nds,psp,ps1}/runtime/src/{bus,runtime}.cpp`
  - `psp/recompiler/src/emitter.cpp`, `psp/runtime/src/runtime.cpp`
  - `common/frontend/include/dragon/sdl_host.h` (nuevo), `common/frontend/src/sdl_host.cpp` (nuevo)
  - `{nes,snes,gb,gba,sms,pce,md,nds,psp,ps1}/runtime/src/frontend.cpp`
- **Detalles:** caché UI de biblioteca, preservación de `.o` incrementales, `ifstream` persistente + LRU CSO, tabla plana + caché directa 4096, PSP resume-entries nativos, y migración de los 10 frontends al `SdlHost` compartido.

---

## 2. Riesgos y Mitigaciones

| Riesgo | Mitigación |
|---|---|
| Migración masiva a `common/frontend` (`SdlHost`) rompe shortcuts o quirks de una consola (ej. dual-screen táctil NDS) | Diseñar `SdlHost` con hooks opcionales (`on_sdl_event`, `present_custom`, resolución/aspecto por plataforma) y migrar de 2 en 2 consolas validando CTest tras cada par. |
| Cambios en `SoftGpu3d` alteran los hashes de *Capcom Classics* / *Corpse Party* | Ejecutar comparación frame-a-frame de *Capcom Classics* y *Corpse Party* (intérprete == nativo sigue siendo bit-exacto) y verificar visualmente que los fixes corrigen artefactos reales. |
| PSP resume-entries incrementa tamaño de C99 generado | Emitir solo para syscalls conocidas que pueden ceder ejecución (`sceDisplayWaitVblank*`, `sceKernelDelayThread*`, `sceKernelWait*`, `sceAudioOutput*Blocking`) y respetar `config.split_every`. |
