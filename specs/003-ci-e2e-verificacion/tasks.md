# Tareas: Spec 003 — CI y Verificación End-to-End

> Estado: **EN PROGRESO** (implementación inicial 2026-11-15; re-verificada en auditoría `2026-12-14`, base `daeabce`). Ver notas por
> tarea y el cierre de auditoría al final; lo marcado `[x]` está construido y verificado localmente.

## Tarea 1: Resolución de ROMs y "skip ≠ pass" (ADR-007)

- [x] 1.1 `find_rom_by_sha1(dir, sha1)` en `common/` sobre `common/src/sha1.cpp`.
      → `common/include/dragon/rom_locator.h` + `src/rom_locator.cpp`.
- [x] 1.2 Leer `DRAGON_ROM_DIR` (default `roms/`) en boot/recomp tests.
      Verificado contra la biblioteca real: resuelve `Donkey Kong (JU).nes`
      por SHA-1 sin que el nombre coincida con `dk.nes`.
- [x] 1.3 Tests ROM-gated devuelven `77`; `SKIP_RETURN_CODE 77` — **ya estaba
      correcto** en el código (mi afirmación previa de "return 0" en el
      análisis fue incorrecta); confirmado con `set_tests_properties`.
- [x] 1.4 `DRAGON_REQUIRE_ROMS=1` convierte skip en fallo
      (`dragon::roms_required()`).
- [ ] 1.5 Studio (no solo los tests de CTest) usando el mismo resolver; los
      `add_nes_recomp_executable`/`add_snes_recomp_executable` de CMake siguen
      gateados por `EXISTS` del path fijo (sin SHA-1 a nivel de configure).
      Descompresión del `.zip` de SMB SNES de la biblioteca: no implementada.

## Tarea 2: CI hosted — GitHub Actions (ADR-006, Nivel A)

- [x] 2.1 `.github/workflows/ci.yml` matriz Linux `{clang, gcc}`: configure,
      build, ctest. Verificado localmente simulando un clon limpio
      (`git archive` + rsync sin `roms/`): 100% passed, 6 tests `Skipped`
      (no `Passed`) — confirma el criterio de aceptación 1/2.
- [x] 2.2 Job Windows MSVC: configure + build (no verificable desde este
      entorno Linux; la receta usa `ilammy/msvc-dev-cmd` + Ninja, sin probar
      en un runner Windows real).
- [x] 2.3 `-DDRAGON_BUILD_STUDIO=OFF` en ambos jobs hosted (Studio exige SDL3
      `REQUIRED`, no garantizado en runners hosted; los 4 recompiladores/
      runtimes — la superficie real de los milestones — no lo necesitan,
      `find_package(SDL3 CONFIG QUIET)`). Studio queda cubierto por el nivel
      self-hosted, donde SDL3 ya está instalado.
- [x] `.github/workflows/e2e-roms.yml` (Nivel B, `workflow_dispatch`, sin
      `schedule` activo): documentado con los pasos de setup del runner
      self-hosted; no probado contra un runner real (no existe aún).

## Tarea 3: E2E Nivel 0 — ROM sintética (ADR-008)

- [x] 3.1 NES: ya existía (`recomp_diff_tests.cpp`, `mapper_unit_tests.cpp`).
- [x] 3.2 SNES: ya existía (`snes_recomp_diff_tests.cpp`).
- [x] 3.3 GB: `gb/recompiler/tests/recomp_diff_tests.cpp` *(2026-12-26, Spec 008 4.2)*: ROM
      sintética → `gbrecomp` → C99 compilado → `--verify`, con caso negativo.
- [x] 3.4 GBA: `gba/recompiler/tests/recomp_diff_tests.cpp` *(2026-12-26)*, ídem con paso
      ARM→Thumb.

## Tarea 4: E2E Nivel 1 — ROMs públicas de precisión (ADR-008)

- [x] 4.1 NES `nestest.nes`/`nestest.log`: **corrección real encontrada y
      cerrada** — estaban en disco pero NO committeados (`roms/` los
      gitignoraba por completo). Se cambió `.gitignore` de `roms/` a
      `roms/*` + excepciones explícitas para estos dos archivos. Verificado:
      en el clon-limpio simulado, `nes_nestest` corre y pasa (ya no aparece
      en la lista de `Skipped`). blargg `cpu_instrs`/`apu_test`: no añadidos
      (no se descargó ni se fabricó ningún binario de terceros en esta
      pasada — ver "Bloqueado" abajo).
