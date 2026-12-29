# Milestones

Status values: `todo` · `in-progress` · `done` · `blocked`.
Details and acceptance criteria: [NES_SPEC.md](NES_SPEC.md) §5,
[SNES_SPEC.md](SNES_SPEC.md) §6, [GB_SPEC.md](GB_SPEC.md) §10, [GBA_SPEC.md](GBA_SPEC.md) §6,
[SMS_SPEC.md](SMS_SPEC.md), [PCE_SPEC.md](PCE_SPEC.md), [GENESIS_SPEC.md](GENESIS_SPEC.md),
[NDS_SPEC.md](NDS_SPEC.md), [PSP_SPEC.md](PSP_SPEC.md), [PS1_SPEC.md](PS1_SPEC.md),
[N64_GENERIC_RECOMP_SPEC.md](N64_GENERIC_RECOMP_SPEC.md).

**Estado consolidado (2026-12-14, base `origin/main` `daeabce` / PR #3, rama activa `feats-and-fixes-2026`):** Las **10 consolas**
(NES, SNES, GB/GBC, GBA, SMS/GG, PCE/TG-16, Genesis/MD, NDS, PSP, PS1), las librerías
compartidas (`common/gpu3d` — CPU software `SoftGpu3d`, `common/mips`), **DragonRecomp Studio**, el estudio **RD1**
(`docs/N64_GENERIC_RECOMP_SPEC.md` v2.0) y los reportes de investigación en
`.orchestrator/research/` están integrados en `main` con build limpio (**296/296** targets, **0 warnings** en GCC 16.2.0 MinGW, **61/61** CTests locales con Studio: 56 passed + 5 ROM-gated skipped; **3/3** checks de CI headless). Tras el merge del **PR #2** (`33818a8`) y **PR #3** (`daeabce`), la auditoría integral de código del `2026-12-14` ([`docs/audits/2026-12-14-code-review.md`](audits/2026-12-14-code-review.md)) aclaró el estado real de cada consola (ver sección siguiente) y definió los nuevos hitos de estabilización **ST1–ST3** (**Specs 006–008**) en la rama **`feats-and-fixes-2026`** previos a **N64-A / N64-B** (**Spec 009**).

**Actualización 2026-12-22 — pila de Windows en el runtime NDS:** la cifra de 64/64 de
la entrada siguiente era de Linux. El job `windows-mingw` del CI quedó en rojo desde el
merge del PR #4: `nds_recomp_diff_tests` abortaba con SEGFAULT porque mantiene dos
`dragon::nds::Bus` vivos (1.57 MiB cada uno por valor, 3.15 MiB de pila) y MinGW da 2 MiB
de pila a un ejecutable de Windows, contra los 8 MiB de Linux que lo ocultaban.
Reproducido en Linux con `ulimit -s 2048` y corregido moviendo los buses al heap, en el
test y en `run_nds_app()` (`nds/runtime/src/frontend.cpp`), que es el camino que corre en
cada paquete de NDS en Windows y dejaba menos de 0.4 MiB de pila para SDL3, el
rasterizador GX y los marcos del juego recompilado. La suite completa pasa 64/64 también
con la pila limitada a 2 MiB; ningún otro test ni frontend queda cerca del límite (el
segundo más expuesto es NES, con dos buses de 0.45 MiB).

**Actualización 2026-12-19 — Fase 1 Bloques A y B cerrados (`feats-and-fixes-2026`, PR #4 `4b881d5` mergeado a `main`):**
Los hitos **ST1** (Spec 006) y **ST2** (Spec 007) están `done`. La suite local pasa a
**64/64 CTests (100%)** con build sin warnings, incorporando los tres nuevos targets
diferenciales `psp_recomp_diff_tests`, `ps1_recomp_diff_tests` y `nds_recomp_diff_tests`
(compilan el C99 emitido a `.so`, hacen `dlopen` y comparan estado contra el intérprete,
mismo patrón que NES/SNES). Queda **ST3** (Spec 008) como único bloque pendiente de la
Fase 1 antes de **N64-A / N64-B** (Spec 009). Punto abierto conocido y acotado: el
framebuffer de *FIFA 06* (PSP) sigue en negro tras el splash por un bloqueo del hilo de
render en la capa de IO asíncrona/semáforos (descartada la composición GE/display como
causa); detalle y evidencia en `specs/007-ps1-psp-nds-runtime-emitter-fixes/tasks.md`.

**Actualización 2026-12-24 — Fix de input SNES (Spec 010, `feats-and-fixes-2026`):**
*Super Mario All-Stars + Super Mario World (USA)* arrancaba y respondía en los menús pero
perdía el input al entrar a cualquiera de sus juegos. Causa: la lectura automática de mandos
no agotaba los registros de desplazamiento serie, así que una lectura manual posterior de
`$4016`/`$4017` devolvía 0 en vez de 1 y el sondeo de puertos del juego (`$00:86F9`) asignaba
el jugador 1 al mando 2. Corregido en `Bus::on_scanline()`, junto con el espejado de
cartuchos de tamaño no potencia de dos en `map_rom_address()` (este cartucho son 2 MiB +
512 KiB; los bancos ≥ `$50` volvían al offset 0 en lugar de espejar el chip final).
`ctest` **65/65 (100%)**. Detalle en
[`specs/010-snes-joypad-serial-y-espejado-rom/`](../specs/010-snes-joypad-serial-y-espejado-rom/spec.md).

**2026-12-14 — Reconciliación de auditoría de código (`daeabce`):**
Al igual que ocurrió en la auditoría de Spec 003, varios hitos `done` en la tabla inferior representan la *construcción inicial* del módulo y no paridad de producción en modo nativo. Discrepancias verificadas frente a documentación previa:
1. `common/gpu3d` es 100% CPU software (`SoftGpu3d`); aún no existe backend `SDL3_GPU` ni Vulkan (→ **Spec 009**).
2. PS1 no usa OpenBIOS ni `common/gpu3d`: usa `Ps1BiosHle` mínimo propio (tabla `C(xx)` vacía) y rasterizador software propio (`ps1/runtime/src/gpu.cpp`). Los bugs P0 de `run_frame` y `emitter.cpp` **quedaron corregidos en Spec 007 (2026-12-19)**; la ampliación de `Ps1BiosHle`/`Ps1Cdrom` sigue pendiente (→ **Spec 008**).
3. `ndsrecomp` emitía `nds_runtime_step(cpu)` para ~95% de las instrucciones y `nds_runtime_dispatch` no ejecutaba callees no compilados: **corregido en Spec 007 (2026-12-19)** con lifting C99 real ARMv5TE/Thumb y dispatch que preserva `from_pc` y el modo Thumb del llamador.
4. `report.toml` existe en **5/10** recompiladores (`nes`, `snes`, `gb`, `gba`, `md`), `--verify` en **2/10** runtimes (`nes`, `snes`), y solo hay **4 configs TOML** committeados (→ **Spec 008**).
5. `ZLIB` no está habilitado en Windows/MinGW (CSO deshabilitado), `ci.yml` corre siempre con `STUDIO=OFF`, `release.yml` omite las 4 últimas consolas y Windows, y Studio/Packager tienen bugs P0 de concurrencia, `std::system()` y CMake standalone (→ **Specs 006 y 008**).

**Entornos NES, SNES y Game Boy: cerrados y verificados (2026-11-13).** Todos sus
milestones (N1–N5, S1–S4, G1–G5) están `done`; build limpio sin warnings
(clang, Debug) y las 29 pruebas de CTest pasan al 100%. NES (SMB, DK) y SNES
(SMB) recompilan y arrancan con boot tests nativos; SMW corre en modo intérprete.
Game Boy conserva sus suites unitarias (CPU/PPU/APU/recomp) verdes; aún no incluye
configs de juego ni boot tests end-to-end por ausencia de ROMs en el repo.

**2026-11-15 — infraestructura de verificación (spec 003).** La auditoría de
2026-11-14 encontró que "done" en la tabla de abajo describe la *capacidad
construida*, no un resultado verificado en un checkout limpio: no había CI, los
boot tests ROM-gated se auto-saltaban como `return 0` indistinguible de un pass,
y las aserciones de pantalla eran débiles (`distinct_colors >= 5`). `specs/003-ci-e2e-verificacion/`
corrige esto: CI hosted (`.github/workflows/ci.yml`, sin ROMs comerciales),
resolución de ROMs por `DRAGON_ROM_DIR`/SHA-1 con skip real (`SKIP_RETURN_CODE 77`),
golden-hash de framebuffer para DK, y un `report.toml` por juego (emitido por
cada recompilador en `generated/report.toml`) que documenta el **modo real**
en vez de un `done` plano:

| Juego | Plataforma | Modo real | Fuente |
|-------|-----------|-----------|--------|
| Super Mario Bros. | NES | nativo (0 fallbacks, boot test + golden-hash en `dk_boot_test.cpp` como patrón; SMB usa el mismo patrón sin golden-hash aún) | `nes/games/smb/smb.toml`, `report.toml` |
| Donkey Kong | NES | **nativo, verificado por golden-hash** de framebuffer en 2 checkpoints | `nes/games/dk/dk.toml`, `report.toml` |
| Super Mario Bros. SNES | SNES | nativo (0 fallbacks, boot test) | `snes/games/smb_snes/smb_snes.toml`, `report.toml` |
| The Legend of Zelda: A Link to the Past | SNES | **nativo** (soporte de cambio de contexto por corrutinas en IRQ/NMI para hilo 3D de Trifuerza y propagación M/X inter-procedimental) | `snes/runtime/src/bus.cpp`, `snes/recompiler/src/disassembler.cpp` |
| Street Fighter 5 (Hack) | SNES | **nativo** (open-bus en cartuchos 0-SRAM para anticopia `$70:0000`, despacho de `BRK`/`COP` y modos M/X inter-procedimentales) | `snes/runtime/src/bus.cpp`, `snes/recompiler/src/emitter.cpp` |
| Super Mario Bros. The Lost Levels (SMW Hack) | SNES | **nativo** (recorte de cabecera SMC doble de 1024 bytes y seguimiento de pila en `TXS`/`TCS`) | `snes/runtime/src/cartridge.cpp`, `studio/src/rom_detector.cpp` |
| Super Mario World | SNES | **intérprete** (`interpreter_only`, truco de pila en NMI; sin ROM en la biblioteca local, ver spec 003 §1.1) | `snes/games/smw/smw.toml` |
| SMB2(J) hack hM04 | NES | **intérprete** (`interpreter_only`, truco de pila/MMC3; ver [[recomp-interrupt-timing-limit]]) | memoria del proyecto |
| Pokémon Esmeralda | GBA | **intérprete** (`interpreter_only`, la cadena de llamadas del mixer m4a nunca retorna) | `studio/src/pipeline.cpp` `requires_interpreter_only()` |
| Pokémon Mundo Misterioso: Equipo de Rescate Rojo | GBA | **intérprete** (`interpreter_only`, bucles continuos de audio/eventos) | `studio/src/pipeline.cpp` `requires_interpreter_only()` |
| Capcom Classics Collection Reloaded (`ULUS10134`) | PSP | **nativo + fallback intérprete (bit-exacto)** — 120 frames, pantalla Autosave (50 colores, 128,835 px no negros, 1,291 funcs, SHA-256 idéntico intérprete/nativo) | PR #2 (`33818a8`), verificación ISO solo lectura |
| Corpse Party (`NPUH10117`, Prometheus `EBOOT.OLD`) | PSP | **nativo + fallback intérprete (bit-exacto)** — 400 frames, storage check y splash *XSEED GAMES* (136 colores, 16,431 px no negros, 2,543 funcs, SHA-256 idéntico intérprete/nativo) | PR #2 (`33818a8`), verificación ISO solo lectura |

Regla de oro (spec 003 §3.5): un juego solo cuenta como "recompilado" si
`report.toml` trae `interpreter_only = false` y 0 fallbacks observados. GB y
GBA **aún no tienen** `--verify` lock-step (solo NES y SNES lo tienen) y no
hay configs de GB/GBC/GBA committeados todavía — tareas pendientes explícitas
de `specs/003-ci-e2e-verificacion/tasks.md` (Tarea 5, Tarea 6.3/6.4).

| ID | Milestone | Key acceptance criterion | Status |
|----|-----------|--------------------------|--------|
| M0 | Project skeleton, specs, agent guides | `cmake -S . -B build -G Ninja && cmake --build build` succeeds | done |
| N1 | 6502 interpreter + bus + NROM + iNES loader | nestest matches `nestest.log` | done |
| N2 | NES PPU (dot-based) + SDL3 frontend + input | SMB & DK playable in interpreter mode; blargg vbl/nmi + sprite-hit tests pass | done |
| N3 | `nesrecomp` + SMB/DK configs | SMB 1-1→1-2 with zero fallbacks; `--verify` no divergence | done |
| N4 | APU + mappers 1/2/3/4 | blargg `apu_test` passes; one game per mapper recompiled | done |
| N5 | Mappers extendidos (40, 99, 189) | Soporte de Mapper 40 (SMB2J con IRQ de 4096 ciclos y PRG en $6000), Mapper 99 (Vs. System) y Mapper 189 (SF2) | done |
| S1 | 65816 interpreter + LoROM/HiROM bus + DMA | SNES CPU test ROMs pass | done |
| S2 | S-PPU + HDMA + SPC700/DSP + frontend | SNES PPU Modes 0-7, HDMA, SPC700/S-DSP audio, SDL3 frontend | done |
| S3 | `snesrecomp` (M/X variants) + SMB SNES config | SMB SNES boot & gameplay with zero fallbacks | done |
| S4 | Mode 7, hi-res, HiROM coverage | HiROM + Mode 7 affine matrix/multiply, `smb_snes_recomp` native | done |
| M5 | DragonRecomp Studio (GUI + Auto-Pipeline + Packager) | Drag & Drop ImGui GUI, ROM auto-detection, auto-learning, portable ELF packager | done |
| M6 | Soporte Windows y Multiplataforma | Compilación nativa en Windows (MSVC/MinGW), empaquetado `.exe` / `run.bat`, bundles CMake independientes y `SDL3.dll` | done |
| M7 | Persistencia SRAM (.sav), Save States & Visuales | Guardado automático `.sav`, Save States (`DRST`, F5/F7, slots 0-9), corrección 4:3/10:9, F11 fullscreen, F9 CRT scanlines | done |
| M8 | Robustez de UI, fuentes Inter/Montserrat y pipelines | Tipografía escalable en alta definición, prevención de colisiones en tablas de controles, corrección de escapes TOML en Windows y empaquetado automático de DLLs | done |
| M9 | Empaquetado Portable GUI, Optimización Multinúcleo y Estabilidad SNES | Bundling obligatorio de SDL3.dll sin terminal (-mwindows), compilación C paralela en Studio, ampliación de cards/botones y soporte integral de jump engines JSL / intérprete SMW | done |
| M10 | Refinamiento UX Studio, CI Hosted y RTC GBA | Rediseño y ampliación del modal de exportación (840x560), desacoplamiento de exportación diferida ("Exportar Ahora"), centrado dinámico, CI automatizado (Spec 003), emulación Cart GPIO + RTC Seiko S-3511A y fallbacks automáticos para estabilidad en GBA | done |
| G1 | SM83 interpreter + bus + MBC1/3/5 + GB/GBC loader | Blargg `cpu_instrs.gb` passes in interpreter mode | done |
| G2 | GB/GBC PPU (scanline) + Palettes (DMG/CGB) + Joypad + SDL3 | Tetris & Pokemon Red/Blue playable in interpreter mode | done |
| G3 | `gbrecomp` tool + C99 Emitter + CFG Builder | Tetris & Pokemon Red/Blue recompiled native with 0 fallbacks | done |
| G4 | APU (4 ch) + MBC3 RTC + CGB Double Speed + HDMA | Pokemon Gold/Silver/Crystal boot, audio & RTC functional | done |
| G5 | DragonRecomp Studio integration for GB/GBC | Drag & drop `.gb`/`.gbc`, auto-pipeline, auto-repair, packager | done |
| A1 | ARM7TDMI interpreter (ARM + Thumb) + bus + BIOS HLE + saves | `gba_cpu_unit_tests` (ARM/Thumb, interworking, SWI, DMA, Timers, SRAM/Flash/EEPROM) pass | done |
| A2 | GBA PPU (Modes 0–5, affine, OAM sprites, blending) + SDL3 | `gba_ppu_unit_tests` pass; 240×160 RGBA32 & 3:2 aspect ratio | done |
| A3 | `gbarecomp` static recompiler (ARM/Thumb CFG + multi-case C99 emitter) | `gba_recomp_unit_tests` (veneers, `_call_via_rX`, switch tables, IWRAM, IRQ) pass | done |
| A4 | GBA DirectSound DMA FIFO + PSG APU + Save States (`DRST`) | `gba_apu_unit_tests` pass; 48 kHz stereo audio & `.sav` / F5/F7 states | done |
| A5 | DragonRecomp Studio integration for GBA | Drag & drop `.gba`, auto-pipeline, fallback learning, Linux/Windows packager | done |
| M11 | Rediseño Obsidian UI, Biblioteca Portable y Preferencias (Specs 004 y 005) | Biblioteca basada en portables con importador de recompilados y ejecución directa por SO, rediseño Obsidian UI (tema claro/oscuro + 4 acentos), preferencias persistentes (`settings.toml`, 2 núcleos y `-O1` por defecto, autoguardado `--save-state`), adaptación responsiva multi-resolución/HiDPI y fix de PPU GB | done |
| MS1 | Sega Master System / Game Gear Z80 interpreter + bus + mappers (Sega/Codemasters/Korean) | `sms_cpu_unit_tests` pass; Z80 completo (base/CB/ED/DD/FD/DDCB/FDCB), detección dual TMR SEGA + Codemasters, SRAM y save states `DRST` | done |
| MS2 | SMS/GG VDP Mode 4 + SN76489 PSG + SDL3 frontend | `sms_vdp_unit_tests` y `sms_psg_unit_tests` pass; 256×192/224 SMS y 160×144 GG con audio PSG estéreo 48 kHz | done |
| MS3 | `smsrecomp` static recompiler (Z80 CFG + C99 emitter) | `sms_recomp_unit_tests` pass; Sonic, Alex Kidd, Wonder Boy III, Micro Machines y WWF Wrestlemania verificados pixel-perfect en modo nativo `--recompiled` (incl. `PUSH+JP(HL)`) | done |
| MS4 | DragonRecomp Studio integration for SMS/GG + tarjeta de controles | Drag & drop `.sms`/`.gg`, auto-pipeline, empaquetador portable, tarjeta de controles post-recompilación para todas las consolas | done |
| P1 | PC Engine / TurboGrafx-16 HuC6280 interpreter + MPR MMU + HuCard loader | `pce_cpu_unit_tests` pass; HuC6280 completo (256 opcodes, bloque TII/TDD/TIN/TIA/TAI, TAM/TMA, BBR/BBS, ST0/ST1/ST2), 32 KiB WRAM, Timer, auto-detección de bit-swap US TG-16 y auto-sanación de dumps GoodTools `[b1]`/`[bad]` | done |
| P2 | HuC6270 VDC + HuC6260 VCE + 6-ch Wavetable PSG + SDL3 frontend | `pce_vdc_unit_tests` y `pce_psg_unit_tests` pass; timing RCR de 2 fases, sprites/BG 9-bit RGB, audio PSG 6 canales + DDA con acumulador de ciclos impares y pacing nanosegundo SDL3 | done |
| P3 | `pcerecomp` static recompiler (HuC6280 CFG + C99 emitter) | `pce_recomp_unit_tests` pass; 16/16 juegos comerciales + Bomberman (J) verificados en modo nativo `--recompiled` (incl. `PHA;PHA;RTS`, bucles `LDA/CMP/BEQ`, SuperGrafx WRAM/VDC1) | done |
| P4 | DragonRecomp Studio integration for PCE/TG-16 | Drag & drop `.pce`/`.sgx`, auto-pipeline, tarjeta de controles PCE (I/II/RUN/SELECT), empaquetador portable Windows/Linux | done |
| MD1 | Sega Genesis / Mega Drive M68000 interpreter + Z80 sound CPU + bus + cartridge (.md/.bin/.gen/.smd, SRAM, SSF2) | `md_cpu_unit_tests` pass; M68000 16 grupos de opcodes, 12 modos EA, excepciones, quirk `TAS` de Genesis, Z80 BUSREQ/RESET/bank y controles 3/6 botones | done |
| MD2 | Genesis VDP Mode 5 + YM2612 (OPN2) + SN76489 PSG + SDL3 frontend | `md_vdp_unit_tests` y `md_ym2612_unit_tests` pass; 320×224/256×224/240, Planos A/B/Window, 80 sprites, DMA 68K/Fill/Copy, FM 6-ch + DAC + PSG estéreo 48 kHz | done |
| MD3 | `mdrecomp` static recompiler (M68000 CFG + C99 emitter) | `md_recomp_unit_tests` pass; Sonic 1, Sonic 2, Streets of Rage 2, Aladdin, Gunstar Heroes, Shinobi III, Castlevania: Bloodlines y Gargoyles verificados (Sonic 1 title screen pixel-perfect en modo nativo `--recomp`) | done |
| MD4 | DragonRecomp Studio integration for Genesis / Mega Drive | Drag & drop `.md`/`.bin`/`.gen`/`.smd`, auto-pipeline, tarjeta de controles 6 botones, biblioteca, empaquetador portable y `package-studio.sh` | done |
| NDS1 | Nintendo DS spec, knowledge base & shared `common/gpu3d` | `docs/NDS_SPEC.md`, `knowledge/nds.toml`, rasterizador 3D determinístico compartido `common/gpu3d` (`SoftGpu3d`) + tests | done |
| NDS2 | Dual-CPU runtime (`nds/runtime`: ARM946E-S + ARM7TDMI + Bus + IPC + Math + SPU) | ARMv5TE (`CLZ`, `BLX`, `QADD/QSUB`, `SMULxy`, `LDRD/STRD`, CP15/ITCM/DTCM), ARM7TDMI, VRAM A–I, IPC FIFO, Div/Sqrt, Cart/SPI Save, 16-ch SPU, Direct Boot BIOS HLE + tests | done |
| NDS3 | Dual 2D PPU (Engines A/B) + 3D GX + SDL3 Dual-Screen & Touchscreen | Doble pantalla 256×192 (`256×384`), GXFIFO + matrices 1.19.12 + texturas vía `common/gpu3d`, ratón → táctil TSC2046 + tests | done |
| NDS4 | Static recompiler `ndsrecomp` | Desensamblador recursivo ARMv5TE/Thumb desde Main RAM + emisor C99 (`func_02XXXXXX_arm`/`_thumb`) + fallback dinámico + tests | done |
| NDS5 | DragonRecomp Studio integration for Nintendo DS | Detección `.nds`, carátulas `Nintendo - Nintendo DS`, auto-pipeline (`ndsrecomp` + `libnds_runtime.a` + `libdragon_gpu3d.a`), controles + táctil, empaquetador y tests | done |
| PSP1 | PlayStation Portable spec, knowledge base & shared `common/mips` | `docs/PSP_SPEC.md`, `knowledge/psp.toml`, decodificador compartido `common/mips` (R3000A + Allegrex + R4300i) + `dragon_mips_tests` | done |
| PSP2 | PSP runtime (`psp/runtime`: ELF/PRX/PBP/ISO/CSO loader + Allegrex/FPU/VFPU interpreter + HLE kernel) | `psp_cpu_unit_tests`, `psp_hle_unit_tests` y `psp_loader_unit_tests` pass; bus 64 MB RAM/2 MB VRAM/16 KB Scratchpad, relocaciones PRX multi-`HI16` deduplicadas (`PT_PRXRELOC`/`SHT_PRXRELOC`), `EBOOT.OLD` (Prometheus), `module_start` + `kModuleReturnStub`, scheduling cooperativo con preservación de PC, I/O asíncrono, `ReferThreadStatus`, `AudioOutput2`, `VTimer`, `sceUtilitySavedata`/`MsgDialog` y bloqueo vblank-aware | done |
| PSP3 | PSP Graphics Engine (GE) 3D + `sceAudio` + SDL3 480×272 Frontend | `psp_ge_unit_tests` y `dragon_gpu3d_tests` pass; display lists GE sobre `common/gpu3d` (480×272 16:9), reversed-Z (`ZTEST` 8 modos), `CLEARMODE` selectivo, `GU_SPRITES` (color/Z 2.º vértice), texturas + CLUT + swizzle-stride (`tex_buf_width`), mixer estéreo 44.1 kHz y save states `DRST` | done |
| PSP4 | Static recompiler `psprecomp` | `psp_recomp_unit_tests` pass; CFG recursivo Allegrex + emisor C99 (`func_08XXXXXX`, delay slots, branch-likely, syscalls HLE, unwind con preservación de PC en yield/cambio de hilo, despacho indirecto con fallback) | done |
| PSP5 | DragonRecomp Studio integration for PlayStation Portable | Detección streaming `.iso`/`.cso`/`.pbp`/`.elf`/`.prx`, carátulas `Sony - PlayStation Portable`, auto-pipeline (`psprecomp` + `libpsp_runtime.a` + `libdragon_mips.a` + `libdragon_gpu3d.a`), tarjeta de controles PSP, empaquetador y `studio_unit_tests` | done |
| PSP6 | Estabilización de arranque comercial PSP (PR #2, `33818a8`) | Verificación read-only en ISOs reales con salida bit-exacta intérprete == nativo: *Capcom Classics Collection Reloaded* (120 frames, 50 colores, 128,835 px no negros) y *Corpse Party* (400 frames, storage check + splash *XSEED GAMES*, 136 colores, 16,431 px no negros); 8/8 CTests PSP/`common` y 3/3 CI checks verdes | done |
| PS1-1 | PlayStation 1 spec & knowledge base | `docs/PS1_SPEC.md`, `knowledge/ps1.toml`, soporte `platform = "ps1"` en `common/config` | done |
| PS1-2 | PS1 runtime (`ps1/runtime`: `PS-X EXE` + `.cue`/`.bin`/`.iso` loader, R3000A + COP0 + GTE COP2, DMA Ch0–6, Timers, IRQ, CD-ROM, SIO0, BIOS HLE) | `ps1_cpu_gte_unit_tests` y `ps1_spu_bios_unit_tests` pass; GTE completo (`RTPS`/`RTPT`/`NCLIP`/`MVMVA`/`AVSZ3/4`/UNR), DMA OTC/GPU linked-list, BIOS HLE `A(xx)`/`B(xx)`/`C(xx)` y save states `DRST` `"PS1 "` | done |
| PS1-3 | PS1 GPU (`GP0`/`GP1`, VRAM 1024×512 BGR555) + 24-ch SPU ADPCM + SDL3 4:3 Frontend | `ps1_gpu_unit_tests` pass; polígonos flat/Gouraud/texturizados (4/8/15-bit + CLUT), semi-transparencia, sprites/líneas, blits VRAM, SPU ADPCM 44.1 kHz y frontend SDL3 | done |
| PS1-4 | Static recompiler `psxrecomp` | `ps1_recomp_unit_tests` pass; CFG recursivo R3000A + emisor C99 (`func_80XXXXXX`, delay slots, COP0/GTE, BIOS HLE y despacho dinámico con fallback) | done |
| PS1-5 | DragonRecomp Studio integration for PlayStation 1 | Detección streaming `.cue`/`.bin`/`.iso`/`.psexe` (sin conflicto con PSP ni Genesis), carátulas `Sony - PlayStation`, auto-pipeline (`psxrecomp` + `libps1_runtime.a` + `libdragon_mips.a`), controles PS1, empaquetador y `studio_unit_tests` | done |
| RD1 | R&D: Arquitectura N64 Genérico (`docs/N64_GENERIC_RECOMP_SPEC.md` v2.0 + `.orchestrator/research/`) | Diseño v2.0 + auditoría independiente de Stage 1 en 296 ROMs reales (`n64-stage1-validation.md`): magic/CIC 100%, propagación CRT0 mejora 192/296 ROMs (mediana 15 → 839.5 insns, máx. 14,885; no reproduce 22,664–135,289 en primer pase simplificado), `n64recomp-internals.md` propone hito inicial **N64-A** sobre `common/mips` + `common/gpu3d` | done |
| ST1 | Estabilización Bloque A (P0 — Spec 006): Studio, `common/process`, `rom_locator` streaming y `Packager` | Sin deadlocks/races/UAF SDL3 en Studio, 0 `std::system()`, path traversal bloqueado, SHA-1 streaming y 10 consolas en `rom_locator`/`*_recomp_game_main`, standalone CMake NDS/PSP/PS1 + MinGW cross-compile + fix `classic_palette` | done |
| ST2 | Estabilización Bloque B (P0 — Spec 007): Emisores/Runtimes PS1, PSP, NDS y Save States v2 | PS1 `run_frame` presupuestado por chunks (CD-ROM/timers/IRQ intercalados) + fixes emisor (`B*ZAL`, PC unwind, poll en back-edges), PSP fixes emisor + hardening CSO/ELF, Save State v2 atómico con checksum FNV-1a32 serializando periféricos (`PspHle`/`PspGe`/`PspAudio`, `Ps1Cdrom`/`Ps1Bus`/`Ps1BiosHle`), NDS `nds_runtime_dispatch` real + fix overflow CP15 + lifting C99 ARMv5TE/Thumb (incl. `QADD`, `SMULxy`, `MUL`/`MLA`, multiply-long, `LDRD`/`STRD`); tests diferenciales `{psp,ps1,nds}_recomp_diff_tests` y `ctest` 64/64 | done |
| ST3 | Estabilización Bloque C (P1/P2 — Spec 008): `PlatformDescriptor`, Paridad 10 Consolas, 3D/PS1, Spec 003/CI y `common/frontend` | `PlatformDescriptor` único, `FALLBACK`/`report.toml`/`--verify` 10/10, fix `R3000A`, `SoftGpu3d`/`PspGe` fixes+perf, `Ps1BiosHle`/`Ps1Cdrom`, Release 10 consolas + Windows/ZLIB, caché UI/`.o`/CSO, PSP resume-entries y `dragon::SdlHost` | in progress (implementado; falta el E2E de PS1, sin discos locales, y verificar Windows) |
| N64-A | Fase 2 — Hito N64-A (Spec 009): Prerequisitos `common/mips` (VR4300i) + `common/gpu3d` v2 (`IGpu3dBackend`/`SDL3_GPU`) + Runtime/Intérprete/Tier-1 Fast3D | Loader por magic + CIC/HLE-IPL3, bus RDRAM/MMIO, intérprete VR4300i + TLB LUT, Tier-1 Fast3D HLE; `n64-systemtest` en CI y SM64 a 60 Hz determinístico | todo |
| N64-B | Fase 2 — Hito N64-B (Spec 009): Stage 1 Calibrado + `n64recomp` Estático + `--verify` | Stage 1 con jump tables + legality gate + SymbolPack opcional, emisor C99 `func_80XXXXXX`, overlays DMA, `--verify` 0 divergencias e integración Studio vía `PlatformDescriptor` | todo |
