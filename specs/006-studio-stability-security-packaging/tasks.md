# Tasks 006: Estabilidad, Seguridad de Studio, ROM Locator y Packager (Fase 1 — Bloque A / P0)

> **Spec Asociada:** [Spec 006](spec.md)
> **Estado:** COMPLETADA (2026-12-14 en `feats-and-fixes-2026` — `297/297` targets, `0` warnings, `61/61` CTests en verde)

---

## Base ya completada en `main` (`daeabce`)

- [x] **0.1** `dragon::find_rom_by_sha1()` y `resolve_rom_path()` base para NES/SNES/GB/GBC/GBA (Spec 003).
- [x] **0.2** Ejecución sin shell en la compilación principal de `Pipeline` (Spec 001, ADR-003).
- [x] **0.3** `studio_unit_tests`, `studio_library_tests` y `dragon_common_tests` en verde (`61/61` CTests).

---

## Fase A1: `common/process`, `common/sha1` streaming, `file_io` y `rom_locator`

- [x] **1.1 Crear `common/process` (`common/include/dragon/process.h`, `common/src/process.cpp`)**
  - [x] Implementar `quote_windows_arg()` conforme a MSDN/CommandLineToArgvW (escapando `"` y `\`).
  - [x] Implementar `run_process()` sin shell (`CreateProcessW` en Windows; `fork`+`execvp` con `envp` preparado antes de `fork` en POSIX).
  - [x] Implementar `open_in_file_manager()` sin shell (`ShellExecuteW` / `xdg-open` vía `execvp`).
- [x] **1.2 SHA-1 streaming y `file_io` seguro**
  - [x] Añadir `Sha1Hasher::update()` / `finalize_hex()` y `sha1_file_hex()` (chunks de 64 KiB) en `common/src/sha1.cpp`.
  - [x] Envolver `try_read_binary_file()` y `try_write_binary_file()` (`common/src/file_io.cpp:26,85`) en `try/catch` para cumplir `noexcept`.
- [x] **1.3 `rom_locator` completo (`common/src/rom_locator.cpp:66,93-94`)**
  - [x] Usar `sha1_file_hex()` en `find_rom_by_sha1()` (eliminar carga completa en RAM).
  - [x] Incluir todas las extensiones de las 10 consolas (case-insensitive) y permitir lista de extensiones por plataforma.
- [x] **1.4 Tests en `common/tests/common_tests.cpp`**
  - [x] Test de equivalencia `Sha1Hasher` streaming vs `sha1_hex`.
  - [x] Test de `quote_windows_arg()` con espacios, comillas y backslashes finales.
  - [x] Test de `resolve_rom_path()` para extensiones SMS/GG/PCE/MD/NDS/PSP/PS1.

---

## Fase A2: Concurrencia, ciclo de vida y seguridad en Studio + PS1 `.cue`

- [x] **2.1 Concurrencia en `Pipeline` (`studio/src/pipeline.cpp`)**
  - [x] Soltar `mutex_` en `diagnose_and_repair()` (`:2316-2330`) antes de llamar a `start_pipeline()`.
  - [x] Cambiar `Pipeline::stats()` (`:762-765`) a retorno por valor `RecompStats`.
  - [x] Sincronizar bajo `mutex_` `workspace_dir_`, `toml_path_`, `pipeline_start_time_` y `active_rom_` (`:725, 1604-1605, 1964, 1971, 1976, 2275`).
- [x] **2.2 Ciclo de vida SDL3 y threads en `CoverManager` y `StudioApp`**
  - [x] Reemplazar `std::thread(...).detach()` en `CoverManager::download_cover_async()` (`studio/src/cover_manager.cpp:242-283`) por hilos administrados con cancelación y `join()` en `shutdown()`.
  - [x] Mover toda llamada a `SDL_DestroyTexture`/`SDL_CreateTexture` al hilo principal (`pump_main_thread()`).
  - [x] Invocar `cover_mgr_.shutdown()` antes de `SDL_DestroyRenderer()`/`SDL_Quit()` en `StudioApp::shutdown()` (`studio/src/app.cpp:256-273`).
  - [x] Proteger `export_dir_buf_` en `StudioApp::on_export_folder_picked()` (`studio/src/app.cpp:171-174`).
- [x] **2.3 Eliminar `std::system()` y vulnerabilidades de Path Traversal**
  - [x] Migrar `cover_manager.cpp:219-225,253,300,345`, `app.cpp:83-95,512,524-536`, `library_view.cpp:170-183`, `studio_views.cpp:17-30`, `pipeline.cpp:387-398` a `common/process`.
  - [x] Eliminar `setenv()` post-`fork()` en `StudioApp::launch_portable_game()` (`app.cpp:512`).
  - [x] Validar `entry.sha1` hex estricto en `CoverManager` / `GameLibrary`.
  - [x] Validar `bin_name` dentro del directorio raíz en `scan_dir_for_executables()` (`studio/src/library.cpp:150-165`).
  - [x] Validar `FILE` relativo sin escape `..` en `parse_cue_first_bin()` (`ps1/runtime/src/loader.cpp:65`).
- [x] **2.4 Probe acotado en `rom_detector.cpp:94`**
  - [x] Evitar `read_binary_file()` de archivos completos `.bin`/`.iso` no reconocidos en el hilo UI.

---

## Fase A3: Unificación de `*_recomp_game_main.cpp`

- [x] **3.1 Actualizar `{sms,pce,md,nds,psp,ps1}/runtime/src/*_recomp_game_main.cpp` (y filtro de extensiones en `{nes,snes,gb,gba}`)**
  - [x] Usar `dragon::resolve_rom_path()`, respetar `DRAGON_GAME_TITLE`, comparación case-insensitive y validación SHA-1 en `roms/` junto al ejecutable.

---

## Fase A4: `Packager` standalone CMake, MinGW cross-compile y `classic_palette`

- [x] **4.1 `Packager` standalone CMake (`studio/src/packager.cpp:270-321,456-625`)**
  - [x] Copiar/compilar `common/gpu3d` (NDS/PSP) y `common/mips` (PSP/PS1) + soporte `ZLIB` en PSP.
  - [x] Escapar `"`/`$`/`;`/`\` en `clean_name` y `file_path` al generar `CMakeLists.txt`.
- [x] **4.2 Cross-compile Windows MinGW (`studio/src/pipeline.cpp:1418-1554`)**
  - [x] Compilar y enlazar los fuentes del runtime de plataforma y `common/{gpu3d,mips}` requeridos en `compile_windows_binary()`.
- [x] **4.3 Fix `WrongColors` GB/GBC (`studio/src/pipeline.cpp:2483-2485`)**
  - [x] Insertar `classic_palette = true` bajo `[game]` (no bajo `[output]`).
- [x] **4.4 Tests y verificación final**
  - [x] Añadir CTests de regresión para deadlock `diagnose_and_repair`, path traversal (`library`, `cover_manager`, `ps1 loader`), CMake standalone NDS/PSP/PS1 y `WrongColors` TOML.
  - [x] Ejecutar configure, build (0 warnings) y `ctest --output-on-failure` (100% verde).