- [ ] 4.2 blargg/mooneye GB + runner de firma de salida: **bloqueado**.
- [ ] 4.3 `gba-suite` (jsmolka) + runner: **bloqueado**.
- [ ] 4.4 Test ROMs SNES públicas + runner: **bloqueado**.
- [ ] 4.5 Registrar `add_test` de cada runner de Nivel 1: pendiente de 4.2-4.4.

  **Bloqueado, no silenciosamente omitido**: estas ROMs de terceros
  (redistribuibles pero no presentes en este entorno ni descargadas por esta
  sesión) requieren que el usuario las aporte o confirme una fuente de
  descarga concreta antes de committearlas. Ningún binario fue fabricado ni
  descargado sin esa confirmación.

## Tarea 5: Verify lock-step GB/GBA + extensión (ADR-008)

- [x] 5.1 Portar `run_verify_mode` a `gb/runtime/src/frontend.cpp` *(2026-12-26, Spec 008
      4.1; también en SMS, PCE, MD, NDS, PSP y PS1)*.
- [x] 5.2 Ídem GBA *(2026-12-26)*.
- [ ] 5.3 Extensión (audio + registros PPU/IO): no implementada en ninguna
      plataforma — depende de 5.1/5.2 y de NES/SNES existentes.
- [x] 5.4 Mientras no se extienda: el `--help` de NES/SNES ya describe
      `--verify` correctamente como "lock-step vs interpreter" sin prometer
      audio; no se requirió cambio.

## Tarea 6: E2E Nivel 2 — golden-hash

- [x] 6.1 Infra de golden-hash: `hash_framebuffer()` (SHA-1 sobre el RGBA32
      crudo) en `dk_boot_test.cpp`; reutiliza `dragon::sha1_hex`.
- [x] 6.2 **DK (NES): hecho y verificado con la ROM real** (biblioteca del
      usuario, vía el `roms/nes/dk.nes` local) — hashes capturados de una
      corrida real, no inventados: título y 25m de la Fase 1. Las aserciones
      débiles (`distinct_colors`, etc.) se conservan como diagnóstico legible
      si el hash llega a fallar, en vez de borrarse.
- [ ] 6.3 Contrato GB nativo: no implementado (sin config GB en el repo).
- [ ] 6.4 Contrato GBC/GBA nativo: no implementado (sin configs en el repo).
- [ ] 6.5 Contrato `interpreter_only` para Emerald: no implementado como test
      automatizado (el mecanismo ya existe en `pipeline.cpp`, ver Tarea 9).

## Tarea 7: Honestidad — reporte y milestones

- [x] 7.1 `report.toml` por juego: implementado en los 4 recompiladores
      (`nesrecomp`, `snesrecomp`, `gbrecomp`, `gbarecomp`), cada uno con sus
      propios campos relevantes (`interpreter_only`, funciones, bloques,
      instrucciones, jump tables donde aplica). Verificado ejecutando
      `nesrecomp` sobre SMB real y leyendo el `report.toml` resultante.
- [x] 7.2 `docs/MILESTONES.md`: añadida sección "2026-11-15 — infraestructura
      de verificación" con tabla de modo real por juego (nativo/híbrido/
      intérprete) y la regla de oro de la spec.

## Tarea 8: Finalizar honestidad del auto-diagnóstico (cierra ADR-001)

- [x] 8.1 `studio/src/app.cpp`: el *backend* (`Pipeline::diagnose_and_repair`)
      **ya era honesto** (ADR-001 ya estaba `Implementado`, contrario a mi
      lectura inicial de la auditoría) — reporta la acción real o dice
      explícitamente "No hay una reparación automática para este síntoma".
      Lo que faltaba era la *UI*: el panel decía "ASISTENTE DE DIAGNOSTICO Y
      AUTO-REPARACION" / "Intentar Reparar" / "selecciónalo para repararlo
      automáticamente", lo que sí sobrevendía. Renombrado a "ACCIONES DE
      RECUPERACION" / "Intentar Accion", con texto que dice explícitamente
      que no todos los síntomas tienen una acción automática.

## Tarea 9: Deuda técnica dirigida

- [ ] 9.1 Heurístico determinista de `interpreter_only` en el recompilador:
      no implementado.
- [x] 9.2 Invalidación de la caché de knowledge / config-gana-sobre-caché:
      **ya existía** (`requires_interpreter_only()` + `ensure_interpreter_only()`
      en `pipeline.cpp`, aplicado en los 4 puntos donde se lee la caché de
      usuario o el config del repo) — es un allowlist de SHA-1/nombre
      hardcodeado, no un esquema de versión de caché genérico. Cierra el caso
      concreto de Pokémon Emerald/SMW que motivó esta tarea; un juego
      `interpreter_only` nuevo sigue necesitando una entrada de código, no
      solo un cambio de config — limitación conocida, no resuelta aquí.
