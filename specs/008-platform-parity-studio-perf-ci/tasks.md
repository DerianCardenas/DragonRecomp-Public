# Tasks 008: Paridad de Plataformas, Refactor Studio, 3D/PS1, CI y Rendimiento (Fase 1 — Bloque C / P1–P2)

> **Spec Asociada:** [Spec 008](spec.md)
> **Estado:** EN PROGRESO — Fase C1 iniciada el 2026-12-22. Tareas **1.1** (`PlatformDescriptor` /
> `PlatformRegistry`), **1.2** (paridad NDS/PSP/PS1 en Studio) y **1.3** (rutas personales,
> workflows, scripts y código muerto) cerradas. Siguiente: **2.1** (formato único `FALLBACK`
> en 10/10 consolas). Base previa marcada `[x]`.

---

## Base ya completada en `main` (`daeabce`)

- [x] **0.1** `report.toml` emitido en 5/10 recompiladores (`nes`, `snes`, `gb`, `gba`, `md`).
- [x] **0.2** `--verify` lock-step en 2/10 runtimes (`nes`, `snes`).
- [x] **0.3** `SoftGpu3d` `DepthFunc` 8 modos + `CLEARMODE` y `PspGe` `GU_SPRITES` + swizzle-stride (PR #2).
- [x] **0.4** CI hosted 3/3 en verde (`linux-clang`, `linux-gcc`, `windows-mingw`).

---

## Fase C1: `PlatformDescriptor`, Studio UI/Biblioteca, Scripts y CI/Release (P1)

- [x] **1.1 Crear `PlatformDescriptor` / `PlatformRegistry` (`studio/include/studio/platform_registry.h`, `studio/src/platform_registry.cpp`)** *(2026-12-22)*
  - [x] Definir tabla única para las 12 entradas de plataforma (`nes`, `snes`, `gb`, `gbc`, `gba`, `sms`, `gg`, `genesis`, `nds`, `psp`, `ps1`; `gbc` y `gg` comparten runtime con `gb` y `sms`). Inicializadores designados C++20, sin ImGui ni SDL en el header para poder probarla headless. Campos: `key`/`short_name`/`full_name`/`detail_name`/`combo_label`, `system_dir`/`recomp_tool`/`runtime_lib`/`game_main`, `cover_system`, color de badge, `console_tab`/`manual_import_index` y los interruptores `single_file_recomp`/`needs_gpu3d`/`needs_mips`/`needs_zlib`/`needs_sms_psg`.
  - [x] Reemplazar las cadenas `if/else if` y `switch` de metadatos: `console_tab_for_platform()` y los dos `switch` de índice de combo + el array `kPlatforms`/`kPlatformKeys` (`app.cpp`), `platform_key()` (`library.cpp`), `platform_color()`/`platform_short()`/`platform_full_name()` y el array de pestañas (`library_view.cpp`), `rom_platform_badge()`/`rom_platform_display_name()` (`studio_views.cpp`), `platform_subdir`/`runtime_dir`+`runtime_lib_name`+`main_cpp_name` (x2) /`tool_name`/`--single-file` (`pipeline.cpp`), `platform_str` y `needs_gpu3d`/`needs_mips`/`needs_zlib`/`needs_sms_psg` (`packager.cpp`), `get_system_name()` (`cover_manager.cpp`) y `RomInfo::platform_name()` (movido de `rom_detector.h` a `rom_detector.cpp`). Neto: **−505/+335 líneas**.
  - [x] 4 tests nuevos en `studio_unit_tests` (cobertura de los 12 enumeradores, unicidad de claves, `index == fila`, 10 pestañas sin huecos, coherencia `system_dir`↔`runtime_lib`↔`game_main`, interruptores de build y acuerdo con `platform_key()`/`platform_name()`/`get_system_name()`). `ctest` **64/64**, build sin warnings en Clang y GCC 16.2.1.
  - [x] Las tablas de **controles por consola** también se movieron al registro (`platform_controls()`), con el bullet de controles de 1.2.
- [x] **1.2 Completar soporte NDS/PSP/PS1 en Studio** *(2026-12-22)*
  - [x] Corregir `console_tab_for_platform()` (`app.cpp:289-303`) — antes devolvía la pestaña NES para NDS/PSP/PS1 — y el modal de importación manual (`app.cpp:359-407, 641-674`): PSP y PS1 caían al `default` y heredaban la consola de la pestaña activa.
  - [x] **Filtro de archivos** de la importación manual (`app.cpp:316-318`): se construye desde `dragon::all_rom_extensions()`, la misma lista de 10 consolas que usa el localizador de ROMs; antes se quedaba en Genesis y el diálogo no veía `.nds`/`.iso`/`.cso`/`.pbp`/`.cue`.
  - [x] Corregir `platform_color()` y `platform_short()` (`library_view.cpp:38-80`): NDS/PSP/PS1 se dibujaban con el gris de respaldo y badge `"?"`; ahora tienen color propio y badge correcto.
  - [x] Corregir `kExcludedExts` (`library.cpp`): la detección del ejecutable portable excluía a mano solo NES/SNES/GB/GBC/GBA, así que en un paquete de PSP un `.prx`/`.elf` (ELF real) se tomaba por el binario del juego. Ahora excluye `all_rom_extensions()` completo. La **búsqueda SHA-1** ya usaba `dragon::all_rom_extensions()` desde la Spec 006, no requería cambio.
  - [x] Corregir ramas `run_worker()` (PSP y PS1 caían en la rama de Game Boy y registraban `mbc_type_str` vacío y "0 KB" para un disco de cientos de MB), `optimize_and_recompile()` (el respaldo a intérprete se ofrecía solo hasta GBA; ahora lo deciden `honours_interpreter_only` del registro, que habilita SMS/GG, PCE y Genesis y deja fuera NDS/PSP/PS1 hasta la tarea 2.4, porque sus recompiladores todavía ignoran la bandera) y los **controles por consola** del `README.txt` (`packager.cpp`): las dos versiones del README, Linux y Windows, imprimían la lista NES/SNES fija para cualquier consola; ahora emiten la tabla real desde `platform_controls()`, más los atajos F5/F7/F11/F9/F8.
  - [x] 4 tests nuevos: esquemas de control de las 12 consolas, correspondencia de `honours_interpreter_only` con los recompiladores que de verdad leen la bandera, rechazo de ROMs en la detección del ejecutable portable (**visto fallar** sin el arreglo: `EBOOT.PRX` ganaba sobre el binario real) y contenido del README por consola (NES vs PSP).
- [x] **1.3 Limpieza de rutas personales, workflows, scripts y código muerto** *(2026-12-22, commit `cb8968b` [T03])*
  - [x] Rutas personales fuera: `pipeline.cpp` (toolchain de Windows y copia de `SDL3.dll`) y `packager.cpp` (búsqueda de `SDL3.dll`/`libSDL3.so`) resuelven ahora por `DRAGON_TOOLCHAIN_DIR` / `DRAGON_SDL3_DIR` (lista separada por el separador de `PATH`; cada entrada se prueba también como `bin`, `lib` y `x86_64-w64-mingw32/bin`), después instalaciones genéricas (`C:\tools`, `msys64`, vcpkg, `%USERPROFILE%\tools`, `/usr/...`) y después rutas relativas al repo. Se eliminaron las dos rutas Wine/Proton personales y el `SDL3` con versión fijada: ahora se recorre cualquier carpeta `SDL3*` bajo `%USERPROFILE%\tools`. `pipeline.cpp` reutiliza además `Packager::find_system_sdl3_dll()` como último candidato, y `find_system_sdl3_library()` honra `DRAGON_SDL3_DIR` también en Linux.
  - [x] `run-studio.bat`: honra ambas variables, descubre `SDL3*` sin fijar versión y compila `dragon-studio` **más los 10 recompiladores**, no solo Studio. `CMakeLists.txt:5` y el `.desktop`/`README.txt` que escribe `scripts/package-studio.sh` nombran ya las 10 consolas (la lista de binarios del script estaba completa desde antes).
  - [x] `.github/workflows/release.yml`: el job Linux construye también `mdrecomp`, `ndsrecomp`, `psprecomp` y `psxrecomp`, y se añadió el job **`package-windows`** (MSYS2/UCRT64 con SDL3 + ZLIB) que empaqueta con el nuevo `scripts/package-studio-windows.sh` (binarios, las DLL que resuelve `ldd` dentro del prefijo MinGW, assets, `knowledge`, lanzador y README). `ci.yml`: `windows-mingw` pasa de `choco mingw` a MSYS2/UCRT64 con `zlib`, así que `DRAGON_HAVE_ZLIB` queda definido y el camino CSO del runtime PSP por fin se cubre en el CI de Windows.
  - [x] `studio/ui_prototypes/` eliminado (HTML, QML, Slint, Tauri; ningún build lo referenciaba) y fuera el fullscreen incondicional: `StudioApp::init()` crea la ventana con el tamaño/modo de `settings.toml` (nueva tabla `[window]`, maximizado por defecto, nunca fullscreen forzado) y `shutdown()` guarda cómo quedó. F11 sigue alternando fullscreen en caliente.
  - [x] Nueva guardia `no_personal_paths` (CTest, `scripts/check_no_personal_paths.cmake`): recorre fuentes, scripts, workflows y `CMakeLists` (sin `third_party/`, `build/`, `generated/`) y falla si reaparece `C:\Users\devel`, `anime-games-launcher`, `xodus-nexus` o un `SDL3` con versión fijada. **Vista fallar** reintroduciendo la ruta a propósito. Corre con `DRAGON_BUILD_STUDIO=OFF`, así que también vigila el CI hospedado.
  - [x] 2 tests de Studio: los campos `[window]` en el round trip de `settings.toml` y `test_studio_window_settings` (defaults maximizado/no-fullscreen sin archivo, round trip de geometría en ventana, tabla `[window]` presente en el TOML y recorte de un tamaño corrupto). `ctest` **65/65** en Clang 21 y GCC 16.2.1, sin warnings nuevos.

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
