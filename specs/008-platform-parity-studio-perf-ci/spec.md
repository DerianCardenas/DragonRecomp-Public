# Spec 008: Paridad de Plataformas, Refactor `PlatformDescriptor`, 3D/PS1, Cierre Spec 003, CI y Rendimiento (Fase 1 — Bloque C / P1–P2)

> **Estado:** PENDIENTE (planificada tras auditoría `2026-12-14`, base `daeabce`)
> **Prioridad:** P1 / P2 (tercer bloque de ejecución en `feats-and-fixes-2026`, prerequisito limpio de Fase 2 / N64)
> **Auditoría origen:** [`docs/audits/2026-12-14-code-review.md`](../../docs/audits/2026-12-14-code-review.md) (§2.2, §2.3, §2.4)
> **Dependencias:** Requiere Spec 006 (concurrencia/procesos/`rom_locator`) y Spec 007 (emisores/runtimes PS1, PSP, NDS estables). Habilita Spec 009 (N64).
> **Alcance:** `studio/`, `common/{gpu3d,mips,frontend,report_writer}`, `{gb,gba,sms,pce,md,nds,psp,ps1}/`, `.github/workflows/`, `scripts/`, `run-studio.bat`, `CMakeLists.txt`.

---

## 1. Resumen Ejecutivo y Objetivos

Una vez cerrados los defectos P0 de estabilidad, seguridad y corrección básica (Specs 006 y 007), esta spec lleva las **10 consolas existentes** y **DragonRecomp Studio** a paridad operativa real, elimina deuda arquitectónica que hoy complica agregar N64 y aplica optimizaciones de alto impacto en Studio, loaders, 3D y despacho nativo:

1. **Registro declarativo único `PlatformDescriptor` en Studio (P1):** eliminar >12 cadenas `if/else if` duplicadas y completar UI, biblioteca, importación manual, badges/colores y controles exportados para NDS, PSP y PS1.
2. **Observabilidad uniforme (`FALLBACK` + `report.toml`) y fix del decoder `R3000A` (P1):** auto-learning funcional en las 10 consolas, `report.toml` en las 10 consolas (`common/report_writer`), separación estricta de perfiles en `common/mips/src/decoder.cpp`, respeto de `config.split_every`/`interpreter_only` en NDS/PSP/PS1 y eliminación de `static` mutables en runtimes.
3. **Corrección y rendimiento de `SoftGpu3d` y `PspGe` (P1/P2):** arreglar bugs visibles de rasterización y estado ignorado del GE, y acelerar hot paths 3D (edge stepping, enteros fijos, caché de texturas, buffer de vértices reutilizable).
4. **Completitud funcional de PS1 (P1):** ampliar `Ps1BiosHle` (`C(xx)`, heap/threads/RCnt/intrp) y `Ps1Cdrom` (`INT3→INT1`, XA-ADPCM/CDDA) y validar 2 juegos comerciales en modo solo lectura.
5. **Cierre de Spec 003, CI/Release y limpieza (P1):** extender `--verify` más allá de NES/SNES, curar configs TOML representativos, eliminar rutas personales hardcodeadas, actualizar `release.yml` (10 recompiladores + job Windows + ZLIB MinGW), `ci.yml`, `package-studio.sh`, `run-studio.bat`, `CMakeLists.txt:5` y retirar `studio/ui_prototypes/` + fullscreen forzado al arranque.
6. **Optimizaciones P2 y `common/frontend` (`SdlHost`):** eliminar disk I/O a 60 FPS en tarjetas de Biblioteca, restaurar caché incremental `.o` en `Pipeline`, persistir `std::ifstream` + caché LRU CSO en PSP/PS1, tabla de resume-entries nativos en PSP, despacho plano + caché directa (sin `std::unordered_map`) en MD/NDS/PSP/PS1, y extraer `common/frontend` para eliminar ~4,506 LOC duplicados.

---

## 2. Estado Actual (Ya Trabajado vs. Pendiente)