- [ ] 9.3 Medir ADSR SPC700 / timing APU GB con ROMs de audio: bloqueado por
      la Tarea 4 (sin ROMs de audio de Nivel 1 disponibles todavía).

## Tarea 10: Cierre

- [x] 10.1 `ctest` verde: 29/29 local (con ROMs reales del usuario) y 28/28 +
      6 `Skipped` en clon limpio simulado (`git archive` + rsync sin `roms/`).
      Build *warning-free* en ambos casos (`-Wall -Wextra -Wpedantic`, clang
      y gcc en este entorno; MSVC no verificado aquí).
- [x] 10.2 `docs/MILESTONES.md` actualizado (Tarea 7.2). `decisions/adr-000-index.md`
      ya tenía ADR-006/007/008 desde la creación de la spec. Specs de
      plataforma (NES_SPEC.md, etc.) no tocadas en esta pasada.

## Tarea 11: Portabilidad real de los paquetes exportados (añadida 2026-11-15)

Fuera del alcance original de la spec, pero reutiliza directamente el
resolver de ADR-007: se descubrió que el ejecutable que exporta Studio graba
la **ruta absoluta del ROM en la máquina que lo compiló** (`DRAGON_DEFAULT_ROM_PATH`),
confirmado con `strings` sobre un export real (`ExportedGames/smb_Linux/smb`).
Compartir esa carpeta con otra persona, o mover el proyecto, rompía el
arranque. Igual que Zelda64Recomp/N64Recomp/nxnative, la solución correcta
**no es** incluir el ROM en el paquete (seguiría siendo distribuir datos con
copyright) sino que el ejecutable resuelva su propio ROM por SHA-1.

- [x] 11.1 Los 4 `*_recomp_game_main.cpp` (nes/snes/gb/gba) ahora llaman a
      `dragon::resolve_rom_path` tras parsear los argumentos: si la ruta
      grabada en compilación no existe, buscan por SHA-1 en `roms/` junto al
      ejecutable (misma función que ya usan los tests de CI, ADR-007), y si
      no la encuentran, un mensaje claro en vez de un fallo críptico.
- [x] 11.2 `studio/src/pipeline.cpp`: la rama de cross-compilación Windows vía
      mingw-w64 no enlazaba `libdragon_common.a` (compilada para el triple
      del host, no mingw); se añadió compilar `rom_locator.cpp`/`sha1.cpp`/
      `file_io.cpp` con `x86_64-w64-mingw32-g++` y enlazarlos. Las rutas
      nativas (Linux y Windows-nativo) ya enlazaban `libdragon_common.a`
      completo, sin cambios.
- [x] 11.3 `studio/src/packager.cpp`: nuevo `Packager::create_rom_placeholder`
      — crea `<paquete>/roms/` con un `LEEME.txt` explicando que el ROM no
      viene incluido y cómo aportar la copia propia; invocado en ambos flujos
      de empaquetado (Linux y Windows). Los dos `README.txt` generados
      también mencionan la carpeta `roms/`. **Nunca copia el ROM.**
- [x] 11.4 Verificado end-to-end con el `dk_recomp` real: con `--rom` apuntando
      a una ruta inexistente (simula la ruta grabada no existiendo en otra
      máquina) falla con el mensaje nuevo; con una copia del ROM bajo
      `./roms/` con **otro nombre de archivo**, arranca igual
      (`exit=0`) — confirma la resolución por SHA-1, no por nombre.
- [x] 11.5 Documentado en `README.md` (aviso superior + sección dedicada
      "📦 ROM original en paquetes exportados").

---

## Re-verificación en Auditoría `2026-12-14` (`daeabce`)

La auditoría integral ([`docs/audits/2026-12-14-code-review.md`](../../docs/audits/2026-12-14-code-review.md)) verificó el estado real de Spec 003 tras la incorporación de las 10 consolas:

