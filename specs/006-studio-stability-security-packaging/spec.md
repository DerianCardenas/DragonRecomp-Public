# Spec 006: Estabilidad, Concurrencia, Seguridad de Studio, ROM Locator Streaming y Packager (Fase 1 — Bloque A / P0)

> **Estado:** COMPLETADA (2026-12-14 en `feats-and-fixes-2026`)
> **Prioridad:** P0 (Crítico — primer bloque de ejecución en `feats-and-fixes-2026`)
> **Auditoría origen:** [`docs/audits/2026-12-14-code-review.md`](../../docs/audits/2026-12-14-code-review.md) (§2.1 ítems 1–4, 8–10, 12)
> **Dependencias:** Ninguna (bloque raíz de Fase 1; habilita Specs 008 y 009)
> **Alcance:** `common/` (`sha1`, `file_io`, `rom_locator`, nuevo `process`), `studio/` (`pipeline`, `cover_manager`, `app`, `library`, `library_view`, `studio_views`, `packager`, `rom_detector`), `{sms,pce,md,nds,psp,ps1}/runtime/src/*_recomp_game_main.cpp`, `ps1/runtime/src/loader.cpp`.

---

## 1. Resumen Ejecutivo y Problema

La auditoría integral del `2026-12-14` sobre `origin/main` (`daeabce`) confirmó que las 10 consolas y Studio compilan sin warnings (`296/296` targets, `61/61` CTests), pero reveló defectos **P0** en estabilidad multihilo, seguridad de subprocesos, carga de ROMs grandes y empaquetado portable:

