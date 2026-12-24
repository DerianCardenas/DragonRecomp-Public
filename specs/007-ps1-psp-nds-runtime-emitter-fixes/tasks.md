# Tasks 007: Fixes Críticos PS1, PSP, NDS y Save States (Fase 1 — Bloque B / P0)

> **Spec Asociada:** [Spec 007](spec.md)
> **Estado:** Fases B1/B2/B3 cerradas. Los 7 criterios que quedaban abiertos
> (serialización de periféricos en Save State v2 para PSP y PS1, tests
> diferenciales dedicados PSP/PS1, intercalado de CD-ROM/IRQ por chunk en PS1,
> lifting ARMv5TE completo en NDS y su test de ausencia de fallback al
> intérprete) se cerraron el 2026-12-19 (ver 1.3/1.4/2.1/2.3/2.4/3.2/3.3 más
> abajo). Solo queda abierto el desbloqueo visual de FIFA 06 en PSP, fuera de
> alcance de este cierre (ver sección final).

> **Avance 2026-12-19 (cierre de los 7 criterios restantes):** Save State v2
> ahora serializa también `PspHle`/`PspGe`/`PspAudio` y `Ps1Cdrom`/`Ps1Bus`/
> `Ps1BiosHle` (`kPspSaveVersion`→2, `kPs1SaveVersion`→3); nuevos
> `psp_recomp_diff_tests`/`ps1_recomp_diff_tests`/`nds_recomp_diff_tests`
> (compile-to-.so + `dlopen` contra el intérprete, mismo patrón que NES/SNES);
> `Ps1Cdrom::step()`/`Ps1Bus::step_cdrom()` paceando el cadence de lectura
> continua por chunk desde `run_frame()` (ref. psx-spx "CDROM Timings");
> lifting ARMv5TE completo en NDS (QADD family, SMULxy/SMLAxy/SMLALxy,
> MUL/MLA, multiply-long, LDRD/STRD) cableado antes de
> `emit_arm_data_processing()` para evitar el mis-lifting de SMULxy/SMLAxy.
> Build completa y `ctest` pasan **64/64 (100%)**, por encima de la
> referencia de 61/61. Commits: `2ca6627`, `05006cd`, `0c5ea98`, `e93c514`.

> **Avance 2026-12-19 (esta sesión):** NID PSP `0x912354A7`
> (`sceKernelRotateThreadReadyQueue`) identificado y implementado en
> `psp/runtime/src/hle.cpp` (antes no-op silencioso); Save State v2 ahora
> incluye checksum FNV-1a validado antes del swap atómico en PSP y PS1; tests
> de round-trip + carga truncada/corrupta no destructiva añadidos en ambos.
> Build completa y `ctest` pasan 61/61. FIFA 06 ya no se congela (el loop de
> CPU al 99% documentado previamente ya no se reproduce: PC y ciclos avanzan
> normalmente durante 1500+ frames), pero el framebuffer sigue en negro — ver
> evidencia y causa raíz pendiente en "FIFA 06 — estado y evidencia" al final.

---

## Base ya completada en `main` (`daeabce`, incl. PR #2 `33818a8`)

- [x] **0.1** PSP PRX loader multi-`HI16`, deduplicación `PT_PRXRELOC`/`SHT_PRXRELOC`, Prometheus `EBOOT.OLD`.
- [x] **0.2** PSP `module_start` + `kModuleReturnStub`, bucle presupuestado `run_frame()`, preservación PC en `jal`/`jalr` unwind, HLE cooperativo vblank-aware, GE reversed-Z/CLEARMODE/GU_SPRITES/swizzle-stride.
- [x] **0.3** Suites unitarias base de PSP (`8/8`), PS1 (`4/4`) y NDS (`4/4`) en verde.

---

## Fase B1: PSP Emisor, Parser CSO/ELF y Save State v2

- [x] **1.1 Fixes de emisor PSP (`psp/recompiler/src/emitter.cpp`)**
  - [x] `BLTZAL`/`BGEZAL`/`BLTZALL`/`BGEZALL`: la condición se evalúa en una variable `_c`
    antes de escribir `$ra`, cubriendo el caso `rs == $ra`.
  - [x] Poll de presupuesto de ciclos (`_cycle_slice_start`, 250000 ciclos) en back-edges
    `goto L_...` cuando el destino es `<= pc`.
  - [x] Chequeo `if (cpu->halted || cpu->vblank_yield) return;` tras `MipsOp::Syscall` inline.