- **CI hosted (Tarea 2):** `.github/workflows/ci.yml` corre en verde en 3 jobs (`linux-clang`, `linux-gcc`, `windows-mingw`) con `-DDRAGON_BUILD_STUDIO=OFF` (`59/59` CTests headless; `61/61` en local con Studio habilitado: `56 passed` + `5 skipped` con código `77`). Falta `ZLIB` en `windows-mingw` (CSO deshabilitado) y Studio no se valida en CI hosted.
- **`report.toml` (Tarea 7.1):** actualmente emitido por **5/10** recompiladores (`nes`, `snes`, `gb`, `gba`, `md`). Falta en `sms`, `pce`, `nds`, `psp` y `ps1` → seguimiento en **Spec 008** (`common/report_writer`).
- **`--verify` lock-step (Tarea 5):** sigue implementado solo en **2/10** runtimes (`nes`, `snes`). Falta en `gb`, `gba`, `sms`, `pce`, `md`, `nds`, `psp` y `ps1` → seguimiento en **Spec 008** (Fase C4).
- **Configs TOML y Nivel 0 (Tareas 3 y 6):** siguen existiendo solo **4 configs** committeados (`nes/games/dk`, `nes/games/smb`, `snes/games/smb_snes`, `snes/games/smw`) y siguen pendientes los tests sintéticos Nivel 0 de GB/GBA → seguimiento en **Spec 008** (Fase C4).
- **Portabilidad / `rom_locator` (Tarea 11):** `resolve_rom_path()` cubre solo 6 extensiones (NES/SNES/GB/GBC/GBA), rompiendo SMS/GG y PCE, mientras MD/NDS/PSP/PS1 lo omiten y `find_rom_by_sha1()` lee el archivo entero en RAM → corrección P0 en **Spec 006** (Fases A1 y A3).

## Actualización `2026-12-26` (Spec 008, Fase C4)

`--verify` existe en los 10 runtimes y GB/GBA tienen test de Nivel 0. Configs curados nuevos:
`sms/games/alexkidd_mw` y `md/games/sixpak`, ambos comprobados con `--verify` contra la ROM
real. Los juegos de GB probados divergen del intérprete pasados unos frames; la hipótesis
(sin comprobar) es la latencia de interrupciones del código recompilado, que solo las
atiende en los saltos.

## Actualización `2026-12-26` (diagnóstico de las divergencias GB/SMS/MD)

La hipótesis anterior era solo parte del cuadro. Las divergencias se agruparon en cinco
causas, cuatro cerradas con un CTest cada una:

1. **GB — el código recompilado no avanzaba DIV/TIMA.** `step_timers` solo se llamaba desde
   `cpu_step`. Castlevania y Catrap divergían en el frame 6. Cerrada con `Bus::sync_timers`.
2. **`--verify` comparaba basura muerta de la pila.** Las dos máquinas anidan interrupciones
   a distinta profundidad, así que los bytes por debajo de ambos punteros de pila difieren
   sin que eso signifique nada. Cerrada con `MemoryRegion::base` y `DeadStack`.
3. **SMS — los emisores ignoraban el retardo de EI.** El Z80 solo levanta IFF1/IFF2 tras la
   instrucción que sigue a EI. Cerrada; Alex Kidd in Shinobi World pasa 900 frames.
4. **Genesis — cuatro fallos distintos** (costes de ciclo de JMP/JSR sin compartir tabla, un
   poll que apilaba un PC de retorno obsoleto, un plazo de poll que se deslizaba en vez de
   mantener su rejilla, y instrucciones de fallback que no hacían poll). Cerradas; 688 Attack
   Sub y 6-Pak pasan en todos los recuentos de frames probados.
5. **SMS — el plazo de poll de interrupciones se reseteaba desde `Bus::sync_hardware()`**, al
   que llama *cualquier* acceso de I/O y no solo el poll. Sonic toca los puertos del VDP
   constantemente, así que cada acceso empujaba la siguiente comprobación una línea entera más
   allá y la máquina recompilada pasaba de largo interrupciones que el VDP ya había aseverado:
   divergía en `$D000` desde el frame 4 y crecía con los frames (17/22/36 bytes de WRAM a
   60/300/900, más 3 de CRAM y 378 del framebuffer). El plazo vive ahora en la ruta de poll,
   sobre una rejilla fija, y un poll que no toca todavía lo deja quieto (empujarlo en los polls
   incondicionales —el de después de EI y `sms_runtime_halt()`— se saltaba una ranura y le
   costaba una cuenta a Alex Kidd in Shinobi World en `$C080`). Cerrada: Sonic, Alex Kidd in
   Miracle World y Alex Kidd in Shinobi World pasan 1800 frames.

Configs curados nuevos: `gb/games/castlevania_adventure`, `gb/games/catrap`,
`gb/games/kirby_dreamland`, `sms/games/akshinobi`, `sms/games/sonic1`, `md/games/attacksub`.
No queda ninguna divergencia abierta en GB, SMS ni Genesis entre los juegos probados.

---

## Campaña de `--verify` en GBA, PCE, NDS, PSP y PS1 (2026-12-26)