### Ya completado en `main` (`daeabce`)
- [x] `report.toml` emitido en 5/10 recompiladores (`nes`, `snes`, `gb`, `gba`, `md`).
- [x] `--verify` lock-step operativo en 2/10 runtimes (`nes`, `snes`).
- [x] 4 configs TOML committeados (`nes/games/dk`, `nes/games/smb`, `snes/games/smb_snes`, `snes/games/smw`) + `dk_boot_test` con golden-hash.
- [x] `SoftGpu3d` con `DepthFunc` 8 modos, `CLEARMODE` selectivo y `PspGe` `GU_SPRITES` + swizzle-stride (PR #2).
- [x] CI hosted 3/3 en verde (`linux-clang`, `linux-gcc`, `windows-mingw`) con `-DDRAGON_BUILD_STUDIO=OFF`.

### Pendiente (alcance de esta spec)
- [ ] Refactor `PlatformDescriptor` en Studio y paridad completa NDS/PSP/PS1.
- [ ] Formato único `FALLBACK` en 10/10 consolas, `common/report_writer` en 10/10 recompiladores y aislamiento `MipsProfile::R3000A`.
- [ ] Limpieza de rutas personales, actualización de CI/Release (10 consolas + Windows + ZLIB), scripts y retiro de `studio/ui_prototypes/`.
- [ ] Fixes + optimizaciones de `SoftGpu3d` y `PspGe`.
- [ ] Ampliación de `Ps1BiosHle` y `Ps1Cdrom` + prueba E2E de 2 juegos PS1.
- [ ] Cierre de Spec 003 (`--verify` en GB/GBA/SMS/PCE/MD/NDS/PSP/PS1 + configs TOML).
- [ ] Caché de biblioteca en UI, caché incremental `.o`, `ifstream` persistente + LRU CSO, PSP resume-entries, despacho plano + caché directa y extracción de `common/frontend` (`SdlHost`).

---

## 3. Requisitos Técnicos Detallados

### 3.1 Registro `PlatformDescriptor` en Studio (P1)
- Crear `studio/include/studio/platform_registry.h` + `studio/src/platform_registry.cpp` con un descriptor declarativo único por plataforma (`nes`, `snes`, `gb`, `gbc`, `gba`, `sms`, `gg`, `pce`, `md`, `nds`, `psp`, `ps1`):
  - `id`, `display_name`, `short_badge`, `tab_index`, `badge_color`, `subdir`, `recomp_tool`, `runtime_lib`, `extra_libs`, `extra_includes`, `main_cpp`, `extensions`, `libretro_system`, `controls_help`, `fallback_style`.
- Reemplazar las >12 cadenas `if/else if` en `app.cpp`, `library.cpp`, `library_view.cpp`, `studio_views.cpp`, `pipeline.cpp`, `packager.cpp`, `cover_manager.cpp` y `rom_detector.cpp`.
- Corregir explícitamente los huecos de NDS/PSP/PS1:
  - `console_tab_for_platform()` (`app.cpp:289-303`) devuelve pestaña propia (no `0`/NES).
  - Filtro de importación manual (`app.cpp:316-318`) incluye `nds;iso;cso;pbp;elf;prx;cue;psexe;psx`.
  - Modal de importación manual (`app.cpp:359-407, 641-674`) incluye PSP y PS1.
  - `platform_color()` y `platform_short()` (`library_view.cpp:38-80`) cubren `nds`, `psp`, `ps1`.
  - `kExcludedExts` y búsqueda por SHA-1 (`library.cpp:101-106, 680`) cubren las 10 consolas.
  - `run_worker()` (`pipeline.cpp:1588-1591`) y `optimize_and_recompile()` (`pipeline.cpp:2212`) manejan NDS/PSP/PS1 sin caer en ramas ajenas.
  - `README.txt` exportado (`packager.cpp:344-358, 393-407`) imprime controles específicos de la consola.

### 3.2 Observabilidad (`FALLBACK`, `report.toml`), Decoder `R3000A` y Limpieza de Runtimes (P1)
- **Formato único `FALLBACK`:** estandarizar emisión en `stderr` (`FALLBACK bank=BB addr=$XXXX` o `FALLBACK addr=$XXXXXXXX` según espacio lineal/banked) en `{sms,pce,md,nds,psp,ps1}/runtime/src/bus.cpp` y actualizar parser unificado en `studio/src/pipeline.cpp:1785-1839`.
- **`common/report_writer`:** extraer escritor único de `generated/report.toml` e integrarlo en `smsrecomp`, `pcerecomp`, `ndsrecomp`, `psprecomp` y `psxrecomp` (alcanzando 10/10).
- **`common/mips/src/decoder.cpp` (`:108-112, 126-130, 170-180, 476-487, 602-633`):** aislar estrictamente `MipsProfile::R3000A` para que jamás decodifique opcodes exclusivos de Allegrex/VFPU (`Clz`, `Madd`, `Max`, `Vfpu*`, `Beql`, `Movz`, etc.).
- **Opciones `config.split_every` y `config.interpreter_only`:** respetar ambas opciones en `{nds,psp,ps1}/recompiler/src/emitter.cpp` en lugar de `(void)config;`.
- **Eliminar `static` mutable en runtimes:** convertir `irq_depth` (`gba/runtime/src/runtime.cpp:129`) y `logged_once` (`psp/runtime/src/hle.cpp:572`) a miembros de instancia, y `g_min_level` (`common/src/log.cpp:8`) a `std::atomic<LogLevel>`.
- **Límite de recursión IRQ en MD:** añadir cota segura en `md_runtime_dispatch` (`md/runtime/src/`).

### 3.3 `SoftGpu3d` y `PspGe` — Corrección (P1) y Optimización (P2)
- **`common/gpu3d/src/soft_gpu3d.cpp`:**
  - Fix P1 (`:295`): no descartar `out_a == 0` en `BlendMode::Opaque` cuando `alpha_test_ref == 0`.
  - Fix P1 (`:217-224`): recortar contra `viewport_` y scissor rect (en vez de todo el framebuffer).
  - Fix P1 (`:243-245`): aplicar regla top-left fill para evitar doble rasterización en aristas compartidas.
  - Fix P1 (`:267-270`): interpolación perspective-correct de colores de vértice.
  - Opt P2 (`:235-333`): edge stepping incremental (`e0 += dy12`), aritmética entera fija para colores (sin `/255.0f` por píxel) y bitmask en `wrap_coord` cuando `width/height` sean potencia de 2.
- **`psp/runtime/src/ge.cpp`:**
  - Fix P1: aplicar `vp_xscale_/yscale_/zscale_/xcenter_/ycenter_/zcenter_` (`0x42..0x47`), `offset_x_/y_` (`0x4C/0x4D`), `blend_mode_` (`0xDF`), `CLUTFORMAT` (`0xC5` shift/mask/start-offset), scissor (`0xD4/0xD5`) y validar `list_id >= 0` antes de indexar `lists_`.
  - Opt P2 (`:500-577, 718`): reutilizar miembro `std::vector<Vertex3D>` (sin alloc en heap por draw) y cachear texturas decodificadas con invalidación por dirty-flag / cambio de dirección/CLUT.

### 3.4 Ampliación de PS1 (`Ps1BiosHle` & `Ps1Cdrom`) (P1)
- **`ps1/runtime/src/bios_hle.cpp`:** poblar tabla `C(xx)` (excepciones/IRQ handlers, `SysEnqIntRP`, `SysDeqIntRP`, `InitDefInt`, `ChangeClearRCnt`, etc.), completar gestión de heap (`InitHeap`, `malloc`/`free`), threads básicos, eventos (`OpenEvent`/`EnableEvent`/`TestEvent`/`DeliverEvent`) y root counters (`RCnt`).
- **`ps1/runtime/src/cdrom.cpp`:** implementar secuencia real de interrupciones `INT3` (ack) → `INT1` (sector listo) / `INT2` (completado), comandos `ReadN`/`ReadS`/`Setloc`/`SeekL`/`Getstat`/`Test`, soporte inicial de streaming XA-ADPCM y pistas CDDA.
- **Verificación E2E:** probar arranque (solo lectura, sin modificar `roms/`) de 2 juegos comerciales PS1 si están disponibles localmente, documentando resultados/hashes sin committear ROMs.

### 3.5 Cierre Spec 003, CI/Release y Limpieza (P1)
- **Rutas hardcodeadas y scripts:**
  - Eliminar `C:\Users\devel\tools\w64devkit\...`, `SDL3-3.4.20` y rutas personales de Wine/Proton en `studio/src/pipeline.cpp:119,164,1390`, `studio/src/packager.cpp:103-104,120-127` y `run-studio.bat:20,65` (sustituir por detección vía `PATH`, variables de entorno `DRAGON_SDL3_DIR`/`DRAGON_TOOLCHAIN_DIR` y resolución relativa al repo).
  - Actualizar `run-studio.bat` para compilar los 10 recompiladores + `dragon-studio`.
  - Actualizar `CMakeLists.txt:5` y `scripts/package-studio.sh:151-183` para reflejar las 10 consolas.
- **CI y Release (`.github/workflows/`):**
  - `release.yml:61`: incluir `mdrecomp`, `ndsrecomp`, `psprecomp`, `psxrecomp` y añadir job de release **Windows MinGW** con `ZLIB` (vía vcpkg/MSYS2/FetchContent según política del repo) y SDL3.
  - `ci.yml`: habilitar `ZLIB` en `windows-mingw` (para cubrir CSO en Windows CI) y evaluar job opcional de validación de Studio con SDL3.
- **Limpieza UI/repo:**
  - Eliminar carpeta muerta `studio/ui_prototypes/`.
  - No forzar fullscreen incondicional al abrir Studio (`studio/src/app.cpp:113,118`); abrir maximizado o restaurar tamaño/modo desde `settings.toml`.
- **Cierre Spec 003:**
  - Crear harness reutilizable de verificación lock-step `--verify` y habilitarlo en GB, GBA, SMS, PCE, MD, NDS, PSP y PS1 (alcanzando 10/10 runtimes).
  - Añadir configs TOML curados para títulos representativos (al menos 1 por familia pendiente donde haya validación verificable) y tests sintéticos de Nivel 0 faltantes en GB y GBA (`specs/003-ci-e2e-verificacion/tasks.md` 3.3–3.4).

### 3.6 Optimizaciones P2 y `common/frontend` (`SdlHost`)
- **Studio Library caché (`studio/src/library_view.cpp:263-265`):** cachear `ready_state` y ruta de ejecutable al cargar/modificar `library.toml` o pulsar "Refrescar" (cero escaneo de disco en el loop de 60 FPS).
- **Caché incremental `.o` (`studio/src/pipeline.cpp:600-624, 1636`):** dejar de llamar `remove_all(gen_dir)` antes de recompilar; emitir a directorio temporal y copiar solo archivos `.c`/`.h` cuyo contenido haya cambiado, preservando `.o` vigentes.
- **Disc I/O persistente + LRU CSO (`psp/runtime/src/loader.cpp:454-468`, `ps1/runtime/src/loader.cpp:277-287`):** mantener `std::ifstream` abierto en el loader (protegido si es concurrente) y añadir caché LRU (p. ej. 64 bloques) de bloques CSO descomprimidos.
- **Despacho nativo rápido (`{md,nds,psp,ps1}/runtime/src/{bus,runtime}.cpp`):** sustituir `std::unordered_map` en hot path por tabla ordenada contigua + caché directa de `4096` entradas.
- **PSP resume-entries nativos (`.orchestrator/research/psp-lifecycle-runtime.md`):** emitir etiquetas/tabla de reanudación tras syscalls bloqueantes (`sceDisplayWaitVblank`, `sceKernelDelayThread`, `sceKernelWaitSema`) para reanudar en C99 nativo sin caer al intérprete el resto de la función.
- **Host SDL3 compartido (`common/frontend/`):** extraer `dragon::SdlHost` (ventana, VSync, aspecto F8, CRT F9, fullscreen F11, save states F5/F7 + slots 0–9, audio stream, gamepads, CLI flags) y migrar los 10 `*/runtime/src/frontend.cpp` (~4,506 LOC → ~1,500 LOC), dejando lista la base para N64.

---

## 4. Criterios de Aceptación Verificables

1. **Studio `PlatformDescriptor`:** test en `studio_unit_tests` recorre las 10 consolas verificando tab, badge, color, extensiones, controles y nombre de herramienta desde una única fuente de verdad (sin `?` ni fallback a NES).
2. **Observabilidad 10/10:** los 10 recompiladores producen `generated/report.toml` válido; los 10 runtimes emiten formato `FALLBACK` parseado por `Pipeline` (verificado por test unitario).
3. **Decoder `R3000A`:** `dragon_mips_tests` verifica que opcodes exclusivos Allegrex/VFPU decodifican como `Unknown`/`Invalid` bajo `MipsProfile::R3000A`.
4. **`SoftGpu3d` y `PspGe`:** tests unitarios cubren pixel opaco con `alpha == 0`, scissor/viewport clipping, regla top-left fill sin doble blend, y `CLUTFORMAT` con shift/mask/start-offset.
5. **CI/Release:** `.github/workflows/release.yml` incluye los 10 recompiladores y build Windows; cero rutas `C:\Users\devel` o `anime-games-launcher` en el repositorio; `studio/ui_prototypes/` eliminado.
6. **Rendimiento verificable:** `draw_game_card` hace 0 llamadas de filesystem por frame en steady-state; recompilar sin cambios de código C reutiliza `.o` existentes; `--verify` responde y funciona en los 10 runtimes; `common/frontend` compila y pasa tests en las 10 plataformas.
7. **Build limpio:** 0 warnings en Linux (Clang/GCC) y Windows (MinGW con ZLIB) y 100% CTests en verde.
