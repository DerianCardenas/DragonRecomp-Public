# Plan 006: Estabilidad, Seguridad de Studio, ROM Locator Streaming y Packager

> **Spec Asociada:** [Spec 006](spec.md)
> **Rama de trabajo:** `feats-and-fixes-2026`

---

## 1. Estrategia de Implementación

Se divide en 4 bloques autocontenidos que pueden aterrizarse en commits pequeños y verificables sobre `feats-and-fixes-2026`:

### Fase A1 — Utilidades `common/process`, `common/sha1` streaming y `file_io` seguro
- **Archivos:**
  - `common/include/dragon/process.h` (nuevo)
  - `common/src/process.cpp` (nuevo)
  - `common/include/dragon/sha1.h`, `common/src/sha1.cpp`
  - `common/src/file_io.cpp`
  - `common/include/dragon/rom_locator.h`, `common/src/rom_locator.cpp`
  - `common/CMakeLists.txt`, `common/tests/common_tests.cpp`
- **Trabajo:**
  1. Implementar `dragon::quote_windows_arg()`, `dragon::run_process()` (sin shell, envp preparado pre-`fork`), `dragon::open_in_file_manager()`.
  2. Añadir `dragon::Sha1Hasher` incremental y `dragon::sha1_file_hex()` con buffer de `64 KiB`.
  3. Proteger `try_read_binary_file`/`try_write_binary_file` con `try/catch (...)` preservando `noexcept`.
  4. Ampliar `resolve_rom_path()` a las 10 consolas (extensiones case-insensitive) usando `sha1_file_hex()`.

### Fase A2 — Concurrencia, ciclo de vida y seguridad en Studio
- **Archivos:**
  - `studio/include/studio/pipeline.h`, `studio/src/pipeline.cpp`
  - `studio/include/studio/cover_manager.h`, `studio/src/cover_manager.cpp`
  - `studio/include/studio/app.h`, `studio/src/app.cpp`
  - `studio/src/library.cpp`, `studio/src/library_view.cpp`, `studio/src/studio_views.cpp`
  - `studio/src/rom_detector.cpp`
  - `ps1/runtime/src/loader.cpp`
- **Trabajo:**
  1. Soltar `mutex_` en `Pipeline::diagnose_and_repair()` antes de `start_pipeline()`; retornar `RecompStats` por valor; proteger `workspace_dir_`, `toml_path_`, `pipeline_start_time_`, `active_rom_`.
  2. Proteger `export_dir_buf_` con mutex/cola en `StudioApp::on_export_folder_picked`.
  3. Refactorizar `CoverManager` a worker administrado con cancelación + `pump_main_thread()` para toda operación `SDL_Texture`; invocar `cover_mgr_.shutdown()` antes de `SDL_DestroyRenderer()` en `StudioApp::shutdown()`.
  4. Reemplazar todas las llamadas a `std::system()` por `dragon::run_process()` / `dragon::open_in_file_manager()`.
  5. Validar `entry.sha1` hex, `bin_name` en `scan_dir_for_executables()` y `FILE` en `parse_cue_first_bin()`.
  6. Acotar lectura de fallback en `rom_detector.cpp` para no cargar ISOs completas en el hilo UI.

### Fase A3 — Unificación de `*_recomp_game_main.cpp` (10 consolas)
- **Archivos:**
  - `{sms,pce,md,nds,psp,ps1}/runtime/src/*_recomp_game_main.cpp`
- **Trabajo:**
  1. Adoptar `dragon::resolve_rom_path()` con las extensiones específicas de cada plataforma, soporte de `DRAGON_GAME_TITLE` y búsqueda SHA-1 en `roms/` adyacente al ejecutable.

### Fase A4 — `Packager` standalone CMake, MinGW cross-compile y `classic_palette`
- **Archivos:**
  - `studio/src/packager.cpp`
  - `studio/src/pipeline.cpp`
  - `studio/tests/studio_unit_tests.cpp`, `studio/tests/library_tests.cpp`
- **Trabajo:**
  1. Actualizar `bundle_runtime_sources()` y `create_standalone_cmake()` para incluir `common/gpu3d` (NDS/PSP), `common/mips` (PSP/PS1), `ZLIB` opcional (PSP) y helper `cmake_escape()`.
  2. Completar `compile_windows_binary()` para compilar/enlazar el runtime de la plataforma activa y sus dependencias `common/*` en cross-compilación MinGW.
  3. Corregir `WrongColors` en `pipeline.cpp:2483-2485` para insertar `classic_palette = true` bajo `[game]`.
  4. Añadir cobertura en `studio_unit_tests` y `common_tests`.

---

## 2. Riesgos y Mitigaciones

| Riesgo | Mitigación |
|---|---|
| Regresiones en compilación Windows MinGW vs Linux en `common/process` | Validar en Windows local y en matriz CI (`linux-clang`, `linux-gcc`, `windows-mingw`). |
| Deadlock oculto si `CoverManager::shutdown()` espera un callback que requiere el hilo principal | El hilo worker nunca bloquea esperando al hilo principal; solo encola resultados en una cola protegida por mutex y revisa `cancel_requested_`. |
| Ruptura de firmas en `*_recomp_game_main.cpp` con ejecutables existentes | Mantener compatibilidad con `--rom <path>`, `--save-state`, `--crt`, `--fullscreen`, `--verify` y argumentos posicionales. |
