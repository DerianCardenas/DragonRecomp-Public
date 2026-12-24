# Spec 007: Fixes Críticos de Emisor/Runtime PS1, PSP, NDS y Endurecimiento CSO/ELF/Save States (Fase 1 — Bloque B / P0)

> **Estado:** COMPLETADA (2026-12-19 en `feats-and-fixes-2026`, mergeada a `main` vía PR #4 `4b881d5`;
> commits `fd1ab4a`, `fabd9e3`, `2ca6627`, `05006cd`, `0c5ea98`, `e93c514`, `5171dbd`, `16d496b`).
> Fases B1/B2/B3 cerradas y los 5 criterios de aceptación verificados con `ctest` **64/64 (100%)**.
> Único punto abierto fuera de alcance: desbloqueo visual de *FIFA 06* (PSP), documentado con
> evidencia en [`tasks.md`](tasks.md) y recogido en §5.
> **Prioridad:** P0 (Crítico — segundo bloque de ejecución en `feats-and-fixes-2026`)
> **Auditoría origen:** [`docs/audits/2026-12-14-code-review.md`](../../docs/audits/2026-12-14-code-review.md) (§2.1 ítems 5–7, 11–12)
> **Dependencias:** Independiente de Spec 006 (puede ejecutarse en paralelo o inmediatamente después); prerequisito de Spec 008 (PS1 E2E y `--verify`).
> **Alcance:** `ps1/runtime/`, `ps1/recompiler/`, `psp/runtime/`, `psp/recompiler/`, `nds/runtime/`, `nds/recompiler/`.

---

## 1. Resumen Ejecutivo y Problema

Aunque los tests unitarios de PS1, PSP y NDS pasan en `main` (`daeabce`) y el PR #2 (`33818a8`) logró arranque comercial bit-exacto en PSP (*Capcom Classics* y *Corpse Party*), la auditoría de código identificó **bugs P0** que rompen la ejecución nativa real de **PS1** y **NDS**, dejan huecos de corrección/seguridad en **PSP** y corrompen el estado en save states de **PSP/PS1**:

1. **PS1 nativo roto (`ps1/runtime/src/runtime.cpp`, `ps1/recompiler/src/emitter.cpp`):**
   - `Ps1Runtime::run_frame()` invoca una sola función recompilada por frame y solo avanza timers al final del frame.
   - El unwind por `halted || vblank_yield` sobrescribe `cpu->pc = pc + 8` del caller externo.
   - `BLTZAL`/`BGEZAL` emiten `return;` en lugar de continuar en `pc + 8` y modifican `$ra` antes de evaluar la condición.
   - Los saltos hacia atrás (`goto L_...`) no consultan presupuesto de ciclos/VBlank/IRQ (cuelgue infinito en busy-wait).
   - `default: break;` convierte opcodes no soportados en NOP silenciosos.
2. **PSP emisor nativo (`psp/recompiler/src/emitter.cpp`):**
   - Mismo bug en `BLTZAL`/`BGEZAL`/`BLTZALL`/`BGEZALL` (`$ra` modificado antes de `cond` + `return;` prematuro).
   - Sin poll de ciclos en back-edges `goto L_...` (spin-wait sin syscall congela el hilo).
   - `MipsOp::Syscall` inline no comprueba `if (cpu->halted || cpu->vblank_yield) return;`.
3. **NDS nativo roto (`nds/runtime/src/runtime.cpp`, `nds/recompiler/src/emitter.cpp`):**
   - `nds_runtime_dispatch()` ante un target no compilado (overlays, ITCM, BLZ) solo asigna `cpu->r[15] = target` y retorna inmediatamente al caller sin ejecutar el callee.
   - `ndsrecomp` es actualmente un wrapper ~95% alrededor de `nds_runtime_step(cpu)` (solo traduce `B`/`BL`/`BLX`, `BX LR`, `CLZ` y ramas locales Thumb), más lento que el intérprete puro.
   - Overflow en `512U << shift` (`nds/runtime/src/runtime.cpp:74,78`) para `shift >= 23`.