Primera vez que estas cinco se comparan contra el intérprete con juegos reales. El arnés
quedó en `.orchestrator/harness/` (la versión anterior se borró con su scratchpad).

### Qué se pudo probar

| Plataforma | Medios | Resultado |
|---|---|---|
| GBA | 10 ROMs en la biblioteca del usuario | **2/2 juegos divergen** |
| NDS | 22 ROMs | **1/1 diverge** |
| PSP | 16 imágenes `.cso` | **1/1 diverge** |
| PCE | **ninguno** | no se pudo probar |
| PS1 | **ninguno** (ni `.cue`/`.bin` ni `.iso`) | no se pudo probar |

Ninguna de las cinco tenía config curado en el repo, así que no hay binario con código
recompilado y `run_verify_mode` aborta con «this binary has no recompiled code». Los cuatro
juegos de abajo se recompilaron con el arnés, sin añadir configs al repo y sin copiar ROMs.

### Divergencias abiertas, todas reproducibles

| Juego | Plataforma | Primer byte que difiere a 60 frames |
|---|---|---|
| Metroid: Zero Mission | GBA | `IWRAM+0x2` (recomp=01 interp=31) |
| Metroid Fusion | GBA | `EWRAM+0x8` (recomp=E8 interp=00) |
| Pokémon Mystery Dungeon: Blue Rescue Team | NDS | `main RAM+0xDF704` (recomp=D7 interp=A9) |
| Bomberman | PSP | `RAM+0x8000F0` (recomp=00 interp=CC) |

Las de NDS y PSP dan **el mismo offset a 60 y a 300 frames**: son deterministas. La de GBA
no es monótona (falla a 1, pasa a 2/4/8, vuelve a fallar de 16 en adelante), que es la
firma de algo muestreado en momentos distintos, no de un estado que se corrompe y crece.

**Descartado con evidencia en GBA:** basura muerta de pila. Se le dieron a EWRAM e IWRAM sus
bases de invitado y una marca de agua de la pila, igual que en GB/SMS/Genesis, y las cuatro
divergencias siguen exactamente igual. `IWRAM+0x2` está en el fondo de IWRAM y la pila de
GBA vive arriba del todo (`$03007F00` y siguientes), así que la ventana nunca la cubría.

**Siguiente hipótesis para GBA**, sin comprobar: el valor del recompilado se queda clavado
(`01` a 16 y a 60 frames) mientras el del intérprete avanza (`05`, `31`). Es la misma firma
que el bug de GB de esta misma spec —código recompilado que nunca avanzaba DIV/TIMA—, así
que el sospechoso es un contador que solo se actualiza desde una interrupción o un timer que
la máquina recompilada no está sirviendo con la misma frecuencia. En el camino recompilado
`sync_hardware()` solo corre desde los shims de bus cuando la dirección cae en I/O
(`(addr >> 24) == 0x04`) y desde el poll.

### Arreglado en esta pasada

1. **PCE comparaba por recuento de frames, no por ciclo.** GB, SMS y Genesis llevan al
   intérprete hasta el ciclo en que paró la máquina recompilada, porque el código
   recompilado nota el alto en su siguiente poll, algo después del límite del frame; PC
   Engine comparaba las dos imágenes de RAM a unas instrucciones de distancia. Corregido con
   el mismo patrón (`run_interpreted_to_cycle`). Sin test: `run_verify_mode` es interno al
   frontend y no hay ROM de PCE para probarlo de punta a punta (mismo precedente que el
   arreglo equivalente de Genesis en `91bc908`).
2. **GBA: EWRAM e IWRAM sin base de invitado.** Sin base, la ventana de pila muerta no podía
   aplicarse nunca a ellas. Añadidas, con marca de agua de la pila muestreada en los shims de
   escritura y en cada instrucción del bucle de `--verify`. Cubierto por
   `test_verify_regions_and_stack_floor` (visto fallar: `regions[0].base == 0x02000000U`).
   No cerró ninguna divergencia; es paridad con las tres plataformas ya verificadas.
3. **PSP: traza de depuración abandonada en el camino caliente del intérprete.** `run_slice`
   llevaba un `static` mutable y, en `step()` y en el caso `Sw`, comprobaciones de
   direcciones mágicas de un juego concreto (`$08C6BBD0`, `$08DB8DC0`, …) que en cada
   coincidencia hacían `getenv` + `fopen` + `fprintf` + `fclose`. 65 líneas fuera: viola las
   reglas de caminos calientes de AGENTS.md y la tarea 2.4 de la spec 008 (que listaba
   statics mutables pero no vio este).