- [x] **1.2 Endurecimiento parser CSO/ELF (`psp/runtime/src/loader.cpp`)**
  - [x] `block_size`, `disc_total_bytes`, offsets de bloque y `chunk_len` acotados contra el
    tamaño real del archivo fuente antes de leer/descomprimir.
  - [x] `strcmp` sin límite sobre `.shstrtab` reemplazado por `memchr`/`memcmp` acotado al
    tamaño de la sección de strings.
- [x] **1.3 Save State v2 en PSP (`psp/runtime/src/runtime.cpp`)**
  - [x] Checksum FNV-1a32 sobre el payload (CPU + scratchpad + VRAM + RAM principal),
    guardado en `SaveStateHeader::checksum` (`common/include/dragon/save_state.h`) y
    validado en `load_state()` antes de aplicar nada al estado vivo.
  - [x] Carga en buffers de staging y commit atómico solo si la lectura, el tamaño y el
    checksum son válidos (ya existía parcialmente; ahora además lo bloquea el checksum).
  - [x] **Cerrado (2026-12-19):** `PspHle::save_state`/`load_state` (hilos, alarmas,
    callbacks, `vblank_count_`, semáforos/mutexes/event flags/fpl, archivos, directorios,
    estado de entrada), `PspGe::save_state`/`load_state` (registros GE, display list state
    por lista, matrices, texturas/CLUT) y `PspAudio::save_state`/`load_state` (canales,
    SRC) añadidos en `psp/runtime/include/psp/{hle,ge,audio}.h` +
    `psp/runtime/src/{hle,ge,audio}.cpp`, usando el nuevo helper binario
    `common/include/dragon/state_io.h` (`StateWriter`/`StateReader`, lecturas acotadas que
    no tocan el estado vivo si fallan). `kPspSaveVersion` subido a `2`; `load_state()` hace
    un dry-run a instancias descartables antes de comprometer `hle_`/`ge_`/`audio_` reales
    (necesario porque `PspAudio` tiene un `std::mutex` y no es move-assignable). Evidencia:
    `test_save_state_v2_peripherals_roundtrip` en `psp/runtime/tests/cpu_unit_tests.cpp`.
    Commit `2ca6627`.
- [x] **1.4 Tests PSP**
  - [x] Test round-trip de save state (ya existía).
  - [x] Test nuevo: carga truncada (mitad del archivo) y carga con payload corrupto
    (checksum mismatch) — ambos deben fallar y no tocar el estado vivo del runtime
    (`test_save_state_truncated_and_corrupt_load_is_non_destructive`).
  - [x] **Cerrado (2026-12-19):** `psp/recompiler/tests/recomp_diff_tests.cpp` (nuevo target
    `psp_recomp_diff_tests`, compila el C99 emitido a una `.so` real y la compara contra el
    intérprete vía `dlopen`/`dlsym`, mismo patrón que `nes`/`snes`): BLTZAL con `rs == $ra`,
    el yield de presupuesto de ciclos en un back-edge (`_cycle_slice_start`, 250000 ciclos),
    y el chequeo `if (cpu->halted || cpu->vblank_yield) return;` tras un syscall inline que
    resuelve a un NID real (`sceKernelExitGame`). Commit `2ca6627`.
  - [x] Tests de archivos CSO/ELF malformados en `psp_loader_unit_tests` (ya presentes).

---

## Fase B2: PS1 Runtime/Emisor y Save State v2

