# Auditoría Integral de Estado y Code Review — DragonRecomp (2026-12-14)

- **Fecha:** 2026-12-14
- **Commit revisado (`HEAD` == `origin/main`):** `daeabce16c3f0a122e6cf23921a259d809e24add` (`Merge pull request #3 from DerianCardenas/DerianCardenas/sync-memory-context`)
- **Rama de trabajo para remediación:** `feats-and-fixes-2026`
- **Modo de auditoría:** Solo lectura sobre `origin/main` (compilación verificada en directorio temporal gitignored `build-review/`, eliminado al concluir).
- **Entorno de verificación:** Windows x64, GCC `16.2.0` (`w64devkit`), CMake `4.4.4`, Ninja, SDL3 `3.4.20`.
- **Specs derivadas:**
  - [Spec 006 — Fase 1 / Bloque A (P0): Estabilidad, Concurrencia, Seguridad, ROM Locator y Packager](../../specs/006-studio-stability-security-packaging/spec.md)
  - [Spec 007 — Fase 1 / Bloque B (P0): Fixes Críticos de Emisor/Runtime PS1, PSP, NDS y Save States](../../specs/007-ps1-psp-nds-runtime-emitter-fixes/spec.md)
  - [Spec 008 — Fase 1 / Bloque C (P1/P2): Paridad de Plataformas, Refactor Studio, 3D, CI y Rendimiento](../../specs/008-platform-parity-studio-perf-ci/spec.md)
  - [Spec 009 — Fase 2: Prerequisitos MIPS/GPU3D y Plan Incremental N64 (`N64-A` / `N64-B`)](../../specs/009-n64-recomp-prerequisites-and-milestones/spec.md)

---

## 1. Estado Real del Proyecto

### 1.1 Build y pruebas ejecutadas

Se ejecutó una compilación completa en directorio temporal gitignored (`build-review/`):

```powershell
cmake -S . -B build-review -G Ninja -DCMAKE_BUILD_TYPE=Debug `
  -DCMAKE_PREFIX_PATH="$env:USERPROFILE\tools\SDL3-3.4.20\x86_64-w64-mingw32" `
  -DDRAGON_BUILD_STUDIO=ON -DDRAGON_BUILD_TESTS=ON
cmake --build build-review
ctest --test-dir build-review --output-on-failure
```

| Verificación | Resultado | Detalle |
|---|---|---|
| Configure (10 consolas + `common` + `studio` + tests) | **OK** (`12.5s`) | SDL3 3.4.20 detectado en todos los runtimes y Studio. **Aviso:** `PSP runtime: ZLIB not found (CSO compressed ISO disabled)` en Windows/MinGW. |
| Build completo (`296/296` targets) | **OK** (`exit 0`) | **0 warnings** con `-Wall -Wextra -Wpedantic` en GCC 16.2.0. |
| CTest (`61` suites) | **61/61 OK** (`exit 0`, `127.04s`) | **56 passed**, **5 skipped** (código `77`, ROM-gated sin ROM comercial): `nes_smb_recomp_test`, `smb_boot_test`, `dk_boot_test`, `snes_smb_recomp_test`, `smb_snes_boot_test`. `studio_unit_tests` (`30.0s`) y `studio_library_tests` (`0.84s`) pasan. |

### 1.2 Arquitectura y Docs vs. Código Real

El repositorio suma **~89,600 LOC** en 12 módulos (`common` 2.9k, `nes` 9.0k, `snes` 12.1k, `gb` 7.9k, `gba` 9.6k, `sms` 4.8k, `pce` 4.7k, `md` 6.8k, `nds` 7.8k, `psp` 7.9k, `ps1` 5.8k, `studio` 10.5k). Se identificaron cinco discrepancias importantes entre lo afirmado en documentación previa (`docs/ROADMAP.md`, `docs/MILESTONES.md`, `README.md`) y el código real:

1. **`common/gpu3d` es 100% CPU software (`SoftGpu3d`)**: `docs/ROADMAP.md` mencionaba "Backend GPU 3D compartido (`common/gpu3d` sobre SDL3_GPU / Vulkan)", pero no existe ningún backend Vulkan ni `SDL3_GPU`; solo existe `common/gpu3d/src/soft_gpu3d.cpp` (336 LOC).
2. **PS1 no usa OpenBIOS ni `common/gpu3d`**: `docs/ROADMAP.md` mencionaba "OpenBIOS (MIT)" y "Backend GPU 3D", pero el código implementa un HLE mínimo propio de 341 LOC (`ps1/runtime/src/bios_hle.cpp`, tabla `C(xx)` totalmente vacía) y un rasterizador software propio (`ps1/runtime/src/gpu.cpp`).
3. **`ndsrecomp` es un wrapper de intérprete instrucción-por-instrucción (~95%)**: `nds/recompiler/src/emitter.cpp:45-149` solo traduce `B`/`BL`/`BLX`, `BX LR`, `CLZ` y ramas locales Thumb; **toda otra instrucción ARM/Thumb** emite `nds_runtime_step(cpu)` + chequeo de `next_event` + chequeo de PC, resultando más lento que el intérprete puro.
4. **Cobertura real de verificación (Spec 003)**:
   - Solo **4 configs TOML** existen en todo el repo (`nes/games/dk`, `nes/games/smb`, `snes/games/smb_snes`, `snes/games/smw`). Cero configs committeados para GB/GBC, GBA, SMS/GG, PCE, Genesis, NDS, PSP o PS1.
   - `report.toml` solo lo emiten **5/10** recompiladores (`nes`, `snes`, `gb`, `gba`, `md`). Falta en `sms`, `pce`, `nds`, `psp`, `ps1`.
   - `--verify` (lock-step diferencial contra intérprete) solo existe en **2/10** runtimes (`nes`, `snes`).
5. **CI y Release desactualizados**:
   - `.github/workflows/ci.yml` compila siempre con `-DDRAGON_BUILD_STUDIO=OFF` (Studio no se valida en CI hosted).
   - `.github/workflows/release.yml:61` solo compila hasta `pcerecomp` (faltan `mdrecomp`, `ndsrecomp`, `psprecomp`, `psxrecomp`) y solo tiene job Linux (sin release Windows aunque `README.md:5` enlaza a Windows Studio Portable).
   - `scripts/package-studio.sh:151-183` y `CMakeLists.txt:5` mantienen descripciones viejas (omiten MD/NDS/PSP/PS1).

### 1.3 Estado Real por Consola