1. **Deadlock determinista y data races en Studio:** `Pipeline::diagnose_and_repair()` causa self-deadlock en `mutex_`; `Pipeline::stats()` devuelve referencia a memoria compartida tras soltar el lock; `CoverManager::download_cover_async()` usa `std::thread::detach()` con UAF potencial y llama a `SDL_DestroyTexture()` fuera del hilo principal; `StudioApp::shutdown()` destruye el `SDL_Renderer` antes de destruir `cover_mgr_`.
2. **Inyección de comandos OS y Path Traversal:** cuatro rutas en Studio interpolan strings a `std::system()`; `launch_portable_game()` llama a `setenv()` tras `fork()`; `CreateProcessA` en Windows no escapa `"` internos ni `\` finales; `entry.sha1`, `bin_name` en `run.sh`/`run.bat` y `FILE` en `.cue` (PS1) carecen de validación contra `..`.
3. **Resolución de ROMs rota en 6/10 consolas y riesgo de OOM:** `dragon::resolve_rom_path()` solo incluye 6 extensiones (NES/SNES/GB/GBC/GBA), rompiendo paquetes portables de SMS/GG y PCE; MD/NDS/PSP/PS1 ignoran `resolve_rom_path()` y SHA-1; `find_rom_by_sha1()` y `detect_rom()` leen archivos completos en RAM (fatal con ISOs PSP/PS1 de 700 MB–1.5 GB); `try_read_binary_file`/`try_write_binary_file` violan `noexcept`.
4. **Empaquetado CMake standalone y cross-compile MinGW rotos + `classic_palette` corrupto:** `Packager` omite `common/gpu3d`, `common/mips`, `zlib` y escaping CMake para NDS/PSP/PS1; `Pipeline::compile_windows_binary()` jamás compila ni enlaza ningún `*_runtime`; la acción `WrongColors` inserta `classic_palette = true` bajo `[output]` en vez de `[game]`, rompiendo `gbrecomp`.

---

## 2. Estado Actual (Ya Trabajado vs. Pendiente)

### Ya completado en `main` (`daeabce`)
- [x] Infraestructura base de `dragon::find_rom_by_sha1()` y `dragon::resolve_rom_path()` en `common/src/rom_locator.cpp` (Spec 003, ADR-007).
- [x] Uso de `resolve_rom_path()` con SHA-1 en `nes`, `snes`, `gb` y `gba` `*_recomp_game_main.cpp`.
- [x] Subproceso sin shell (`execvp`/`CreateProcessA`) ya introducido en la compilación principal de `studio/src/pipeline.cpp` (Spec 001, ADR-003).
- [x] UI Obsidian + Preferencias + Biblioteca portable en `studio/` (Specs 004 y 005).
- [x] Suites `studio_unit_tests`, `studio_library_tests` y `dragon_common_tests` en verde.

### Pendiente (alcance de esta spec)
- [ ] Eliminar deadlock, data races, UAF y violaciones de hilo SDL3 en `Pipeline`, `CoverManager` y `StudioApp`.
- [ ] Crear `common/process` y eliminar el 100% de llamadas a `std::system()`, `setenv()` post-`fork()` y escapes rotos de `CreateProcess`.
- [ ] Validar `sha1` hex, `bin_name` y `FILE` en `.cue` contra path traversal.
- [ ] Implementar SHA-1 por streaming (64 KiB, O(1) RAM), soportar las 10 consolas en `resolve_rom_path()`, unificar los 10 `*_recomp_game_main.cpp`, evitar OOM en `detect_rom()` y corregir `noexcept` en `file_io.cpp`.
- [ ] Corregir `Packager` standalone CMake (NDS/PSP/PS1 + escaping), `Pipeline::compile_windows_binary()` (MinGW runtime linking) y `WrongColors` (`classic_palette` bajo `[game]`).

---

## 3. Requisitos Técnicos Detallados

### 3.1 Concurrencia y ciclo de vida en Studio
- **`Pipeline::diagnose_and_repair` (`studio/src/pipeline.cpp:2316-2330`):** soltar `mutex_` (copiar `RomInfo current_rom` en un bloque acotado) antes de invocar `start_pipeline(current_rom)` o usar helper interno `start_pipeline_locked()`.
- **`Pipeline::stats()` y miembros compartidos (`studio/src/pipeline.cpp:725,762-765,1604-1605,1964,1971,1976,2275`):** cambiar firma a retornar **por valor** (`RecompStats stats() const;`) y proteger bajo `mutex_` todo acceso de lectura/escritura a `stats_`, `workspace_dir_`, `toml_path_`, `pipeline_start_time_` y `active_rom_`.
- **`StudioApp::on_export_folder_picked` (`studio/src/app.cpp:171-174`):** depositar el resultado del callback SDL en una cola/string protegida por `std::mutex` y aplicarlo a `export_dir_buf_` en el hilo principal durante el frame loop.
- **`CoverManager` (`studio/src/cover_manager.cpp:242-283`) y `StudioApp::shutdown()` (`studio/src/app.cpp:256-273`):**
  - Reemplazar `std::thread(...).detach()` por hilos gestionados (`std::jthread` o worker pool/lista de hilos con bandera atómica `cancel_requested_` y `join()` en `shutdown()`/`~CoverManager()`).
  - Nunca invocar `SDL_DestroyTexture()` ni `SDL_CreateTexture()` desde hilos secundarios; encolar resultados/invalidaciones hacia el hilo principal y procesarlos en `CoverManager::pump_main_thread()`.
  - En `StudioApp::shutdown()`, invocar explícitamente `cover_mgr_.shutdown()` (destruyendo texturas y uniendo hilos) **antes** de `SDL_DestroyRenderer()` y `SDL_Quit()`.

### 3.2 Seguridad de subprocesos (`common/process`) y Path Traversal
- **Módulo compartido `common/include/dragon/process.h` + `common/src/process.cpp`:**
  - `run_process(argv, options)` sin shell:
    - Windows: `CreateProcessW` con función de quoting conforme a MSDN/CommandLineToArgvW (escapando `"` internos y duplicando `\` precedentes a `"` o al cierre).
    - Linux/POSIX: `fork()` + `execvp()` (o `posix_spawn`), preparando `envp` **antes** de `fork()` (sin llamar `setenv()` en el hijo post-`fork()`).
  - `open_in_file_manager(path)` sin shell: `ShellExecuteW(nullptr, L"open", ...)` en Windows; `fork` + `execvp("xdg-open", ...)` en Linux.
  - `download_url_to_file(url, dest_path)`: invocar `curl` vía `run_process({"curl", "-fsSL", "--max-time", "15", "-o", dest_path, url})` validando esquema `https://` estricto.
- **Eliminar toda llamada a `std::system()`** en:
  - `studio/src/cover_manager.cpp:219-225, 253, 300, 345`
  - `studio/src/app.cpp:83-95, 512, 524-536`
  - `studio/src/library_view.cpp:170-183`
  - `studio/src/studio_views.cpp:17-30`
  - `studio/src/pipeline.cpp:387-398`
- **Validaciones anti Path Traversal:**
  - `CoverManager` / `GameLibrary`: validar que `entry.sha1` sea exactamente 40 caracteres hexadecimales `[0-9a-fA-F]` (o sanitizar estrictamente sin separadores ni `..`) antes de construir `covers_dir() / (sha1 + ".png")`.
  - `scan_dir_for_executables()` (`studio/src/library.cpp:150-165`): resolver `weakly_canonical(dir / bin_name)` y exigir que permanezca estrictamente dentro de `weakly_canonical(dir)`.
  - `parse_cue_first_bin()` (`ps1/runtime/src/loader.cpp:65`): rechazar rutas absolutas o que escapen del directorio del `.cue` mediante `..`.

### 3.3 `rom_locator` streaming, extensiones de las 10 consolas y `file_io`
- **Streaming SHA-1 (`common/include/dragon/sha1.h`, `common/src/sha1.cpp`):**
  - Exponer `class Sha1Hasher` con `update(const uint8_t* data, size_t len)` y `finalize_hex()`.
  - Añadir helper `sha1_file_hex(const std::filesystem::path&)` que lea en bloques fijos de `64 KiB` (memoria O(1)).
