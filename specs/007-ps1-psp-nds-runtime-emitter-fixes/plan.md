# Plan 007: Fixes Críticos de Emisor/Runtime PS1, PSP, NDS y Save States

> **Spec Asociada:** [Spec 007](spec.md)
> **Rama de trabajo:** `feats-and-fixes-2026`

---

## 1. Fases de Implementación

### Fase B1 — PSP Emisor + Endurecimiento CSO/ELF + Save State v2
- **Archivos:**
  - `psp/recompiler/src/emitter.cpp`, `psp/tests/recomp_unit_tests.cpp`
  - `psp/runtime/src/loader.cpp`, `psp/tests/loader_unit_tests.cpp`
  - `psp/runtime/include/psp/runtime.h`, `psp/runtime/src/runtime.cpp`, `psp/runtime/include/psp/{hle,ge,audio}.h`, `psp/runtime/src/{hle,ge,audio}.cpp`
- **Detalles:**
  1. Corregir `BLTZAL`/`BGEZAL`/`BLTZALL`/`BGEZALL`, back-edge cycle poll y `MipsOp::Syscall` inline en `emitter.cpp`.
  2. Añadir límites estrictos en `load_cso()` y lectura acotada en `.shstrtab`.
  3. Implementar serialización binaria versionada (`DRST` `"PSP "` v2) con carga en staging buffer para CPU + memoria + `PspHle` + `PspGe` + `PspAudio`.

### Fase B2 — PS1 Runtime/Emisor + Save State v2
- **Archivos:**
  - `ps1/runtime/src/runtime.cpp`
  - `ps1/recompiler/src/emitter.cpp`
  - `ps1/runtime/include/ps1/{gpu,gte,spu,cdrom,bios_hle}.h`, `ps1/runtime/src/{gpu,gte,spu,cdrom,bios_hle}.cpp`
  - `ps1/tests/recomp_unit_tests.cpp`, `ps1/tests/spu_bios_unit_tests.cpp`
- **Detalles:**
  1. Convertir `Ps1Runtime::run_frame()` en bucle presupuestado con chunking de timers/GPU/CD-ROM/IRQ.
  2. Corregir PC unwind, `BLTZAL`/`BGEZAL`, poll de back-edges y `default:` (sin NOP silencioso) en `ps1/recompiler/src/emitter.cpp`.
  3. Implementar save state versionado (`DRST` `"PS1 "` v2) completo y atómico.

### Fase B3 — NDS `nds_runtime_dispatch`, CP15 y Lifting C99 Real
- **Archivos:**
  - `nds/runtime/src/runtime.cpp`
  - `nds/recompiler/src/emitter.cpp`, `nds/recompiler/include/nds/emitter.h`
  - `nds/tests/recomp_unit_tests.cpp`, `nds/tests/cpu_unit_tests.cpp`
- **Detalles:**
  1. Corregir overflow de `512U << shift` en configuración de regiones TCM CP15.
  2. Reescribir `nds_runtime_dispatch()` para ejecutar callees no compilados vía intérprete hasta retornar o ceder el frame.
  3. Portar el lifting C99 ARM/Thumb de `gba/recompiler/src/emitter.cpp` a `nds/recompiler/src/emitter.cpp` y añadir opcodes ARMv5TE (`CLZ`, `BLX`, DSP `QADD/QSUB/SMULxy`, `LDRD/STRD`).
  4. Validar con tests diferenciales (intérprete vs C99 emitido) en `nds_recomp_unit_tests`.

---

## 2. Riesgos y Mitigaciones

| Riesgo | Mitigación |
|---|---|
| Cambio de comportamiento en PSP rompe *Capcom Classics* o *Corpse Party* | Mantener tests unitarios estrictos en `psp_recomp_unit_tests` y verificar hashes de frame si existen ISOs locales (sin modificar `roms/`). |
| Complejidad de portar `gbarecomp` a `ndsrecomp` (diferencias ARMv4T vs ARMv5TE, `LDR PC` interworking) | Consultar GBATEK para reglas exactas de interworking ARMv5 (`LDR PC`, `POP {PC}`, `BLX`) y validar cada grupo con tests diferenciales contra el intérprete ARM946E-S. |
| Save states antiguos v1 existentes en disco | Detectar campo `version`: rechazar v1 limpiamente con mensaje claro sin corromper estado vivo. |