### No cerrado

- Las cuatro divergencias de arriba. Cada una necesita el mismo trabajo de acotado que la
  campaña de GB/SMS/Genesis: encontrar qué handler escribe esa dirección y comparar cuándo
  lo hace cada máquina.
- **PSP, NDS y PS1 no se pueden alinear por ciclo** como GB/SMS/Genesis/PCE: su frame no
  termina en un presupuesto de ciclos sino cuando el invitado espera a vblank
  (`vblank_yield`, retornos de módulo del HLE), así que llevar el intérprete «hasta el ciclo
  del otro» cruzaría esa frontera sin la contabilidad del HLE. Hace falta otro criterio de
  parada antes de tocarlo; sin él, dos máquinas a igual número de frames pueden estar a
  distinto ciclo y la comparación no significa lo que dice.
- PCE y PS1 siguen sin probar con juegos reales por falta de medios en esta máquina.

---

## Cierre de las cuatro divergencias GBA/NDS/PSP (2026-12-26, continuación)

Trabajo de acotado pedido arriba sobre las cuatro filas de la tabla anterior.

### GBA: tres bugs reales encontrados y arreglados, ambas divergencias originales cerradas

1. **Bug de etiqueta Thumb en el fallback del bucle de despacho.** En
   `run_recompiled` (`gba/runtime/src/frontend.cpp`), la llamada de respaldo a
   `gba_runtime_dispatch(&cpu, cpu.r[15], cpu.r[15])` pasaba `cpu.r[15]` crudo (siempre
   par) sin el bit 0 que marca modo Thumb, así que `gba_runtime_dispatch` siempre
   reseteaba a modo ARM (`cpu->thumb = target & 1U`). Un retorno a Thumb tras un
   despacho de IRQ en Halt se reinterpretaba como ARM, corrompiendo el PC. Arreglado
   con el OR del bit de modo.
2. **Coste de ciclos de MUL/MLA y multiplicación larga distinto entre intérprete y
   emisor** (3/4 ciclos en el intérprete, 2/3 en el código emitido — una deriva previa
   a esta sesión). Unificado en `gba/runtime/include/gba/cycles.h`
   (`dragon::gba::kMulCycles`/`kMulLongCycles`), leído por ambos caminos. Cubierto por
   `test_mul_emitter_cycles_match_interpreter` (ya existía).
3. **SWI: coste fijo de entrada ausente en el código emitido, ARM y Thumb.** El
   intérprete cobra un flat `+3` ciclos por SWI (`cpu_handle_swi` + 3, caso ARM y
   Thumb de `interpreter.cpp`); el emisor solo pagaba el `+1` universal de entrada de
   cualquier instrucción, sin el `+2` fijo de SWI. Como el arranque/descompresión llama
   a SWI constantemente (VBlankIntrWait, CpuSet, Div, LZ77, …), la deriva compuesta era
   el principal responsable de las dos divergencias originales. Arreglado en
   `gba/recompiler/src/emitter.cpp` (caso ARM y Format 16/17 Thumb). Cubierto por el
   nuevo `test_swi_emitter_cycles_match_interpreter`, visto fallar sin el `+2U` antes
   del arreglo.

Con los tres arreglos, Metroid: Zero Mission (`IWRAM+0x2`) y Metroid Fusion
(`EWRAM+0x8`) dejan de divergir en esos bytes.

**Residual documentado, no cerrado por ser un límite de precisión, no un bug:** tras
los tres arreglos, ambos títulos muestran una divergencia nueva y mucho más pequeña,
en una bandera interna de sincronización de espera a VBlank (`IWRAM+0xC78` en Zero
Mission, `IWRAM+0xBE6` en Fusion — misma clase, confirmado con trazas de ciclo). La
diferencia entre el ciclo en que cada máquina cambia esa bandera oscila entre 32 y 175
ciclos a lo largo de una ejecución de 16 frames (no monótona), y el periodo del cambio
coincide exactamente con el frame de GBA (280896 ciclos): es la firma de una diferencia
de granularidad entre el sondeo de IRQ por instrucción del intérprete y el sondeo por
bloque/evento del código recompilado (`gba_runtime_poll`, rejilla de 128 ciclos en
`runtime.cpp`, frente al sondeo de cada instrucción del intérprete). No afecta estado
visible del juego, solo esa bandera interna. Se probó marcar el título entero
`interpreter_only` como posible parche: `--verify` rechaza el binario entero
(«this binary has no recompiled code»), así que esa salida no es aplicable aquí —
documentado en vez de parcheado.