4. **Parsers CSO/ELF y Save States PSP/PS1 (`psp/runtime/src/{loader,runtime}.cpp`, `ps1/runtime/src/runtime.cpp`):**
   - `load_psp_image()` no acota `num_blocks`/`chunk_len` en CSO y usa `strcmp` sin límite de buffer sobre `.shstrtab`.
   - `save_state()` / `load_state()` en PSP y PS1 omiten HLE/GE/GPU/GTE/SPU/CDROM, serializan structs C++ crudos con padding/punteros y `load_state()` sobrescribe RAM/VRAM antes de comprobar errores de lectura (destructivo).

---

## 2. Estado Actual (Ya Trabajado vs. Pendiente)

### Ya completado en `main` (`daeabce`, incl. PR #2 `33818a8`)
- [x] **PSP Loader PRX/Prometheus:** multi-`R_MIPS_HI16`, deduplicación `PT_PRXRELOC`/`SHT_PRXRELOC`, `module_start`, `EBOOT.OLD` (`psp_loader_unit_tests`).
- [x] **PSP Runtime/HLE/GE comercial:** `kModuleReturnStub`, `run_frame()` presupuestado, preservación de PC en unwind de `jal`/`jalr`, scheduling cooperativo vblank-aware, `ReferThreadStatus`, `AudioOutput2`, `VTimer`, `sceUtility*`, GE reversed-Z/CLEARMODE/GU_SPRITES/swizzle-stride. Verificado bit-exacto en *Capcom Classics* y *Corpse Party*.
- [x] **PS1 base:** intérprete R3000A + GTE COP2, GPU software, SPU ADPCM, `psxrecomp` CFG/emisor inicial y suites unitarias (`ps1_cpu_gte_unit_tests`, `ps1_gpu_unit_tests`, `ps1_spu_bios_unit_tests`, `ps1_recomp_unit_tests`).
- [x] **NDS base:** intérprete ARM946E-S + ARM7TDMI, 2D A/B, GX3D sobre `SoftGpu3d`, `ndsrecomp` CFG inicial y suites unitarias (`nds_*_unit_tests`).

### Cerrado por esta spec (2026-12-19)
- [x] Corregir `Ps1Runtime::run_frame()` y los 4 bugs P0 de `ps1/recompiler/src/emitter.cpp`. *(Bucle presupuestado por chunks de 500 ciclos con CD-ROM/timers/IRQ intercalados; `BLTZAL`/`BGEZAL` con la condición evaluada antes de escribir `$ra`; PC preservado en el fallback del intérprete; poll de ciclos/VBlank en back-edges — tareas 2.1/2.2.)*
- [x] Corregir los 3 bugs P0 de `psp/recompiler/src/emitter.cpp`. *(Condición en variable `_c` para la familia `B*ZAL*`, poll de presupuesto de ciclos en back-edges y chequeo `halted || vblank_yield` tras `Syscall` inline — tarea 1.1.)*
- [x] Endurecer parser CSO/ELF en PSP y reescribir save states atómicos y completos para PSP y PS1. *(`block_size`/`disc_total_bytes`/`chunk_len` acotados y `.shstrtab` vía `memchr`/`memcmp`; Save State v2 con checksum FNV-1a32, buffers de staging y commit atómico, serializando además `PspHle`/`PspGe`/`PspAudio` y `Ps1Cdrom`/`Ps1Bus`/`Ps1BiosHle` — tareas 1.2/1.3/2.3.)*
- [x] Corregir `nds_runtime_dispatch()` + overflow CP15 y reemplazar el wrapper de `nds/recompiler/src/emitter.cpp` por lifting C99 real ARMv5TE/Thumb. *(Overflow `512U << shift` con aritmética de 64 bits; dispatch que preserva `from_pc` y el modo Thumb del llamador; lifting ALU/barrel shifter/load-store/branches, `CLZ`, `BLX`/`BL`, `LDM`/`STM`, familia `QADD`, `SMULxy`/`SMLAxy`/`SMLALxy`, `MUL`/`MLA`, multiply-long y `LDRD`/`STRD` — tareas 3.1/3.2.)*