| Plataforma | Recomp / Runtime | Estado real | Madurez y brechas principales |
|---|---|---|---|
| **NES** (`nes/`) | `nesrecomp` / `nes_runtime` | **Maduro** | `nestest` en CI, DK con golden-hash, SMB nativo 0 fallbacks, mappers 0/1/2/3/4/40/99/189, `--verify`, `report.toml`. SMB2J hack corre en `interpreter_only`. |
| **SNES** (`snes/`) | `snesrecomp` / `snes_runtime` | **Maduro** | 65816 + variantes M/X, S-PPU Modes 0–7, HDMA, SPC700/S-DSP, `--verify`, `report.toml`. SMB SNES, ALTTP, SF5 hack, Lost Levels nativos; SMW en `interpreter_only` (código dinámico WRAM). |
| **GB/GBC** (`gb/`) | `gbrecomp` / `gb_runtime` | **Funcional / sin E2E** | SM83, DMG/CGB PPU, APU, MBC1/3/5+RTC, `report.toml`. Sin `--verify` ni configs de juegos/boot tests en repo. |
| **GBA** (`gba/`) | `gbarecomp` / `gba_runtime` | **Funcional con límites** | ARM/Thumb lifting real, PPU Modes 0–5, DirectSound+PSG, Cart GPIO/RTC, `report.toml`. Sin `--verify`; juegos grandes con punteros dinámicos o m4a (Pokémon Esmeralda, Mundo Misterioso) forzados a `interpreter_only` en `studio/src/pipeline.cpp:261-281`. |
| **SMS / GG** (`sms/`) | `smsrecomp` / `sms_runtime` | **Funcional** | Z80, VDP Mode 4, PSG, mappers Sega/Codemasters/Korean. **Bugs:** portable `roms/` lookup roto (`common/src/rom_locator.cpp:94`), `FALLBACK` incompatible con Studio, sin `report.toml` ni `--verify`. |
| **PCE / TG-16** (`pce/`) | `pcerecomp` / `pce_runtime` | **Funcional** | HuC6280, VDC/VCE, PSG 6-ch, auto bit-swap TG-16. **Mismos bugs que SMS:** `rom_locator` roto para `.pce/.sgx`, `FALLBACK` incompatible con Studio, sin `report.toml` ni `--verify`. |
| **Genesis / MD** (`md/`) | `mdrecomp` / `md_runtime` | **Funcional** | M68000 + Z80 (`sms_runtime`), VDP Mode 5, YM2612 + PSG, `report.toml`. `md_recomp_game_main.cpp` omite SHA-1 y es case-sensitive; `Bus::log_fallback` no imprime a `stderr` (sin auto-learning en Studio); `md_runtime_dispatch` sin límite de recursión IRQ. |
| **Nintendo DS** (`nds/`) | `ndsrecomp` / `nds_runtime` | **Prototipo / Roto en nativo** | Dual-CPU (ARM9+ARM7), 2D A/B, GX3D sobre `SoftGpu3d`, táctil. **Críticos:** `ndsrecomp` no levanta instrucciones (~95% llama a `nds_runtime_step`), `nds_runtime_dispatch` retorna sin ejecutar callees no compilados, `nds_recomp_game_main.cpp` ignora SHA-1, Studio sin color/badge/tab completo ni standalone CMake funcional. |
| **PSP** (`psp/`) | `psprecomp` / `psp_runtime` | **Boot comercial verificado (PR #2)** | Bit-exacto intérprete == nativo en *Capcom Classics* y *Corpse Party*. **Brechas:** sin `~PSP` decrypt (por diseño), `ZLIB` ausente en Windows (CSO deshabilitado), sin poll de ciclos en loops nativos, bug en `BLTZAL/BGEZAL`, `PspGe` ignora viewport/blend/CLUT offset y re-decodifica texturas en cada draw, `save_state` no guarda HLE ni GE, sin resume-entries nativos. |
| **PS1** (`ps1/`) | `psxrecomp` / `ps1_runtime` | **Esqueleto / Alpha** | R3000A + GTE, GPU software, SPU ADPCM, CD-ROM básico. **Críticos:** `Ps1Runtime::run_frame` ejecuta solo 1 función recompilada por frame y no intercala timers; `emitter.cpp` clobbera `cpu->pc` al hacer unwind, bug en `BLTZAL/BGEZAL`, loops busy-wait se cuelgan para siempre, `BiosHle` muy incompleto (`C(xx)` vacío), CD-ROM sin secuencia INT3→INT1 ni XA/CDDA, `save_state` incompleto. |

### 1.4 Qué recompiladores faltan según Roadmap/Diseño

1. **Nintendo 64 (`n64recomp`, Fase 3.2 — Siguiente objetivo oficial en `docs/ROADMAP.md`)**: R&D completado (`docs/N64_GENERIC_RECOMP_SPEC.md` v2.0 + `.orchestrator/research/n64recomp-internals.md` + `n64-stage1-validation.md`). Planificado iniciar por el hito incremental **N64-A** (loader por magic + CIC/HLE-IPL3, bus RDRAM/MMIO, intérprete VR4300i y Tier-1 Fast3D HLE en `common/gpu3d`) antes de **N64-B** (`n64recomp` estático).
2. **Nintendo Switch (`nxrecomp`)**: Solo notas exploratorias de viabilidad (`docs/SWITCH_RECOMP_NOTES.md`, no comprometido en el roadmap activo).

### 1.5 Estado Real de DragonRecomp Studio

Studio (`studio/`, 10.5k LOC) cuenta con UI Obsidian (claro/oscuro + 4 acentos), biblioteca portable (`library.toml`), preferencias (`settings.toml`), detector de ROMs para las 10 consolas, pipeline multi-hilo con compilación paralela de `.c`, gestor de carátulas (`libretro-thumbnails`) y empaquetador Linux/Windows. Sin embargo, presenta bugs críticos de concurrencia, seguridad, empaquetado e inconsistencia de las últimas 3 consolas (NDS/PSP/PS1) detallados en la Sección 2.

---

## 2. Code Review Integral

### 2.1 Bugs Críticos y de Corrección (P0)

1. **Deadlock determinista en `Pipeline::diagnose_and_repair` (Studio)** — *Spec 006*
   - **Ubicación:** `studio/src/pipeline.cpp:2316-2330`
   - **Detalle:** Adquiere `std::lock_guard<std::mutex> lock(mutex_);` en línea 2316 y llama a `start_pipeline(current_rom)` en línea 2330 mientras sigue reteniendo `mutex_`. `start_pipeline()` intenta bloquear `mutex_` en línea 797 → **self-deadlock inmediato** al reparar `FreezeOnBoot` en GBA cuando hay entradas purgadas.
2. **Data race / referencia colgante en `Pipeline::stats()` y miembros no sincronizados** — *Spec 006*
   - **Ubicación:** `studio/src/pipeline.cpp:762-765`, `725`, `1604-1605`, `1964`, `1971`, `1976`, `2275` y `studio/src/app.cpp:171-174`
   - **Detalle:** `const RecompStats& Pipeline::stats() const` libera `mutex_` al retornar una referencia a `stats_`, que `run_worker` escribe desde el hilo secundario. Además `workspace_dir_`, `toml_path_`, `pipeline_start_time_` y `active_rom_` se leen/escriben sin bloqueo consistente. En `studio/src/app.cpp:171-174`, `on_export_folder_picked` (callback de diálogo SDL) escribe `export_dir_buf_` sin mutex.
3. **Use-After-Free y violación de thread-safety de SDL3 en `CoverManager` y `StudioApp::shutdown()`** — *Spec 006*
   - **Ubicación:** `studio/src/cover_manager.cpp:242-283` (`SDL_DestroyTexture` en línea 273) y `studio/src/app.cpp:256-273`
   - **Detalle:**
     - `download_cover_async()` lanza un `std::thread(...).detach()` capturando `this` y un callback con `StudioApp*`. Si Studio cierra durante una descarga, el hilo detached accede a memoria liberada (UAF).
     - Ese mismo hilo secundario llama a `SDL_DestroyTexture(it->second)` (línea 273), lo cual es ilegal en SDL3 (solo hilo principal del `SDL_Renderer`).
     - En `StudioApp::shutdown()`, se llama a `SDL_DestroyRenderer()` y `SDL_Quit()` **antes** de destruir el miembro `cover_mgr_`, cuyo destructor luego llama a `SDL_DestroyTexture()` sobre un renderer ya destruido.
4. **Inyección de comandos OS (`std::system`) y Path Traversal en Studio** — *Spec 006*
   - **Ubicación:** `studio/src/cover_manager.cpp:219-225` (y `253, 300, 345`), `studio/src/app.cpp:83-95, 512, 524-536`, `studio/src/library_view.cpp:170-183`, `studio/src/studio_views.cpp:17-30`, `studio/src/library.cpp:150-165`, `studio/src/pipeline.cpp:387-398`
   - **Detalle:** Cuatro sitios pasan rutas/URLs interpoladas con comillas a `std::system("curl ...")` / `std::system("explorer ...")` / `std::system("xdg-open ...")`. Además `entry.sha1` (desde `library.toml`) se concatena directo en `covers_dir() / (sha1 + ".png")` sin validar hex, y `scan_dir_for_executables()` confía en `bin_name` extraído de `run.sh`/`run.bat` sin bloquear `..`.
   - En `studio/src/app.cpp:512`, `launch_portable_game()` llama a `setenv()` tras `fork()` (no es async-signal-safe en procesos multihilo).
   - En `studio/src/pipeline.cpp:387-398` y `studio/src/app.cpp:524-536`, el quoting de `CreateProcessA` en Windows no escapa `"` internos ni `\` finales.
5. **NDS nativo roto: `nds_runtime_dispatch` omite ejecutar callees no compilados** — *Spec 007*
   - **Ubicación:** `nds/runtime/src/runtime.cpp:74, 78, 120-134` y `nds/recompiler/src/emitter.cpp:45-149`
   - **Detalle:** Si un `BL`/`BLX` o salto indirecto cae en código dinámico (overlays, ITCM, BLZ), `nds_runtime_dispatch` solo asigna `cpu->r[15] = target` y retorna inmediatamente al caller recompilado sin ejecutar el callee (en llamadas anidadas o tail-calls rompe la pila de retorno y además `ndsrecomp` no levanta opcodes reales). Adicionalmente `nds/runtime/src/runtime.cpp:74,78` hace `512U << shift` con `shift` de 0..31 (overflow a 0 para `shift >= 23`).
6. **PS1 nativo roto: `run_frame` ejecuta 1 sola función, PC clobber en unwind y cuelgue en loops** — *Spec 007*
   - **Ubicación:** `ps1/runtime/src/runtime.cpp:85-106`, `ps1/recompiler/src/emitter.cpp:257-258, 304, 326, 338, 370-380`
   - **Detalle:**
     - `Ps1Runtime::run_frame()` invoca `fn(&cpu_)` **una sola vez** y termina el frame entero (en vez de iterar hasta `kCyclesPerFrame` o `vblank_yield`), avanzando timers solo una vez al final del frame.
     - Al hacer unwind por `halted || vblank_yield`, `emitter.cpp:326,338` sobrescribe `cpu->pc = pc + 8` del caller más externo (mismo bug que PR #2 corrigió en PSP).
     - `BLTZAL`/`BGEZAL` (`emitter.cpp:370-380`) emiten `return;` tras llamar al destino en lugar de continuar en `pc + 8`, y modifican `$ra` antes de evaluar `cond`.
     - Ningún salto hacia atrás (`goto L_...`) hace poll de ciclos/VBlank/IRQ → cualquier loop de espera se cuelga indefinidamente.
     - `default: break;` (`emitter.cpp:257`) convierte silenciosamente instrucciones no manejadas en NOP.
7. **PSP emisor nativo: bug en `BLTZAL`/`BGEZAL`/`BLTZALL`/`BGEZALL`, falta de poll en loops y `Syscall` inline** — *Spec 007*
   - **Ubicación:** `psp/recompiler/src/emitter.cpp:259-261, 360, 427-449`
   - **Detalle:** Mismo bug de `BLTZAL/BGEZAL` (emite `return;` y sobrescribe `$ra` antes de `cond`), falta de chequeo de presupuesto de ciclos en back-edges `goto L_...` (spin-wait sin syscall congela el hilo), y `MipsOp::Syscall` dentro de un cuerpo de función no comprueba `if (cpu->halted || cpu->vblank_yield) return;`.
8. **Paquetes portables rotos para SMS/GG, PCE, MD, NDS, PSP, PS1** — *Spec 006*
   - **Ubicación:** `common/src/rom_locator.cpp:93-94`, `{sms,pce,md,nds,psp,ps1}/runtime/src/*_recomp_game_main.cpp`
   - **Detalle:** `dragon::resolve_rom_path()` solo busca `{".nes", ".sfc", ".smc", ".gb", ".gbc", ".gba"}`. Los binarios portables de **SMS/GG y PCE** nunca encuentran el ROM en `roms/` al mover de máquina. **MD, NDS, PSP y PS1** ignoran `resolve_rom_path()`, ignoran `DRAGON_GAME_TITLE` y no verifican SHA-1 en `roms/` (y MD es case-sensitive).
9. **Exportación CMake standalone rota para NDS/PSP/PS1 y cross-compile MinGW roto para todas las consolas** — *Spec 006*
   - **Ubicación:** `studio/src/packager.cpp:270-321, 456-625`, `studio/src/pipeline.cpp:1418-1554`
   - **Detalle:**
     - `Packager::bundle_runtime_sources()` y `create_standalone_cmake()` **no copian ni compilan `common/gpu3d` ni `common/mips`** ni enlazan `zlib`, por lo que el proyecto CMake exportado de NDS, PSP y PS1 no compila. Además `create_standalone_cmake()` no escapa `"`/`$`/`;` en `clean_name`/`file_path`.
     - `Pipeline::compile_windows_binary()` (cross-compilación Linux→Windows) **jamás compila ni enlaza ningún runtime de plataforma** (`nes_runtime`..`ps1_runtime`), fallando siempre al enlazar.
10. **Diagnóstico `WrongColors` en GB/GBC corrompe `game.toml`** — *Spec 006*
    - **Ubicación:** `studio/src/pipeline.cpp:2483-2485` vs `common/src/config.cpp:149, 232`
    - **Detalle:** Inserta `classic_palette = true` bajo `[output]`, pero `config.cpp:232` rechaza claves desconocidas en `[output]` (pertenece a `[game]`), haciendo fallar `gbrecomp`.
11. **Save states incompletos y lectura destructiva en PSP y PS1** — *Spec 007*
    - **Ubicación:** `psp/runtime/src/runtime.cpp:139-181`, `ps1/runtime/src/runtime.cpp:108-145`
    - **Detalle:** Ni PSP ni PS1 serializan el estado de periféricos/HLE (`PspHle` hilos/semáforos/archivos, `PspGe` matrices/CLUT; `Ps1Gpu` regs, `Ps1Gte`, `Ps1Spu` voces, `Ps1Cdrom`, `Ps1BiosHle`). Además `load_state()` sobrescribe directamente RAM/VRAM antes de comprobar `if (!f)` y serializa structs C++ crudos con punteros/padding.
12. **OOM / límites faltantes en lectura de imágenes y `noexcept` violado** — *Specs 006 y 007*
    - **Ubicación:** `common/src/rom_locator.cpp:66`, `studio/src/rom_detector.cpp:94`, `psp/runtime/src/loader.cpp:498, 669, 785-787`, `ps1/runtime/src/loader.cpp:65`, `common/src/file_io.cpp:26, 85`
    - **Detalle:** `find_rom_by_sha1()` lee archivos enteros en RAM (fatal con ISOs de 700MB–1.5GB); `detect_rom()` cae en `read_binary_file()` para cualquier `.bin`/`.iso` no reconocido; `load_psp_image()` no acota `num_blocks` ni `chunk_len` en CSO y usa `strcmp` sin límite de buffer en `.shstrtab`; `parse_cue_first_bin()` no valida `..` en `FILE`; `try_read_binary_file`/`try_write_binary_file` están marcados `noexcept` pero pueden lanzar `std::bad_alloc` (`std::terminate`).

### 2.2 Deuda Técnica y Pulido Necesario (P1 — *Spec 008*)

- **Integración incompleta de NDS/PSP/PS1 en Studio UI y Biblioteca**:
  - `studio/src/app.cpp:289-303`: `console_tab_for_platform()` devuelve `0` (NES) para NDS, PSP y PS1.
  - `studio/src/app.cpp:316-318`: filtro de importación manual omite `nds;iso;cso;pbp;elf;prx;cue;psexe;psx`.
  - `studio/src/app.cpp:359-407` y `641-674`: selector de plataforma en modal de importación manual omite PSP y PS1.
  - `studio/src/library_view.cpp:38-80`: `platform_color()` y `platform_short()` omiten `nds`, `psp`, `ps1` (muestran `?` en gris).
  - `studio/src/library.cpp:101-106, 680`: `kExcludedExts` y búsqueda por SHA-1 omiten MD/NDS/PSP/PS1 (y `kExcludedExts` omite SMS/PCE).
  - `studio/src/pipeline.cpp:1588-1591`: el `else` de `run_worker()` imprime `mbc_type_str` vacío para PSP/PS1.
  - `studio/src/packager.cpp:344-358, 393-407`: `README.txt` exportado hardcodea controles NES/SNES para las 10 consolas.
- **Auto-learning de fallbacks roto en 6/10 consolas**:
  - `studio/src/pipeline.cpp:1785-1839` solo parsea `FALLBACK` de NES/SNES/GB/GBC/GBA. SMS y PCE imprimen `FALLBACK bank=%02X addr=%04X` (sin `$` y orden invertido); MD (`md/runtime/src/bus.cpp:440`) acumula en vector sin imprimir a `stderr`; NDS/PSP/PS1 no emiten `FALLBACK`.
  - `optimize_and_recompile()` (`studio/src/pipeline.cpp:2212`) cae en la rama SNES para NDS/PSP/PS1.
- **Rutas personales hardcodeadas del desarrollador**:
  - `studio/src/pipeline.cpp:119, 164, 1390`: `C:\Users\devel\tools\w64devkit\...`, `SDL3-3.4.20`.
  - `studio/src/packager.cpp:103-104, 120-127`: `SDL3-3.4.20` y rutas personales de Wine/Proton (`anime-games-launcher`, `xodus-nexus`).
  - `run-studio.bat:20, 65`: hardcodea `SDL3-3.4.20` y solo compila `--target dragon-studio` (sin los 10 recompiladores).
- **`SoftGpu3d` (`common/gpu3d/src/soft_gpu3d.cpp`) bugs de renderizado**:
  - Línea 295: descarta siempre píxeles con `out_a == 0` incluso en `BlendMode::Opaque` con `alpha_test_ref == 0`.
  - Líneas 217–224: recorta al tamaño completo del framebuffer en vez de `viewport_`/scissor.
  - Líneas 243–245: sin regla top-left fill (doble dibujado en aristas compartidas con alpha/additive blending).
  - Líneas 267–270: colores de vértice interpolados linealmente en screen-space en vez de perspective-correct.
- **`PspGe` (`psp/runtime/src/ge.cpp`) estado almacenado pero ignorado**:
  - `vp_xscale_/yscale_/zscale_/xcenter_/ycenter_/zcenter_` (`0x42..0x47`), `offset_x_/y_` (`0x4C/0x4D`) y `blend_mode_` (`0xDF`) se guardan pero nunca se aplican; `CLUTFORMAT` (`0xC5`) ignora shift/mask/start-offset; falta lighting, skinning y scissor (`0xD4`/`0xD5`); `lists_[id % size]` vulnerable si `list_id < 0`.
- **`common/mips/src/decoder.cpp` fuga de opcodes Allegrex en perfil R3000A**:
  - Líneas 108–112, 126–130, 170–180, 476–487, 602–633: con `MipsProfile::R3000A` (PS1), ramas `else` decodifican opcodes exclusivos de Allegrex/VFPU (`Clz`, `Madd`, `Max`, `Vfpu*`, `Beql`, `Movz`, etc.), causando falsos positivos en desensamblado CFG de PS1.
- **Recompiladores NDS/PSP/PS1 ignoran `config.split_every` y `config.interpreter_only`** (`nds/psp/ps1` `emitter.cpp` hacen `(void)config;`).
- **Estado `static` mutable en runtimes**: `gba/runtime/src/runtime.cpp:129` (`irq_depth`), `psp/runtime/src/hle.cpp:572` (`logged_once`), `common/src/log.cpp:8` (`g_min_level`).
- **Código muerto/prototipos**: `studio/ui_prototypes/` (QML, Slint, Tauri, HTML) no referenciado por el build; `studio/src/app.cpp:113,118` fuerza fullscreen incondicional al abrir Studio.
- **Workflows/Scripts**: `.github/workflows/release.yml:61` falta `mdrecomp`, `ndsrecomp`, `psprecomp`, `psxrecomp` y falta job Windows; `scripts/package-studio.sh:151-183` desactualizado; ZLIB en Windows (MinGW) no está empaquetado/detectado.

### 2.3 Optimizaciones de Alto Impacto (P1/P2 — *Spec 008*)

1. **Studio UI: thrashing de disco a 60 FPS en la Biblioteca** (`studio/src/library_view.cpp:263-265`): `draw_game_card()` llama cada frame a `GameLibrary::resolve_host_executable()` → `inspect_portable_folder()`. **Solución:** cachear `ready_state` al cargar/modificar la biblioteca o bajo botón "Refrescar".
2. **Studio Pipeline: caché incremental de `.o` anulada** (`studio/src/pipeline.cpp:1636` vs `600-624`): `remove_all(gen_dir)` borra todos los `.o` justo antes de recompilar, inutilizando `is_object_up_to_date()`. **Solución:** escribir fuentes en temp o solo sobreescribir `.c`/`.h` cuyo contenido cambió, preservando `.o` vigentes.
3. **Disc I/O en PSP y PS1: open/close por cada lectura/sector** (`psp/runtime/src/loader.cpp:454-468`, `ps1/runtime/src/loader.cpp:277-287`): abrir `std::ifstream` en cada `read_disc_bytes()` / `read_sector_2048()`. **Solución:** mantener `std::ifstream` persistente + caché LRU pequeña de bloques CSO descomprimidos.
4. **Streaming SHA-1 en `common/src/sha1.cpp` y `rom_locator.cpp`** (*Spec 006*): añadir `Sha1Hasher::update(span)/finalize()` para hashear ISOs grandes en bloques de 64 KiB con memoria O(1), y hacer probe rápido en `detect_rom()` para PSP sin cargar el ELF entero en el hilo UI.
5. **Hot path 3D en `SoftGpu3d` y `PspGe`**:
   - `SoftGpu3d::rasterize_clipped` (`common/gpu3d/src/soft_gpu3d.cpp:235-333`): stepping incremental de aristas (`e0 += dy12`), aritmética entera fija en lugar de `/255.0f`, máscara potencia-de-2 en `wrap_coord`.
   - `PspGe::draw_primitive` (`psp/runtime/src/ge.cpp:500-577, 718`): miembro reutilizable `std::vector<Vertex3D>` y caché/dirty-flag de texturas decodificadas en `decode_texture()`.
6. **Despacho nativo en MD/NDS/PSP/PS1**: reemplazar `std::unordered_map` en `lookup_function`/`lookup_recomp` por tabla ordenada contigua + caché directa de 4096 entradas (como NES/SNES/GBA).
7. **PSP resume-entries nativos** (`.orchestrator/research/psp-lifecycle-runtime.md`): reanudar ejecución nativa tras yields de `sceDisplayWaitVblank`/`sceKernelDelayThread` sin caer al intérprete el resto de la función.

### 2.4 Mejoras de Arquitectura / Mantenibilidad (Antes de Agregar N64)

1. **Registro único de plataformas (`PlatformDescriptor`) en Studio** (*Spec 008*): consolidar las >12 cadenas `if/else if` repartidas en `studio/src/`.
2. **Host SDL3 compartido (`common/frontend`)** (*Spec 008*): consolidar los ~4,506 LOC duplicados en los 10 `*/runtime/src/frontend.cpp` en un `dragon::SdlHost` compartido.
3. **Utilidades compartidas de proceso/OS (`common/process`) y carga de ROM (`rom_locator` streaming)** (*Spec 006*): eliminar todos los `std::system()` duplicados y unificar los 10 `*_recomp_game_main.cpp`.
4. **Contrato uniforme de observabilidad y verificación** (*Spec 008*): formato único de `FALLBACK`, `common/report_writer` (`report.toml` en los 10 recompiladores) y harness compartido `--verify`.

---

## 3. Plan Accionable en 2 Fases (Mapeo a Specs 006–009)

| Fase / Bloque | Prioridad | Spec | Alcance resumido | Esfuerzo est. |
|---|---|---|---|---|
| **Fase 1 — Bloque A** | **P0** | [Spec 006](../../specs/006-studio-stability-security-packaging/spec.md) | Estabilidad/concurrencia Studio (`Pipeline`, `CoverManager`, `StudioApp`), eliminar `std::system()` + `common/process`, `rom_locator` streaming + 10 consolas, `Packager` standalone + MinGW cross-compile + fix `classic_palette` | ~1–1.5 sem |
| **Fase 1 — Bloque B** | **P0** | [Spec 007](../../specs/007-ps1-psp-nds-runtime-emitter-fixes/spec.md) | Fixes P0 de emisor/runtime **PS1** y **PSP**, endurecimiento CSO/ELF + save states atómicos PSP/PS1, **NDS** nativo (`nds_runtime_dispatch` + lifting C99 real + CP15 shift) | ~1.5–2 sem |
| **Fase 1 — Bloque C** | **P1/P2** | [Spec 008](../../specs/008-platform-parity-studio-perf-ci/spec.md) | `PlatformDescriptor` en Studio, `FALLBACK`/`report.toml` + fix `R3000A`, `SoftGpu3d`/`PspGe` fixes+perf, `Ps1BiosHle`/`Ps1Cdrom`, cierre Spec 003 + CI/Release (10 consolas + Windows/ZLIB), caché biblioteca/`.o`/CSO, PSP resume-entries, `common/frontend` | ~4–5 sem |
| **Fase 2 — N64** | **Roadmap 3.2** | [Spec 009](../../specs/009-n64-recomp-prerequisites-and-milestones/spec.md) | Prerequisitos `common/mips` (VR4300i) y `common/gpu3d` (`IGpu3dBackend`, 2-cycle combiner, SDL3_GPU/Vulkan) + **N64-A** (runtime + intérprete + Tier-1 Fast3D) + **N64-B** (Stage 1 calibrado + `n64recomp` estático + `--verify`) | ~10–14 sem |