### NDS: bug real de alineación de comparación arreglado; la divergencia de Pokémon Mystery Dungeon sigue abierta

**Arreglado — alineación por ciclo en `--verify`.** `run_verify_mode`
(`nds/runtime/src/frontend.cpp`) corría la máquina recompilada y la interpretada cada
una con su propio `run_frame()` hasta el mismo número de frames, pero `run_frame` para
cuando `bus.frame_count()` avanza (una señal de VBlank), no un presupuesto de ciclos:
dos máquinas pueden terminar «el mismo frame» a ciclos absolutos distintos. Mismo
patrón que el arreglo de PCE/GB/SMS/Genesis de más arriba: se extrajo el cuerpo de
`run_frame` a un paso compartido (`run_frame_step`) y se añadió `run_until_cycle`, que
lleva al intérprete hasta el ciclo exacto en que paró la máquina recompilada en vez de
a su propio corte de frame. Es una mejora de metodología genuina y se queda aunque no
cierre la divergencia probada.

**Descartado con evidencia, no es la causa de `main RAM+0xDF704`:**
- El arreglo de alineación de arriba: el byte diverge igual (`recomp=D7 interp=A9`) en
  cada recuento de frames probado entre 1 y 120, antes y después del arreglo.
- Bug de etiqueta Thumb al estilo GBA en el despacho ARM9: todos los sitios de
  `nds_runtime_dispatch` en `nds/recompiler/src/emitter.cpp` etiquetan el modo
  correctamente.
- `BX Rm` (Rm≠LR) o `POP {...,PC}` sin manejar en el emisor: no tienen caso dedicado,
  pero el *fallback* universal al final de `emit_function_body` cae a
  `nds_runtime_step` (el mismo paso del intérprete) y comprueba si el PC/modo
  resultante coincide con el siguiente esperado; si no, retorna. Diseño correcto,
  descartado como fuente de bugs.
- `emit_arm_data_processing` decodificando mal BX como ALU: su propia guarda
  (`test_op && !set_flags`) rechaza la codificación de BX para cualquier Rm por
  accidente de bits, no por una comprobación explícita — confirmado que no es un bug.

**Acotado con trazas, sin cerrar.** El valor final nunca escrito (`D7`) no aparece en
ninguna escritura trazada a esa dirección vía `arm9_write8/16/32` (todas muestran pares
que incrementan en 1 el byte bajo: …82, …4A/4B, …97/98, … hasta …A8/A9, coherente con
un contador/PRNG muestreado en un bucle). Se descartó una re-asignación de DTCM
(`dtcm_base`/`dtcm_size` nunca cubren esa dirección), un camino directo del emisor que
evite el bus (todas las escrituras emitidas pasan por `nds_bus_write8/32`) y DMA (rutas
por `arm9_read/write16/32`, que sí están trazadas). **Hipótesis sin probar, siguiente
paso natural:** ARM7 avanza como función del ciclo de ARM9 vía
`Bus::sync_arm9_cycles` (`target7 = arm9_cycles >> 1U`), llamado tras cada función
compilada (saltos de ciclo grandes y poco frecuentes) o tras cada ráfaga de 64
instrucciones interpretadas (más fina); el estado de IRQ pendiente de ARM7 que ese
`sync` observa puede diferir entre caminos aunque el ciclo final de ARM9 coincida. No
se trazaron `arm7_write8/16/32` para confirmarlo — queda para la próxima sesión.

### PSP: mismo bug de alineación arreglado; mecanismo exacto de la divergencia de Bomberman identificado, causa raíz aún sin localizar

**Arreglado — alineación por ciclo en `--verify`.** `run_verify_mode`
(`psp/runtime/src/frontend.cpp`) tenía el mismo patrón que NDS antes del arreglo:
`recomp` e `interp` corrían cada uno su propio `run_frame()` N veces, y `run_frame`
para en `vblank_yield`, hilo no ejecutable, o presupuesto de ciclo — lo que llegue
primero. Arreglado con el mismo criterio que NDS: en vez de llamar `run_frame()` el
mismo número de veces, se deja correr `recomp` normalmente y luego se sigue llamando
`run_frame()` sobre `interp` (que retoma tras su propio punto de espera) hasta que su
ciclo acumulado alcanza el de `recomp`.

**La divergencia de Bomberman (`RAM+0x8000F0`, recomp=00 interp=CC) no se cierra con
el arreglo de arriba — mecanismo exacto identificado con un punto de ruptura de
hardware (GDB, build con ASAN):**