- **`common/src/rom_locator.cpp:66,93-94`:**
  - Reemplazar `read_binary_file()` por `sha1_file_hex()` en `find_rom_by_sha1()`.
  - Soportar parámetro opcional de extensiones por plataforma y default con **todas las extensiones de las 10 consolas** (case-insensitive): `.nes`, `.sfc`, `.smc`, `.gb`, `.gbc`, `.gba`, `.sms`, `.gg`, `.pce`, `.sgx`, `.md`, `.bin`, `.gen`, `.smd`, `.nds`, `.iso`, `.cso`, `.pbp`, `.elf`, `.prx`, `.cue`, `.psexe`, `.psx`.
- **Unificar los 10 `*_recomp_game_main.cpp`:**
  - Actualizar `md`, `nds`, `psp` y `ps1` `*_recomp_game_main.cpp` (y verificar `sms`, `pce`) para usar `dragon::resolve_rom_path()`, `DRAGON_GAME_TITLE`, comparación de extensiones case-insensitive y validación SHA-1 en `roms/` junto al ejecutable.
- **`studio/src/rom_detector.cpp:94`:**
  - Limitar lectura en fallback de `.bin`/`.iso` desconocidos (probe de cabecera acotado, p. ej. ≤ 1 MiB o inspección ISO9660/magic streaming) para no cargar 1.5 GB en el hilo UI.
- **`common/src/file_io.cpp:26,85`:**
  - Capturar `std::exception` (incl. `std::bad_alloc`) dentro de `try_read_binary_file()` y `try_write_binary_file()` para honrar el contrato `noexcept` sin llamar `std::terminate()`.

### 3.4 `Packager` standalone CMake, MinGW cross-compile y fix `classic_palette`
- **`Packager::bundle_runtime_sources()` y `create_standalone_cmake()` (`studio/src/packager.cpp:270-321, 456-625`):**
  - Copiar y compilar `common/gpu3d` (para NDS y PSP) y `common/mips` (para PSP y PS1) cuando la plataforma lo requiera.
  - Añadir detección opcional/obligatoria de `ZLIB` en el CMake standalone de PSP (`find_package(ZLIB QUIET)` + `DRAGON_HAVE_ZLIB`).
  - Escapar correctamente caracteres especiales de CMake (`"`, `$`, `;`, `\`) al emitir `clean_name` y `file_path`.
- **`Pipeline::compile_windows_binary()` (`studio/src/pipeline.cpp:1418-1554`):**
  - Compilar y enlazar los fuentes/bibliotecas del runtime de la plataforma seleccionada (más `common/gpu3d` y `common/mips` cuando corresponda) con el toolchain MinGW (`x86_64-w64-mingw32-g++`) en lugar de enlazar únicamente `rom_locator`/`sha1`/`file_io`.
- **`WrongColors` en GB/GBC (`studio/src/pipeline.cpp:2483-2485`):**
  - Escribir `classic_palette = true` bajo la sección `[game]` en `game.toml` (en concordancia con `common/src/config.cpp:149, 232`).

---

## 4. Criterios de Aceptación Verificables

1. **Cero `std::system(` en `studio/`**: búsqueda en `studio/` devuelve 0 coincidencias.
2. **Concurrencia verificada**: test unitario de `Pipeline::diagnose_and_repair(FreezeOnBoot)` completa sin deadlock; `Pipeline::stats()` retorna por valor; `CoverManager` destruye sus texturas en hilo principal antes de `SDL_DestroyRenderer()` y hace `join()` limpio al destruir.
3. **Seguridad verificada por CTest**:
   - Tests de quoting Windows (`"`, `\`, espacios) y rechazo de `../` en `library.cpp` (`scan_dir_for_executables`), `cover_manager.cpp` (`sha1` inválido) y `ps1/runtime/src/loader.cpp` (`parse_cue_first_bin`).
4. **Streaming SHA-1 y `rom_locator` 10 consolas**:
   - Test unitario compara `Sha1Hasher` en chunks (64 KiB) contra `sha1_hex()` con resultado idéntico.
   - Test unitario verifica que `resolve_rom_path()` encuentra ROMs de SMS, GG, PCE, MD, NDS, PSP y PS1 por SHA-1 con nombres distintos y extensiones en mayúsculas/minúsculas.
   - `try_read_binary_file` en rutas/errores devuelve `false` sin terminar el proceso.
5. **Packager y `classic_palette`**:
   - Test unitario genera un proyecto CMake standalone para NDS, PSP y PS1 y valida la presencia de `common/gpu3d`, `common/mips`, `ZLIB` y escaping de nombres con `$`/`;`/`"`.
   - Test unitario verifica que reparar `WrongColors` en GB produce un `game.toml` válido aceptado por `dragon::load_config()`.
6. **Build limpio**: 0 warnings en GCC/Clang/MinGW y 100% de CTests en verde.