---

## 3. Requisitos Técnicos Detallados

### 3.1 PS1 Runtime & Emisor (`ps1/`)
- **`Ps1Runtime::run_frame()` (`ps1/runtime/src/runtime.cpp:85-106`):**
  - Ejecutar bucle presupuestado hasta `kCyclesPerFrame` o `vblank_yield`/`halted` (análogamente al modelo verificado de PSP en PR #2), despachando nativo o intérprete según disponibilidad de `lookup_recomp(cpu_.pc)`.
  - Intercalar `step_timers()` / GPU / CD-ROM / IRQ a intervalos regulares de ciclos (chunking) dentro del frame, nunca solo una vez al final.
- **`ps1/recompiler/src/emitter.cpp`:**
  - **PC unwind (`:326,338`):** comprobar `if (cpu->halted || cpu->vblank_yield) return;` **antes** de reasignar `cpu->pc = pc + 8` tras cada llamada `func_*` / `ps1_runtime_dispatch`.
  - **`BLTZAL`/`BGEZAL` (`:370-380`):** evaluar `bool taken = ...;` antes de escribir `$ra = pc + 8` (respetando semántica MIPS donde `rs == $ra` lee el valor previo); ejecutar el delay slot; llamar al target si `taken` y **continuar** en `pc + 8` al volver (no `return;` salvo unwind por `halted || vblank_yield`).
  - **Poll en back-edges (`goto L_...`):** acumular ciclos del bloque y en saltos hacia atrás (`target <= pc`) verificar presupuesto de ciclos / VBlank / IRQ pendientes, cediendo con `cpu->pc = target; cpu->vblank_yield = 1; return;` si se agota el presupuesto.
  - **`default:` (`:257-258`):** nunca emitir NOP silencioso; delegar al step del intérprete (`cpu->pc = pc; ps1_runtime_step_one(cpu);`) o fallar con diagnóstico explícito en modo estricto.

### 3.2 PSP Emisor (`psp/recompiler/src/emitter.cpp`)
- **`BLTZAL`/`BGEZAL`/`BLTZALL`/`BGEZALL` (`:427-449`):** evaluar condición antes de actualizar `$ra = pc + 8`; en variantes likely (`*L`), ejecutar delay slot solo si la rama se toma; continuar en `pc + 8` tras la llamada en lugar de emitir `return;` incondicional.
- **Poll de ciclos en back-edges (`goto L_...`):** en saltos hacia atrás dentro de funciones nativas, acumular ciclos y ceder limpiamente (`cpu->pc = target; cpu->vblank_yield = 1; return;`) cuando el bloque exceda el presupuesto del frame/slice, evitando congelación en spin-waits sin syscall.
- **`MipsOp::Syscall` inline (`:259-261, 360`):** emitir `if (cpu->halted || cpu->vblank_yield) return;` tras toda syscall inline (en cuerpo y delay slot) manteniendo intacto `cpu->pc` establecido por HLE.

### 3.3 Endurecimiento CSO/ELF y Save States Atómicos (PSP & PS1)
- **Parser CSO/ELF (`psp/runtime/src/loader.cpp:498, 669, 785-787`):**
  - Validar `block_size > 0` (potencia de 2 o rango razonable ≤ 1 MiB), `total_bytes <= kMaxUmdSize` (2 GiB), `num_blocks` acotado antes de alocar `index_table`, y `chunk_len <= block_size * 2 + 64` antes de inflar con zlib.
  - En lectura de `.shstrtab`, usar búsqueda con cota explícita (`strnlen`/rango `[shstr_off, shstr_end)`) en lugar de `std::strcmp` sin límite.
- **Save States completos y atómicos (`psp/runtime/src/runtime.cpp:139-181`, `ps1/runtime/src/runtime.cpp:108-145`):**
  - Formato binario versionado (`DRST` + tag `"PSP "` / `"PS1 "` + `version = 2` + checksum CRC32/SHA-1 de payload), sin volcar structs C++ con punteros o padding dependiente de ABI.
  - **PSP:** serializar CPU (GPR/HI/LO/FPU/VFPU/PC/cycles), RAM/VRAM/Scratchpad, `PspHle` (hilos, contextos, semáforos, event flags, mutexes, timers, descriptores de archivo activos/offsets, estado utility/vblank), `PspGe` (matrices, viewport/scissor/blend/CLUT/textura/listas pendientes) y estado de `PspAudio`.
  - **PS1:** serializar CPU (GPR/HI/LO/COP0/PC/cycles), RAM/Scratchpad/VRAM, `Ps1Gpu` (registros de modo/draw area/offset/CLUT/texpage/FIFO), `Ps1Gte` (registros datos/control), `Ps1Spu` (24 voces, ADSR, SPU RAM), `Ps1Cdrom` (posición, FIFO, IRQ pendientes), Timers/DMA/IRQ y estado de `Ps1BiosHle`.
  - **Carga no destructiva:** leer y validar cabecera, versión y tamaño completo en un objeto/estado temporal en memoria; solo aplicar `std::swap`/commit al runtime vivo tras verificar `f.good()` y checksum válido.

### 3.4 NDS Nativo (`nds/`)
- **`nds_runtime_dispatch()` y CP15 (`nds/runtime/src/runtime.cpp:74,78,120-134`):**
  - Corregir `512U << shift`: validar `shift` en rango (p. ej. `uint64_t size = 512ULL << shift;` acotado a límites válidos de ITCM/DTCM según GBATEK).
  - Cuando `target` no tenga función recompilada (overlays, ITCM, BLZ): guardar `uint32_t return_pc = cpu->r[14];` (para llamadas `BL`/`BLX`) y ejecutar el intérprete ARM9 hasta retornar a `return_pc` (o hasta `vblank_yield`/`halted` o entrada a otra función compilada), en vez de retornar inmediatamente al caller sin ejecutar el callee.
- **Lifting C99 real en `nds/recompiler/src/emitter.cpp:45-149`:**
  - Reutilizar los patrones probados de `gba/recompiler/src/emitter.cpp` (ARMv4T + Thumb) y extender con instrucciones ARMv5TE del ARM946E-S (`CLZ`, `BLX`, `QADD`/`QSUB`/`QDADD`/`QDSUB`, `SMULxy`/`SMLAxy`/`SMLALxy`/`SMULWy`/`SMLAWy`, `LDRD`/`STRD`).
  - Reducir el uso de `nds_runtime_step(cpu)` exclusivamente a instrucciones privilegiadas/coprocesador exóticas (`MCR`/`MRC` complejos, `SWI`, opcodes no cubiertos), dejando ALU, load/store, multiply, shifts, `LDM`/`STM`, branches y Thumb 16-bit levantados directamente a C99 nativo.
  - Verificar equivalencia diferencial (mismos registros y memoria que el intérprete) en `nds_recomp_unit_tests`.

---

## 4. Criterios de Aceptación Verificables

1. **PS1:**
   - Test diferencial (`ps1_recomp_unit_tests`): programa sintético con llamadas anidadas, `BLTZAL`/`BGEZAL` (incl. `rs == $ra`), loop busy-wait esperando VBlank/timer y opcode no soportado produce estado bit-exacto entre intérprete y código C99 nativo, sin cuelgues ni clobber de PC.
2. **PSP:**
   - Test diferencial (`psp_recomp_unit_tests`): `BLTZAL`/`BGEZAL`/`BLTZALL`/`BGEZALL`, spin-wait en back-edge y `Syscall` inline coinciden bit a bit con el intérprete.
   - Regresión verificada: los tests PSP existentes y (en local con ISOs) *Capcom Classics* y *Corpse Party* mantienen salida bit-exacta.
   - Test de fuzz/corrupción en `psp_loader_unit_tests`: CSO con `num_blocks` gigantesco, `block_size == 0`, `chunk_len` overflow y ELF con `.shstrtab` sin NUL-terminator son rechazados limpiamente sin crash ni OOM.
3. **Save States PSP & PS1:**
   - Round-trip `save_state` → mutar estado de runtime/periféricos → `load_state` restaura CPU + HLE/GE (PSP) y CPU + GPU/GTE/SPU/CDROM (PS1) de forma verificable en CTest.
   - Cargar un archivo truncado o corrupto retorna `false` y deja **intacta** la RAM/VRAM/registros previos del runtime.
4. **NDS:**
   - `nds_recomp_unit_tests` verifica que código ARMv5TE y Thumb levanta a C99 nativo (al menos los grupos ALU, load/store, `LDM`/`STM`, branches, `BLX`, `CLZ`, `SMULxy`) sin emitir `nds_runtime_step` en esas instrucciones.
   - Test de llamada desde función compilada a callee dinámico en RAM/ITCM vía `nds_runtime_dispatch` ejecuta completamente el callee y retorna al punto esperado.
   - Test de CP15 con `shift >= 23` no produce overflow a `0`.
5. **Build limpio:** 0 warnings y 100% CTests en verde.

---

## 5. Verificación de Cierre (2026-12-19)

Los 5 criterios de §4 se consideran cumplidos con la siguiente evidencia:

| Criterio | Evidencia |
| --- | --- |
| 1 (PS1) | `ps1_recomp_unit_tests` + nuevo `ps1/recompiler/tests/recomp_diff_tests.cpp` (compila a `.so`, `dlopen` y compara contra el intérprete). |
| 2 (PSP) | `psp_recomp_unit_tests` + nuevo `psp/recompiler/tests/recomp_diff_tests.cpp`; fuzz CSO/ELF en `psp_loader_unit_tests`. |
| 3 (Save States) | Round-trip, carga truncada y carga corrupta no destructiva en PSP y PS1 (`kPspSaveVersion` → 2, `kPs1SaveVersion` → 3, checksum FNV-1a32 validado antes del commit atómico). |
| 4 (NDS) | `test_nds_disassemble_and_emit` (ausencia de `nds_runtime_step` en los grupos levantados), test de `nds_runtime_dispatch` hacia callee dinámico y test de CP15 con `shift >= 23`. |
| 5 (Build) | `cmake --build build` sin warnings y `ctest --test-dir build` **64/64 (100%)**, por encima de la referencia de 61/61 de la línea base `daeabce`. |

**Corrección posterior al cierre (2026-12-22).** La evidencia del criterio 5 era de
Linux. En el CI, el job `windows-mingw` quedó en rojo desde el merge del PR #4
(62 tests, 1 fallo): `nds_recomp_diff_tests`, el test agregado por el criterio 4,
abortaba con SEGFAULT. Causa raíz: el test mantiene dos `dragon::nds::Bus` vivos a
la vez para compararlos y cada uno ocupa 1,650,928 B (1.57 MiB) por valor, o sea
3.15 MiB de pila; MinGW da 2 MiB de pila a un ejecutable de Windows y Linux da 8,
que lo ocultaba. Reproducido en Linux con `ulimit -s 2048` (SIGSEGV) y corregido
moviendo ambos buses al heap. El mismo patrón estaba en `run_nds_app()`
(`nds/runtime/src/frontend.cpp`), el camino que corre en cada paquete de NDS en
Windows, y también se corrigió.

**Fuera de alcance / no alcanzado:** el desbloqueo visual de *FIFA 06* (PSP). Queda
descartado con evidencia que sea un bug de composición GE/display (dirección,
formato, stride y alternancia double-buffer verificados correctos); la causa real
es que el hilo de render se detiene tras el splash dentro de un ciclo
`sceIoOpen`/`sceIoLseek`/`sceIoReadAsync`/`sceIoPollAsync`/`sceIoClose` con
semáforos emparejados que nunca alcanza su condición terminal. La hipótesis más
fuerte (no confirmada) es que `sceIoSetAsyncCallback` es hoy un no-op y el juego
espera la invocación real del callback hacia el código guest. El detalle completo
está en [`tasks.md`](tasks.md), sección "FIFA 06 (PSP) — estado y evidencia".