- Al cargar la imagen, ambas máquinas escriben exactamente el mismo valor
  (`0x03FFFFCC`) en esa dirección: es el stub sintético de retorno de módulo del
  arnés (`PspHle::kModuleReturnStub = 0x088000F0`, una dirección de RAM baja que el
  propio arnés documenta como «sin usar»). Confirmado con trazas en
  `write8/16/32/write_bytes/reset` de `PspBus`: ningún camino de escritura normal
  vuelve a tocar esa palabra para ninguna de las dos máquinas tras la carga.
  Descartado con un build instrumentado con AddressSanitizer: no hay desbordamiento de
  búfer ni acceso fuera de rango detectable.
- Un punto de ruptura de hardware en GDB sobre esa dirección exacta de memoria (no una
  variable, sino la dirección física ya resuelta) sí la atrapa: después del único
  *fallback* a intérprete que `recomp` sufre en el frame 1
  (`FALLBACK addr=$08934164 from=$08932980`), el camino interpretado ejecuta un
  `write32` con `addr=0x888000F0, val=0` — la misma dirección física que
  `0x088000F0` una vez aplicada la máscara de espejo de `normalize_addr`
  (`addr & 0x3FFFFFFFU`; el bit 31 puesto es, con toda probabilidad, un acceso
  "sin caché" típico de arranque de SDK). Es una escritura legítima del propio juego
  (o de su SDK), no una corrupción de memoria: limpia algo que su propio código cree
  que es RAM libre, y que por azar coincide con el stub sintético del arnés.
- **Lo que queda sin confirmar:** `interp` (la máquina totalmente interpretada) no deja
  esa misma huella — su copia de la palabra se queda en `CC` —, así que o bien nunca
  alcanza esa instrucción con el mismo valor de registro base, o el registro que forma
  la dirección efectiva difiere entre `recomp` e `interp` en ese punto por una
  divergencia **anterior**, aún no localizada, en algún valor de registro. No se llegó
  a identificar esa divergencia anterior — es el hilo suelto para retomar: comparar
  registro a registro la ejecución de `recomp` y `interp` hasta el punto del
  *fallback* (`pc=$08932980`→`$08934164`).
- Separado de esto, la pista original de la tarea — que `recomp=00 interp=CC` «huele
  a patrón de relleno de memoria sin inicializar en vez de datos de juego» — resulta
  parcialmente acertada: `CC` sí es dato de juego (el byte bajo de un `syscall` MIPS
  válido, la mitad del stub del arnés), no un patrón de relleno; pero la dirección en
  sí es RAM que ninguna de las dos máquinas trata como relevante para el estado
  visible del juego.

### Toda la instrumentación temporal de esta sesión se retiró antes de cerrar

Trazas por variable de entorno (`DRAGON_GBA_TRACE_*`, `DRAGON_NDS_TRACE_*`,
`DRAGON_PSP_TRACE_RANGE`/`_RESET`), el método `dbg_set_pc`/los campos `dbg_pc_`/
`dbg_cycles_` de `gba::Bus`, y los `fprintf` de depuración añadidos a
`nds/runtime/src/bus.cpp` y `psp/runtime/src/bus.cpp` — todo eliminado; los tres
archivos de bus quedaron bit a bit iguales a como estaban antes de esta sesión salvo
por los arreglos reales descritos arriba (que no tocan `bus.cpp` en ningún caso: los
arreglos de GBA están en el emisor y en el bucle de IRQ, el de NDS y PSP en
`runtime.cpp`/`frontend.cpp`).

### Estado final de la tabla de divergencias

| Juego | Plataforma | Antes | Después |
|---|---|---|---|
| Metroid: Zero Mission | GBA | `IWRAM+0x2` (recomp=01 interp=31) | **cerrada**; residual de granularidad de IRQ en `IWRAM+0xC78`, documentado como límite, no bug |
| Metroid Fusion | GBA | `EWRAM+0x8` (recomp=E8 interp=00) | **cerrada**; mismo residual en `IWRAM+0xBE6` |
| Pokémon Mystery Dungeon: Blue Rescue Team | NDS | `main RAM+0xDF704` (recomp=D7 interp=A9) | **abierta**; alineación de `--verify` arreglada (no era la causa); hipótesis de granularidad ARM7/ARM9 sin confirmar |
| Bomberman | PSP | `RAM+0x8000F0` (recomp=00 interp=CC) | **abierta**; alineación de `--verify` arreglada (no era la causa); mecanismo exacto identificado (escritura espejada del propio juego), divergencia de registro anterior sin localizar |

No se tocó PCE ni PS1 en esta pasada (seguían sin medios, igual que en la campaña
anterior).