- [x] **2.1 `Ps1Runtime::run_frame()`**
  - [x] Bucle presupuestado por chunks de 500 ciclos (`kChunkCycles`) con despacho
    nativo/intérprete y `step_timers()` intercalado por chunk.
  - [x] **Cerrado (2026-12-19):** `Ps1Cdrom::step(cycles)` + `Ps1Bus::step_cdrom(cycles)`
    añadidos y llamados por chunk desde `run_frame()` junto a `step_timers()`, en vez de
    solo una vez por frame al final vía `on_vblank()`. Referencia usada para el cadence de
    lectura continua (ReadN/ReadS): psx-spx "CDROM Timings"
    (https://psx-spx.consoledev.net/cdromdrive/#cdrom-timings), 75 sectores/seg a 1x
    (451584 ciclos de CPU a 33.8688 MHz) / 150/seg a 2x (225792 ciclos) — ver el comentario
    en `ps1/runtime/include/ps1/cdrom.h`. El primer sector de un comando ReadN/ReadS se
    sigue entregando de forma síncrona (comportamiento previo, ya probado, sin cambios);
    solo el cadence de sectores *subsiguientes* pasa a estar limitado por ciclos reales en
    vez de dispararse al instante cuando el juego hace ACK del INT1 anterior. El ACK
    (`irq_flags_` bits 0-2 vía puerto 3) sigue siendo el gate de "¿puedo entregar el
    siguiente sector?"; lo nuevo es que además debe haber transcurrido el período real. Los
    comandos no-streaming (Getstat, Setmode, ...) se dejan síncronos deliberadamente: psx-spx
    da retrasos de ACK muy variables por comando (~0.3-8ms) y no hay una referencia única
    defendible para todos ellos. Evidencia:
    `test_cdrom_streaming_cadence_paced_per_chunk` en
    `ps1/runtime/tests/cpu_gte_unit_tests.cpp`. Commit `e93c514`.
- [x] **2.2 Fixes de emisor PS1 (`ps1/recompiler/src/emitter.cpp`)**
  - [x] PC preservado correctamente en el fallback del intérprete (`default:` ya no es un
    `break` silencioso: delega a `ps1_interp_step` con el PC correcto y respeta
    `halted`/`vblank_yield`).
  - [x] `BLTZAL`/`BGEZAL`: condición evaluada antes de escribir `$ra`.
  - [x] Poll de ciclos/VBlank en back-edges `goto L_...` (mismo patrón que PSP).
- [x] **2.3 Save State v2 en PS1 (`ps1/runtime/src/runtime.cpp`)**
  - [x] Ya serializaba CPU (incluye GTE embebido en `Ps1CpuState`), RAM, VRAM de
    `Ps1Gpu` y RAM de `Ps1Spu`, con staging + commit atómico no destructivo.
  - [x] Checksum FNV-1a32 añadido y validado antes del commit (mismo mecanismo que PSP).
  - [x] **Cerrado (2026-12-19):** `Ps1Cdrom::save_state`/`load_state` (registros del
    controlador, estado de seek/lectura, FIFOs y buffer de sector en vuelo, más
    `sector_cycles_remaining_` desde el fix de cadence de item 3),
    `Ps1Bus::save_state`/`load_state` (I_STAT/I_MASK, canales DMA, Timers 0-2, estado SIO0)
    y `Ps1BiosHle::save_state`/`load_state` (eventos, archivos BIOS, buffers de pad,
    contador de llamadas) añadidos, usando el mismo helper `dragon/state_io.h` que PSP.
    `kPs1SaveVersion` subido a `2` (y a `3` tras el fix de item 3, que añade un campo).
    `load_state()` hace dry-run a instancias descartables de `Ps1Bus`/`Ps1Cdrom`/
    `Ps1BiosHle` antes de comprometer el estado vivo. Evidencia:
    `test_save_state_v2_peripherals_roundtrip` en `ps1/runtime/tests/cpu_gte_unit_tests.cpp`.
    Commits `05006cd`, `e93c514`.
- [x] **2.4 Tests PS1**
  - [x] Test round-trip (ya existía) + test nuevo de carga truncada/corrupta no
    destructiva (`test_save_state_truncated_and_corrupt_load_is_non_destructive`).
  - [x] **Cerrado (2026-12-19):** `ps1/recompiler/tests/recomp_diff_tests.cpp` (nuevo
    target `ps1_recomp_diff_tests`, compila a `.so` + `dlopen`, mismo patrón que PSP):
    multi-llamada por "frame" a la misma función compilada con entradas distintas, unwind
    de PC en una llamada anidada que hace yield (el caller fuerza su propio PC de
    reanudación, descartando el PC intermedio del callee — comportamiento preexistente,
    fijado explícitamente como contrato ya que el intérprete no tiene un concepto
    equivalente de llamada/dispatch con el que diferenciar), `BLTZAL`/`BGEZAL` con
    `rs == $ra`, el yield de presupuesto de ciclos en un back-edge (presupuesto de 500
    ciclos de PS1), y fallback de opcode (`MOVZ`, decodificado por el decoder MIPS
    compartido aunque R3000A nunca lo implementa) preservando PC/registros igual que el
    intérprete puro. Commit `05006cd`.

---

## Fase B3: NDS Nativo (`nds_runtime_dispatch`, CP15 y Lifting C99 Real)

- [x] **3.1 Fixes de runtime NDS (`nds/runtime/src/runtime.cpp`)**
  - [x] Overflow de `512U << shift` corregido con aritmética de 64 bits y límite superior
    (`kMaxDtcmSize`/`kMaxItcmSize`); `shift >= 23` ya no envuelve el tamaño a 0 (cubierto
    por test, ver 3.3).
  - [x] `nds_runtime_dispatch()` reescrito: preserva `from_pc`, modo Thumb del llamador y
    de `LR`, y entrega la ejecución al intérprete/recompilado correspondiente.
- [x] **3.2 Lifting C99 real en `nds/recompiler/src/emitter.cpp`**
  - [x] ALU ARM básica, barrel shifter, load/store single/halfword, branches y parte de
    Thumb 16-bit ya se liftean a C99 nativo (263 líneas añadidas en esta rama).
  - [x] `CLZ`, `BLX`/`BL` (ARM y Thumb 32-bit) y `LDM`/`STM` (caso no privilegiado; las
    variantes con S-bit/retorno de excepción quedan deliberadamente en el intérprete) ya
    estaban lifteados de una sesión anterior a esta.
  - [x] **Cerrado (2026-12-19):** `QADD`/`QSUB`/`QDADD`/`QDSUB` (`emit_arm_qadd_family`),
    `SMULxy`/`SMLAxy`/`SMLAWy`/`SMULWy`/`SMLALxy` (`emit_arm_dsp_multiply`), `MUL`/`MLA`
    (`emit_arm_mul`), multiply-long `UMULL`/`UMLAL`/`SMULL`/`SMLAL` (`emit_arm_mul_long`) y
    `LDRD`/`STRD` (`emit_arm_ldrd_strd`) añadidos y cableados en la cadena de despacho de
    `emit_function_body()` **antes** de `emit_arm_data_processing()`, porque la codificación
    de `SMULxy`/`SMLAxy` (bit4=0) no estaba excluida por las máscaras de guarda de ese
    emisor genérico y podía haberse lifteado incorrectamente como ALU genérica una vez
    cableada en el orden equivocado. `nds_runtime_step` deja de ser el fallback real para
    este subconjunto. Commit `0c5ea98`.
- [x] **3.3 Tests y verificación final**
  - [x] Test de CP15 TCM con `shift >= 23` (ya presente,
    `test_armv5te_clz_qadd_dsp_and_cp15`).
  - [x] Test de `nds_runtime_dispatch` hacia una llamada dinámica (BL/BX) con verificación
    de retorno a `LR` (`test_dynamic_arm9_call_runs_until_lr`).
  - [x] Prueba con ROM NDS real (`DRAGON_TEST_NDS_ROM`) ejecuta y vuelca un frame; verificado
    en esta sesión además con una ROM comercial real fuera de CI (Pokémon Diamante) en modo
    `--recomp`: 120 frames sin crash, framebuffer con contenido no uniforme (no es pantalla
    negra).
  - [x] **Cerrado (2026-12-19):** `test_nds_disassemble_and_emit`
    (`nds/recompiler/tests/recomp_unit_tests.cpp`) extendido con instrucciones de las cinco
    familias nuevas de 3.2 y una aserción estática de que el C99 emitido nunca contiene
    `nds_runtime_step(cpu)`. Además, `nds/recompiler/tests/recomp_diff_tests.cpp` (nuevo
    target `nds_recomp_diff_tests`, mismo patrón compile-to-.so + `dlopen` que PSP/PS1)
    compara el resultado de esas mismas instrucciones (QADD con saturación, SMULBB, MUL,
    UMULL, LDRD/STRD) ejecutado por la función compilada contra `cpu_step()` del
    intérprete, registro por registro, flag Q incluido y verificando los bytes que
    LDRD/STRD movieron en memoria. Commit `0c5ea98`.
  - [x] Configure, build (sin errores) y `ctest --output-on-failure`: **64/64 (100%)**,
    por encima de la referencia de 61/61 (y de los 63/63 alcanzados tras 1.3/1.4/2.3/2.4).

---

## FIFA 06 (PSP) — estado y evidencia (2026-12-19)

**Objetivo del alcance (A):** desbloquear el arranque hasta el primer frame real, o
documentar con evidencia por qué no es alcanzable todavía.

**Lo que se confirmó resuelto:** el bucle infinito de 99% CPU en `0x08BBDA80`
(recorrido de lista enlazada con puntero nulo) documentado en sesiones anteriores
**ya no se reproduce**. Con el build actual (`--recomp`, `--headlessframes 1500`,
`DRAGON_PSP_TRACE_FILE`), el PC y `cpu.cycles` avanzan de forma continua durante
los 1500 frames simulados (~25 s de tiempo de juego), sin congelarse.

**Hallazgo nuevo de esta sesión:** el único warning de HLE no implementada que
persiste en el arranque es:

```
[WARN] PSP HLE unimplemented NID 0x912354A7 (ThreadManForUser) pc=0x08BBE840 ra=0x08BBE840 a0=0x0000006F
```

Se identificó por fuerza bruta (SHA-1 de nombres candidatos de `ThreadManForUser`,
comparando contra el NID existente verificado `sceKernelGetThreadId = 0x293B45B8`
como ancla) que `0x912354A7 = sceKernelRotateThreadReadyQueue`. Se implementó en
`psp/runtime/src/hle.cpp` (rotación round-robin real entre hilos `Ready` de la misma
prioridad, con `vblank_yield = 2` para despachar el hilo conmutado). El build y los
61 tests siguen en verde con este cambio.

**Resultado tras el fix:** el warning desaparece (confirmado), pero el comportamiento
visual de FIFA 06 **no cambia**: con `--dump-ppm`, el framebuffer de 480×272 a los
400 frames es **enteramente negro** (un solo color, `(0,0,0)`), pese a que el trace
reporta `ge_cmd=1502` (comandos GE ya ejecutados) y `ge_tri=8` (triángulos ya
enviados) de forma estable desde ~frame 130 en adelante. Es decir: la CPU avanza,
el hilo no está bloqueado por el scheduler, y la GE procesa comandos — pero no hay
píxeles visibles en el framebuffer final.

**Causa raíz NO confirmada (pendiente):** esto apunta a un problema en la ruta de
presentación/composición de `PspGe` (quizás el clear color, el formato de píxel de
salida, o la dirección de framebuffer de display no coincide con el buffer al que se
está dibujando) en lugar de un bloqueo de kernel/scheduler. No se investigó más a
fondo en esta sesión por presupuesto de tiempo: habría requerido trazar el pipeline
de `PspGe::present_frame()` y los registros `GU_DISPLAY`/`sceDisplaySetFrameBuf`
reales que usa FIFA 06, lo cual es un problema distinto (GPU, no kernel/HLE) al que
describía el reporte original de esta tarea.

**Comparación `--interp` ejecutada en esta sesión:** con `--interp` (intérprete puro,
sin código recompilado) el resultado es idéntico — framebuffer 480×272 completamente
negro tras 400 frames, mismo warning de `ModuleMgrForUser` sin cambios. Esto **descarta
el emisor/recompilador como causa**: el problema es específico de `PspGe`/la ruta de
presentación (clear color, formato de píxel, o dirección de framebuffer de display que
no coincide con el buffer real de dibujo), reproducible igual con y sin recompilado.
Queda pendiente trazar `PspGe::present_frame()` y los registros `GU_DISPLAY`/
`sceDisplaySetFrameBuf` reales que usa FIFA 06 para aislar el punto exacto donde se
pierde la salida visual; no se completó en esta sesión por presupuesto de tiempo.

**Nota sobre la ROM usada:** se usó de solo lectura la ROM local
`FIFA '06 - Soccer (USA).cso` desde la biblioteca local del usuario (autorizado por
el dueño), sin copiarla, moverla ni incorporarla al repositorio. `FIFA Soccer '12
(USA).cso` sigue siendo rechazada correctamente por tener el `EBOOT.BIN` cifrado
(comportamiento esperado, no es un bug).

---

### Continuación 2026-12-19 (sesión B): se descarta el GE/display como causa

Siguiendo el orden de investigación pedido (dirección de framebuffer GE vs.
display, formato/stride de píxel, target que nunca se presenta, limpiado tras
dibujar), se instrumentó `psp/runtime/src/ge.cpp` y `psp/runtime/src/hle.cpp`
con trazas opcionales nuevas (activadas por variables de entorno, siguiendo el
patrón ya existente de `DRAGON_PSP_TRACE_FILE`):

- `DRAGON_PSP_GE_TRACE=1`: traza cada `sceGeListEnQueue`/`sceGeListUpdateStallAddr`
  (lista, stall, cmds ejecutados antes/después), cada `sceDisplaySetFrameBuf`
  (topaddr/bufwidth/pixelformat) y cada bloque `BLT` (`sceGuCopyImage`).
- `DRAGON_PSP_SYSCALL_TRACE=1`: traza cada NID HLE despachado (módulo, nombre,
  pc, a0, a1).
- El registro por frame de `DRAGON_PSP_TRACE_FILE` ahora también incluye
  `fb_ptr`/`fb_w`/`fb_pf` (registros FBP/FBW/pixelformat del GE, lo que se
  dibuja) y `disp_top`/`disp_w`/`disp_pf` (lo que fija `sceDisplaySetFrameBuf`,
  lo que se presenta) — nuevos getters `PspGe::draw_fb_ptr/width/pixel_format()`
  en `psp/runtime/include/psp/ge.h`.

**Hallazgo clave:** con estas trazas se confirma que el registro GE (`FBP`) y el
registro de display (`sceDisplaySetFrameBuf`) son **consistentes y correctos**:
durante el arranque (splash del publisher) alternan correctamente en
double-buffer (`0x04000000` / `0x04044000`, exactamente un framebuffer de
diferencia a 480×272×16bpp/stride 512 = `0x44000` bytes), con 8 listas GE
enviadas (`sceGeListEnQueue`) y 7 llamadas a `sceDisplaySetFrameBuf` en
perfecta alternancia buffer-a-buffer. **No hay bug de direccionamiento,
formato de píxel ni stride.**

El problema real: después de esas 8 listas (que terminan en el frame ~33, con
1502 comandos GE / 8 triángulos acumulados), **el hilo principal no vuelve a
enviar ninguna lista GE nunca más**, ni siquiera tras **4000 frames simulados
(~66 s) de ejecución** (`sceGeListEnQueue`/`sceDisplaySetFrameBuf` se quedan
fijos en 8/7 llamadas totales, confirmado con `--headlessframes 4000`). El
framebuffer que `sceDisplaySetFrameBuf` deja seleccionado al final
(`0x04044000`) nunca recibe una escritura posterior (ni por GE ni por `BLT`),
por eso sale negro: es un buffer legítimamente vacío, no un error de
composición.

**Causa secundaria identificada y corregida:** se detectó (mismo método de
fuerza bruta SHA-1 de nombres candidatos usado en sesiones previas) que el NID
`0xB7F46618` (`ModuleMgrForUser`) no implementado que se veía en el log es
`sceKernelLoadModuleByID(fid, flags, opt)`. Se implementó en
`psp/runtime/src/hle.cpp` con el mismo stub que ya existía para
`sceKernelLoadModule` (devuelve un id de módulo falso pero válido, consistente
con el resto del archivo), en vez de el `0` silencioso del camino "no
implementado". **Verificado que esto no es la causa del cuelgue**: tras el fix
el warning desaparece pero `sceGeListEnQueue` sigue fijo en 8 llamadas totales
y el framebuffer sigue negro a los 4000 frames. Se deja el fix igualmente
porque es más correcto que el `0` genérico y no introduce regresiones (61/61
tests verdes).

**Causa raíz real, no resuelta:** trazando todos los NIDs despachados
(`DRAGON_PSP_SYSCALL_TRACE=1`) se ve que, tras detenerse el envío de listas
GE, el juego sigue activo en otro frente: decenas de miles de ciclos
`sceIoOpen("umd0:")` → `sceIoLseek` → `sceIoReadAsync` → `sceIoPollAsync` →
`sceIoClose` (18422 ciclos completos en solo 70 frames, ~263/frame, todos
desde el mismo PC `0x08BB3034`), junto con una cantidad igualmente alta de
`sceKernelGetThreadId`/`sceKernelWaitSema`/`sceKernelSignalSema` (81734
wait/signal emparejados) — un patrón de productor-consumidor entre hilos (o
streaming de assets por sector) que nunca llega a una condición terminal que
reactive el envío de listas GE. `sceUmdGetDriveStat` ya devuelve
`PSP_UMD_PRESENT|PSP_UMD_READY` (0x22) de forma constante, así que no es un
problema de estado de disco. No se identificó con certeza cuál componente de
ese pase de hilos/IO/semáforos es el que debería liberar al hilo de render
(posible callback de finalización de IO asíncrona que el juego espera y que
nuestro HLE nunca invoca activamente, ya que `sceIoSetAsyncCallback` es hoy un
no-op que no registra ni dispara el callback — pero esto no se confirmó con
evidencia directa, solo es la hipótesis más fuerte).

**Veredicto de esta sesión:** el objetivo (A) — desbloquear el render más allá
del splash — **no se alcanzó**. Se descarta con evidencia sólida que sea un
bug de composición GE/display (dirección, formato, stride, buffer-nunca-
mostrado); la causa real es un cuelgue del hilo de render en la capa de
IO/hilos/sincronización tras el splash inicial, cuya resolución completa
requeriría implementar invocación real de callbacks de IO asíncrona hacia el
código guest (una extensión no trivial del runtime HLE, de alcance y riesgo
comparable al resto de pendientes ya señalados en este documento) y no se
intentó a medias en esta sesión por el mismo criterio de prudencia usado para
los demás puntos pendientes de Spec 007.

## Corrección posterior al cierre (2026-12-22)

- [x] **T09 — `nds_recomp_diff_tests` revienta en `windows-mingw`.**
  El CI quedó en rojo desde el merge del PR #4: 62 tests, 1 fallo, SEGFAULT en el
  test diferencial de NDS que agregó el criterio 4, mientras `linux-clang` y
  `linux-gcc` pasaban.
  - **Causa raíz (con evidencia):** el test mantiene dos `dragon::nds::Bus` vivos
    a la vez, porque las comprobaciones finales comparan el estado del intérprete
    contra el del código recompilado. `sizeof(dragon::nds::Bus)` es 1,650,928 B
    (1.57 MiB) por valor — RAM principal, VRAM, paletas, OAM —, así que el test
    pone 3.15 MiB en la pila. MinGW le da 2 MiB de pila a un ejecutable de
    Windows; Linux da 8 MiB, que lo ocultaba. Todos los demás tests de NDS tienen
    un solo `Bus` vivo por función (1.57 MiB, dentro del límite), que es por qué
    este era el único afectado.
  - **Reproducción:** en Linux con `ulimit -s 2048`, el binario sin arreglar
    aborta con SIGSEGV (exit 139) antes de imprimir nada. Con el arreglo pasa, y
    la suite completa pasa 64/64 con la pila limitada a 2 MiB.
  - **Arreglo:** ambos buses al heap en el test, y lo mismo en `run_nds_app()`
    (`nds/runtime/src/frontend.cpp`), que tenía el mismo patrón y es el camino que
    corre en cada paquete de NDS en Windows: 1.57 MiB ahí dejaban menos de 0.4 MiB
    de pila para SDL3, el rasterizador GX y los marcos del juego recompilado.
  - **Vecinos revisados:** ningún otro frontend ni test queda cerca del límite de
    2 MiB. Tamaños por valor: NDS 1.57 MiB, GBA 0.67, PCE 0.63, SNES 0.48, Genesis
    0.49, NES 0.45 (el frontend de NES mantiene dos vivos, 0.93 MiB en total, el
    segundo más expuesto), SMS 0.31, GB 0.20; `Ps1Runtime` y `PspRuntime` son de
    5 y 20 KiB porque ya tienen su memoria en el heap.
