# Especificación R&D: Recompilación Estática Genérica de Nintendo 64 (`N64_GENERIC_RECOMP_SPEC.md`)

**Versión:** v2.0 (Validada empíricamente sobre 296 ROMs comerciales en modo solo lectura)  
**Fase del Roadmap:** Fase 1.3 (R&D — Estudio Arquitectónico)  
**Consola Objetivo:** Nintendo 64 (`n64recomp` — implementación en Fase 3.2)  
**CPU Principal:** NEC VR4300i (MIPS III 64-bit, 93.75 MHz, FPU CP1 IEEE-754, TLB de 32 entradas)  
**Coprocesador (RCP):** Reality Signal Processor (RSP, 62.5 MHz, MIPS + VU SIMD 128-bit, 4 KiB IMEM / 4 KiB DMEM) + Reality Display Processor (RDP, rasterizador por spans/tiles)  

**Referencias primarias verificadas:**
- N64brew Wiki (VR4300i, RCP, memoria, CIC/IPL3, PIF CIC-6105, `SP_STATUS`, TLB): https://n64brew.dev/wiki/Main_Page
- NEC VR4300 User's Manual (MIPS III ISA, CP0, `CACHE`, TLB, FPU)
- N64Recomp (arquitectura de referencia basada en ELF/decomp): https://github.com/N64Recomp/N64Recomp
- RT64 (renderizador diferido / compute RSP+RDP para ports nativos): https://github.com/rt64/rt64
- paraLLEl-RDP (arquitectura LLE bit-exact del RDP en Vulkan Compute): https://github.com/Themaister/parallel-rdp-standalone
- DragonRecomp Core Specs: [SPEC.md](SPEC.md), [AUTO_PIPELINE_SPEC.md](AUTO_PIPELINE_SPEC.md), [ROADMAP.md](ROADMAP.md)

---

## 1. Resumen Ejecutivo y Planteamiento del Problema

### 1.1 ¿Por qué N64Recomp actual NO es genérico?
Proyectos pioneros como **N64Recomp** (*Zelda64Recomp*, *Star Fox 64 Recompiled*) demostraron que la recompilación estática de N64 a C produce ports nativos sobresalientes (60+ FPS, latencia mínima, integración con RT64). Sin embargo, su arquitectura exige **cuatro artefactos manuales por juego y por revisión de ROM** que impiden una experiencia *drag & drop* genérica en DragonRecomp Studio:

1. **Archivo ELF con tabla de símbolos** generado por un proyecto previo de decompilación (`sm64`, `oot`, `mm`, `sf64`) para delimitar funciones y distinguir código de datos.
2. **Mapa manual de overlays** (`VROM`, `VRAM`, `BSS`, relocaciones) ligado a una revisión exacta (`US v1.0` ≠ `US v1.1` ≠ `JP`).
3. **Parches manuales de `libultra`**: intercepta símbolos del kernel (`__osDispatchThread`, `osPiStartDma`, `osViSwapBuffer`, `osSpTaskLoad`) para reescribir threading y E/S en C++ del host.
4. **Cobertura acotada a microcódigos RSP estándar**: títulos con microcódigos propietarios (Factor 5, Boss Game Studios, *Conker* MP3, *RE2*) o uso agresivo del TLB requieren ingeniería inversa dedicada.

### 1.2 La Tesis de DragonRecomp para N64 Genérico
DragonRecomp ya validó en 6 consolas (NES, SNES, GB/GBC, GBA, SMS/GG, PC Engine) un principio clave: **un recompilador estático no necesita 100% de cobertura en el primer pase si comparte `CpuState` y bus determinista con un intérprete de referencia + ciclo de auto-aprendizaje incremental en Studio**.

Para lograr recompilación genérica de `.z64` / `.v64` / `.n64` **sin exigir ELF ni símbolos externos**, esta especificación define una arquitectura en **cinco pilares** respaldados por auditoría empírica de 296 ROMs comerciales (§2.5):

1. **Stage 1 — Descubrimiento sin símbolos a prueba de datos comprimidos (§3):** normalización por magic (nunca por extensión), HLE-IPL3 con ajuste exacto de CIC (`6101`–`6106`), propagación obligatoria `LUI + ADDIU/ORI → JR` del stub CRT0 de `makerom`, puerta estricta de legalidad VR4300i por bloque básico (evita decodificar datos Yaz0/RareZip como código), escaneo de prólogos MIPS y resolvedor de jump tables IDO + GCC O2.
2. **Stage 2 — Overlays DMA y código relocado en heap sin tablas manuales (§4):** tracking de suciedad a **granularidad de línea de I-Cache real (32 bytes)** (eliminando el *false sharing* `.text`/`.data` en páginas de 4 KiB) + hashing exacto del cuerpo `[func_start, func_end)` + **normalización por relocación** (y caché rápido de bloques para código efímero del heap en *Zelda OoT/MM*) + `overlay_cache.bin` incremental en Studio.
3. **Stage 3 — Lifter VR4300i y ejecución fiel de `libultra` sobre `common/mips` (§5):** semántica MIPS III 64-bit, delay slots + *branch-likely*, RDRAM Big-Endian nativo con `MOVBE`/`bswap`, LUT software de TLB 32 entradas con relleno exacto de `BadVAddr`/`Context`/`XContext`/`EntryHi`, y **trampolín de pila seguro** para ejecutar `__osDispatchThread`/`ERET` sin parchear el kernel ni desbordar la pila C.
4. **Stage 4 — Pipeline gráfico/audio dual RSP+RDP sobre `common/gpu3d` (§6):**
   - **Tier 1 (HLE rápido, ~95% del catálogo):** traducción de las 5 familias GBI (`Fast3D`, `F3DEX`, `F3DEX2`, `L3DEX`, `S2DEX`) + Audio ABI/NAudio sobre `common/gpu3d` (SDL3_GPU / Vulkan), cumpliendo estrictamente el **protocolo SP Yield (`SIG0`/`SIG1`/`SIG2`)**.
   - **Tier 2 (LLE fallback, ~100% del catálogo):** despacho automático por huella de `OSTask` a intérprete RSP LLE (4 KiB IMEM/DMEM con SIMD del host) + RDP LLE en compute shaders (estilo *paraLLEl-RDP*) para microcódigos custom.
5. **Contratos de reutilización y hardware real (§7–§9):** protocolo **PIF CIC-6105 challenge-response**, mapa exacto de globales `0x80000300–0x80000343`, Save States `DRST` v2 comprimidos con LZ4, y contratos de interfaz obligatorios para **`common/gpu3d` (Fase 2.2 NDS)** y **`common/mips` (Fase 2.3 PSP / 3.1 PS1)**.

```mermaid
flowchart TD
    ROM["ROM cruda (.z64 / .v64 / .n64)"] --> LOADER["Normalizador por Magic BE + CIC (IPL3 CRC32) + HLE-IPL3"]
    LOADER --> BOOT["Boot Segment (1 MiB @ 0x1000 -> effective_entry_pc)"]
    BOOT --> DIS["Stage 1: CRT0 ConstProp + CFG Legalidad Estricta + Prólogos + Jump Tables"]
    DIS --> LIFT["Stage 3: Lifter common/mips (MIPS III 64-bit -> C99)"]
    LIFT --> BIN["Ejecutable Nativo + Runtime N64 (VR4300i + Bus + TLB + PIF/CIC6105)"]

    BIN --> EXEC{"Despacho (vaddr, body_hash / reloc_hash)"}
    EXEC -->|"Hit en tabla C99"| NATIVE["Función C99 recompilada"]
    EXEC -->|"Miss (overlay DMA / descomprimido / heap)"| FALLBACK["Intérprete VR4300i + Capturador de Overlays"]
    FALLBACK -->|"Snapshot en overlay_cache.bin (OVLC v1)"| STUDIO["DragonRecomp Studio Auto-Pipeline"]
    STUDIO -.->|"Recompilación incremental (solo nuevos .c)"| DIS

    BIN --> RCP{"OSTask / SP_STATUS_REG (con protocolo Yield SIG0..2)"}
    RCP -->|"uCode estándar (~95% catálogo)"| HLE["Tier 1: HLE GBI (Fast3D/F3DEX/F3DEX2/L3DEX/S2DEX) -> common/gpu3d"]
    RCP -->|"uCode custom / modo preciso"| LLE["Tier 2: RSP LLE (SIMD 4 KiB IMEM/DMEM) -> RDP Compute Shader"]
```

---

## 2. Arquitectura de Hardware N64 y Auditoría Empírica (296 ROMs)

### 2.1 Relojes y Temporización
| Dominio | Frecuencia | Nota crítica para el runtime |
| :--- | :---: | :--- |
| **CPU VR4300i** | **93.75 MHz** | ~1,562,500 ciclos por frame NTSC (60 Hz) / ~1,875,000 ciclos PAL (50 Hz) |
| **CP0 `Count` (`$9`)** | **46.875 MHz** | Incrementa exactamente a **1/2 del reloj CPU** (`cpu->cycles >> 1`). Usado por `osGetTime()`, `osSetTimer()`, Rareware y Factor 5 |
| **RCP (RSP + RDP)** | **62.50 MHz** | 2/3 del reloj CPU (`DPC_CLOCK_REG`) |
| **VI (Video Interface)** | **48.681812 MHz** (NTSC) / **49.656530 MHz** (PAL) | Reloj maestro de `AI_DACRATE` e interrupción vertical `VI_V_INTR_REG` (`0x0440000C`) |

### 2.2 Formatos de Imagen ROM, HLE-IPL3 y Tabla CIC
Las ROMs se identifican **estrictamente por los 4 bytes mágicos en `0x00..0x03`** (configuración inicial del bus PI), **jamás por extensión de archivo**:

| Formato Real | Orden | Magic (`0x00..0x03`) | Conversión al cargar |
| :--- | :--- | :---: | :--- |
| **Big-Endian (`.z64`)** | ABCD | `80 37 12 40` | Directo (formato canónico interno) |
| **Byte-Swapped (`.v64`)** | BADC | `37 80 40 12` | Swap de cada par de bytes `(0↔1, 2↔3)` |
| **Little-Endian (`.n64`)** | DCBA | `40 12 37 80` | `bswap32` de cada palabra de 32 bits |

**Tabla CIC (CRC32 de IPL3 `0x0040..0x0FFF`, 4,032 bytes):**

| CIC | CRC32 de IPL3 | Seed | `osCicId` | Ajuste sobre `entry_pc` (`0x08`) | Notas especiales |
| :---: | :---: | :---: | :---: | :--- | :--- |
| **6101** | `0x6170A4A1` | `0x3F` | `6101` | Sin cambio | *Star Fox 64 (US)* |
| **6102 / 7101** | `0x90BB6CB5` | `0x3F` | `6102` | Sin cambio | Estándar (~91.6% del catálogo) |
| **6103 / 7103** | `0x0B050EE0` | `0x78` | `6103` | **`entry_pc - 0x00100000`** | *Paper Mario*, *Banjo-Kazooie*, *Super Smash Bros.*, *Kirby 64*, *DKR* |
| **6105 / 7105** | `0x98BC2C86` | `0x91` | `6105` | Sin cambio | **Requiere challenge-response PIF en caliente (§7.4)** (*OoT*, *MM*, *Banjo-Tooie*, *Perfect Dark*, *Conker*, *DK64*) |
| **6106 / 7106** | `0xACC8580A` | `0x85` | `6106` | **`entry_pc - 0x00200000`** | *F-Zero X*, *Yoshi's Story*, *Cruis'n World* |

### 2.3 Variables Globales de Arranque en RDRAM (`0x80000300–0x80000343`)
El cargador **HLE-IPL3** (que elimina la necesidad de cualquier ROM PIF propietaria) debe inicializar obligatoriamente la tabla de globales del sistema operativo en RDRAM antes de saltar a `effective_entry_pc`, además de copiar el 1 MiB inicial (`ROM[0x1000..0x100FFF]` → `RDRAM[effective_entry_pc & 0x1FFFFFFF]`) e inicializar `CP0.Status = 0x34000000`, `CP0.Config = 0x0006E463`, `SP_STATUS = HALT`:

| Dirección KSEG0 | Tamaño | Símbolo `libultra` | Valor inicial HLE-IPL3 |
| :--- | :---: | :--- | :--- |
| `0x80000300` | 4 B | `osTvType` | `1` (NTSC: región `E`/`J`) · `0` (PAL: región `P`/`D`/`F`/`I`/`S`/`U`) · `2` (MPAL) |
| `0x80000304` | 4 B | `osRomType` | `0` (GamePak / Cartucho) |
| `0x80000308` | 4 B | `osRomBase` | `0xB0000000` (Cart Domain 1 Address 2 en KSEG1) |
| `0x8000030C` | 4 B | `osResetType` | `0` (Cold Boot; `1` en Soft Reset/NMI) |
| `0x80000310` | 4 B | `osCicId` | ID numérico CIC (`6101`, `6102`, `6103`, `6105`, `6106`) |
| `0x80000314` | 4 B | `osVersion` | `0x00000001` (revisión hardware PIF/RCP estándar) |
| `0x80000318` | 4 B | `osMemSize` | `0x00400000` (4 MiB) o `0x00800000` (8 MiB Expansion Pak) |
| `0x8000031C` | 40 B | `osAppNMIBuffer` | Cero en Cold Boot; preservado a través de Soft Reset (NMI) |

### 2.4 Mapa de Memoria Física y Espacios Virtuales VR4300i
| Rango Virtual | Segmento | Traducción | Uso en N64 |
| :--- | :--- | :--- | :--- |
| `0x00000000–0x7FFFFFFF` | **KUSEG** | **TLB (32 entradas)** | Overlays virtuales y mapeos de memoria (*GoldenEye*, *Perfect Dark*, *Conker*, *Banjo-Tooie*, *RE2*) |
| `0x80000000–0x9FFFFFFF` | **KSEG0** | Directo (`vaddr & 0x1FFFFFFF`) | **95% del código y datos en RDRAM** (`0x80000000–0x807FFFFF`), cacheado (WB) |
| `0xA0000000–0xBFFFFFFF` | **KSEG1** | Directo (`vaddr & 0x1FFFFFFF`) | **MMIO RCP/PI/VI/AI/SI/PIF**, ROM cart (`0xB0000000+`), buffers DMA sin caché |
| `0xC0000000–0xFFFFFFFF` | **KSSEG / KSEG3** | **TLB (32 entradas)** | Mapeo kernel virtual (ej. *Paper Mario* / *Majora's Mask*) |

**Bloques físicos MMIO principales (`paddr`):**
- `0x00000000–0x007FFFFF`: RDRAM (4/8 MiB) · `0x03F00000`: RDRAM Regs
- `0x04000000–0x04000FFF` / `0x04001000–0x04001FFF`: SP DMEM (4 KiB) / SP IMEM (4 KiB)
- `0x04040000–0x0404001F`: **SP Regs** (`SP_MEM_ADDR`, `SP_DRAM_ADDR`, `SP_RD_LEN`, `SP_WR_LEN`, `SP_STATUS`, `SP_DMA_FULL`, `SP_DMA_BUSY`, `SP_SEMAPHORE`)
- `0x04100000–0x0410001F`: **DPC Regs** (`DPC_START`, `DPC_END`, `DPC_CURRENT`, `DPC_STATUS`, `DPC_CLOCK`, `DPC_BUFBUSY`, `DPC_PIPEBUSY`, `DPC_TMEM`)
- `0x04300000–0x0430000F`: **MI Regs** (`MI_MODE`, `MI_VERSION`, `MI_INTR`, `MI_INTR_MASK` — bits `0=SP, 1=SI, 2=AI, 3=VI, 4=PI, 5=DP`)
- `0x04400000–0x04400037`: **VI Regs** (`VI_STATUS`, `VI_ORIGIN`, `VI_WIDTH`, `VI_V_INTR`, `VI_CURRENT`, `VI_BURST`, `VI_V_SYNC`, `VI_H_SYNC`, `VI_H_START`, `VI_V_START`, `VI_X_SCALE`, `VI_Y_SCALE`)
- `0x04500000–0x04500017`: **AI Regs** (`AI_DRAM_ADDR`, `AI_LEN`, `AI_CONTROL`, `AI_STATUS`, `AI_DACRATE`, `AI_BITRATE`)
- `0x04600000–0x04600033`: **PI Regs** (`PI_DRAM_ADDR`, `PI_CART_ADDR`, `PI_RD_LEN`, `PI_WR_LEN`, `PI_STATUS`, dominios BSD 1/2)
- `0x04700000–0x0470001F`: **RI Regs** · `0x04800000–0x0480001B`: **SI Regs** (`SI_DRAM_ADDR`, `SI_PIF_ADDR_RD64B`, `SI_PIF_ADDR_WR64B`, `SI_STATUS`)
- `0x08000000–0x0803FFFF`: Cart Domain 2 (**SRAM 32 KiB** / **FlashRAM 128 KiB**)
- `0x10000000–0x1FBFFFFF`: Cart Domain 1 (**Cartridge ROM**, hasta 64 MiB)
- `0x1FC00000–0x1FC007FF`: **PIF ROM** (`0x000..0x7BF`) + **PIF RAM** (`0x7C0..0x7FF`, 64 bytes)

### 2.5 Resultados de la Auditoría Empírica sobre 296 ROMs Comerciales
Para evitar decisiones "en papel", se ejecutó un prototipo de análisis solo-lectura sobre un conjunto de **296 ROMs comerciales de N64** (4 MiB a 64 MiB) con análisis profundo MIPS III sobre 19 títulos insignia (*Super Mario 64*, *Mario Kart 64*, *Star Fox 64*, *Zelda OoT*, *Paper Mario*, *Banjo-Kazooie*, *Banjo-Tooie*, *GoldenEye 007*, *Perfect Dark*, *Conker's BFD*, *F-Zero X*, *Super Smash Bros.*, *DK64*, *RE2*, *Rogue Squadron*, *Yoshi's Story*, *DOOM 64*, *Mischief Makers*, *Kirby 64*). Hallazgos críticos que moldearon v2.0:

1. **Extensiones engañosas (100% de `.n64` mal etiquetados):** de 296 archivos (`253 .z64`, `32 .n64`, `11 .v64`), el formato binario real fue **`287` Big-Endian (`.z64`), `9` Byte-Swapped (`.v64`), `0` Little-Endian**. La detección por magic en `0x00..0x03` es obligatoria.
2. **Cobertura CIC = 100.0% (296/296):** `6102/7101` = 271 (91.6%), `6103/7103` = 13 (4.4%), `6105/7105` = 8 (2.7%), `6106/7106` = 3 (1.0%), `6101` = 1 (0.3%), desconocidos = **0**.
3. **Trampa del stub CRT0 de `makerom` (18/19 títulos):** un desensamblado recursivo ingenuo desde `effective_entry_pc` se detiene tras **13–16 instrucciones** en prácticamente todo juego `libultra`, porque el stub inicial limpia BSS y salta a `bootproc` con **`LUI $t2, hi; ADDIU/ORI $t2, lo; JR $t2`**. La auditoría inicial estimó que al añadir propagación de constantes `LUI+ADDIU/ORI → JR` el alcance subía de 14 a **22,664–135,289 instrucciones** en el primer pase; **nota de recalibración (2026-12-03, `.orchestrator/research/n64-stage1-validation.md`):** una validación independiente en solo lectura sobre las 296 ROMs confirmó que la propagación CRT0 es obligatoria y mejora **192/296 ROMs** (mediana **15.0 → 839.5** instrucciones, p90 **1,079**, máx. **14,885** en el segmento boot de 1 MiB), pero **no reprodujo** el rango **22,664–135,289** en un primer pase simplificado sin recuperación completa de jump tables ni semillas adicionales (punteros a función / prólogos validados). Por tanto, `839.5` mediana / `14,885` máx. debe usarse como línea base realista de descenso CRT0 puro hasta completar el resto de Stage 1.
4. **Trampa de sangrado hacia datos comprimidos (*OoT*, *Banjo-Tooie*, *Perfect Dark*, *RE2*):** en juegos cuyo segmento boot solo tiene 15–53 KiB descomprimidos seguidos de datos Yaz0/RareZip en el primer 1 MiB, un escaneo permisivo de prólogos o saltos decodifica >200,000 palabras basura. La métrica empírica de palabras VR4300i estrictamente legales por bloque de 64 KiB separa limpiamente ambos mundos: **`.text` real = 100.0% legal**, **datos comprimidos = 75.1%–81.8% legal** (puerta de legalidad obligatoria en §3.2).
5. **Confirmación de *false sharing* `.text`/`.data` en páginas de 4 KiB:** en prácticamente todos los títulos medidos, el último byte de `.text` cae en medio de una página de 4 KiB (`0x0CC`, `0x3E8`, `0x560`, `0x9B8`, `0xBFC`, `0xE5C`, `0xFD8`), compartiendo página con `.rodata`/`.data`. Esto **descarta el dirty-tracking a 4 KiB** y exige **líneas de 32 bytes + hash exacto de cuerpo de función** (§4.2).
6. **Uso universal de MIPS III 64-bit, FPU, TLB y `CACHE`:** 100% de los juegos (incluso *Super Mario 64*) ejecutan `SD`/`LD` de 64 bits (mínimo ~70 veces en `exceptasm`), miles de instrucciones FPU (`16k–41k`), `Branch-Likely` (`5–5,055`), `TLBP/TLBR/TLBWI`, `CACHE I-inval` y `ERET`.
7. **Distribución real de microcódigos RSP (296 ROMs):** **261/296 (88.2%)** exponen cadenas RSP sin comprimir directamente en ROM (`F3DEX2`: 146, `F3DEX`: 95, `L3DEX`: 60, `Fast3D`: 30, `S2DEX`: 28); de los 35 restantes (11.8%), la mayoría (*OoT*, *Banjo*, *GoldenEye*, *Perfect Dark*, *DK64*) también usa `F3DEX`/`F3DEX2`/`F3DZEX` una vez descomprimido en RDRAM. **Tier 1 HLE cubre ~95% del catálogo real.**

---

## 3. Stage 1: Descubrimiento de Funciones y CFG Sin Símbolos (`.z64` Crudo)

### 3.1 Semillas Primarias y Propagación CRT0
1. **`effective_entry_pc`** (ajustado por CIC según §2.2).
2. **Propagación obligatoria intra-bloque `LUI + ADDIU/ORI → JR / JALR`:** resuelve inmediatamente el salto del stub `makerom` (`crt0 → bootproc`), trampolines de excepciones (`LUI $k0, hi; ADDIU $k0, lo; JR $k0`) y llamadas con dirección constante.
3. **Semillas de punteros a función en `.text`:** durante el desensamblado, cualquier par `LUI $r, hi` + `ADDIU/ORI $r, $r, lo` cuyo valor apunte a una dirección con prólogo MIPS válido dentro del rango `.text` (ej. 3er argumento de `osCreateThread`, tablas de callbacks) se siembra automáticamente.
4. **Destinos de `JAL` / `BAL` (`BGEZAL $zero, off`)** dentro del rango válido del boot segment.

### 3.2 Puerta Estricta de Legalidad VR4300i (Anti-Data-Bleed)
Antes de aceptar cualquier bloque básico candidato (ya sea por descenso recursivo o por escaneo de prólogos), el desensamblador valida **todas sus palabras hasta el terminador + delay slot** con un validador estricto de opcodes VR4300i:
- Rechaza opcodes principales reservados (`0x12`, `0x13` COP2/COP3, `0x1C–0x1F`, `0x32`, `0x33`, `0x36`, `0x3A`, `0x3B`, `0x3E`).
- Rechaza `SPECIAL` functs reservados, `REGIMM` `rt` reservados, `COP0` `MFC0`/`MTC0` con bits `10..0 != 0`, `COP1` formatos no válidos (`fmt` fuera de `{S=16, D=17, W=20, L=21}`).
- Rechaza bloques sin terminador que superen 1,024 instrucciones o que salten fuera de `[boot_va_start, boot_va_end)`.
- **Efecto medido:** bloquea en el 1er bloque cualquier intento de entrar en datos comprimidos (`Yaz0`/`Yay0`/`MIO0`/`RareZip`) o tablas binarias, manteniendo 0% de código basura en el emisor C99.

### 3.3 Escaneo de Prólogos MIPS y Detección de Tablas de Salto (IDO + GCC O2 + SN64)
- **Prólogos no-hoja:** `ADDIU $sp, $sp, -N` (`N` múltiplo de 8, `8 <= N <= 0x2000`) seguido en 1..8 instrucciones por `SW/SD $ra, off($sp)` con `0 <= off < N`, validado por la puerta de legalidad §3.2.
- **Tablas de salto (`JR $reg`, `reg != $ra`):** la auditoría sobre *Super Mario 64* (118/119 = 99.2%), *Star Fox 64* (129/131 = 98.5%), *Yoshi's Story* (66/66 = 100%), *DOOM 64* (34/34 = 100%) y *Paper Mario* (GCC O2) reveló los dos patrones reales que el analizador debe soportar:

| Compilador | Patrón real observado en ROMs | Ventana de búsqueda hacia atrás |
| :--- | :--- | :--- |
| **SGI IDO 5.3 / 7.1** | `SLTIU $at, $idx, N` → `BEQZ $at, def` → `SLL $t0, $idx, 2` → `LUI $t1, hi(tbl)` → `ADDU $t1, $t1, $t0` → `LW $t2, lo(tbl)($t1)` → `JR $t2` | 12–16 instrucciones (en el mismo bloque o bloque predecesor inmediato) |
| **GCC MIPS `-O2` (*Paper Mario*, *Kirby 64*, *Smash*)** | `SLTIU $v0, $idx, N` ocurre **antes** de guardar registros `SW $ra/$s0..$s2` (hasta **24 instrucciones antes**); luego `BEQZ $v0, def` + `SLL $v0, $idx, 2` en delay slot → `LUI $at, hi(tbl)` → `ADDU $at, $at, $v0` → `LW $v0, lo(tbl)($at)` (con `lo` **con signo**!) → `JR $v0` | **Hasta 28 instrucciones** hacia atrás atravesando el borde del bloque predecesor del `BEQZ` |
| **Fallback universal** | Cualquier `JR $reg` no demostrable estáticamente (vtables, punteros de estado, tablas dinámicas) | Emite `n64_runtime_dispatch(cpu, (uint32_t)cpu->gpr[reg])` (100% seguro, nunca crashea) |

---

## 4. Stage 2: Overlays DMA, Código Comprimido y Overlays Relocados en Heap

La auditoría empírica (§2.5) confirmó que existen **tres clases reales de código dinámico en N64**:
1. **Núcleo comprimido en boot** (*Zelda OoT* 24 KiB boot + Yaz0, *Banjo-Kazooie* 19 KiB + RareZip, *Banjo-Tooie* 15.5 KiB, *DK64* 53 KiB): se descomprime una sola vez a direcciones fijas de RDRAM y no vuelve a cambiar.
2. **Overlays de dirección fija** (*Star Fox 64* niveles, *Paper Mario* mapas/batallas, *Zelda* escenas/kaleido): distintos módulos comparten una dirección virtual `vaddr` fija en distintos momentos.
3. **Overlays relocados dinámicamente en heap** (*Zelda OoT/MM* ~500 actores asignados vía `ZeldaArena_Malloc`): el mismo actor se carga en **direcciones `vaddr` variables** según la fragmentación del heap y el juego parchea in-place sus instrucciones `J`/`JAL`/`LUI`/`ADDIU`!

### 4.1 Señales de Hardware y Tracking a Granularidad de 32 Bytes (Sin *False Sharing*)
En lugar de rastrear páginas enteras de 4 KiB (que sufrirían invalidaciones espurias cuando `.text` y `.data` comparten página, confirmado empíricamente en §2.5), el runtime usa la **granularidad nativa de la I-Cache del VR4300i: líneas de 32 bytes**:

- **Mapa de bits de líneas ejecutables (`exec_line_bitmap`):** para 8 MiB de RDRAM = $262{,}144$ líneas de 32 bytes = **32 KiB** (cabe en L1/L2!).
- **Contador de versión por bloque de 4 KiB (`page_code_gen[2048]`):** solo se incrementa cuando **una línea marcada en `exec_line_bitmap`** recibe:
  1. Una escritura de **PI DMA** (`PI_WR_LEN_REG` / `PI_RD_LEN_REG`),
  2. Una escritura de CPU a una línea ya marcada como ejecutable (código automodificable o descompresión sobre zona previa), o
  3. Una instrucción **`CACHE` de invalidación de I-Cache**: `Index_Invalidate_I` (`op = 0x00`) o `Hit_Invalidate_I` (`op = 0x10`, línea de 32 bytes en `paddr & ~0x1F`).
- **Resultado:** las escrituras a variables globales en `.data` dentro de la misma página de 4 KiB que `.text` tocan líneas con `exec_line_bitmap == 0` → **cero invalidaciones falsas, cero overhead por frame**.

### 4.2 Identidad Exacta por Cuerpo de Función + Soporte de Overlays Relocados en Heap

#### A) Código a dirección fija (Clases 1 y 2 — ~90% de todo el código dinámico)
Cada función recompilada de un segmento dinámico se identifica por su dirección virtual y el **XXH64 exacto de sus propios bytes `[func_start, func_end)`** (soportando sin problemas funciones que cruzan fronteras de página de 4 KiB):

```c
typedef struct N64FuncKey {
    uint32_t vaddr;       /* Dirección virtual 32-bit de entrada */
    uint32_t byte_len;    /* Tamaño exacto del cuerpo de la función (múltiplo de 4) */
    uint64_t body_hash;   /* XXH64(RDRAM[vaddr .. vaddr + byte_len]) */
} N64FuncKey;
```
El despacho mantiene una caché por dirección (`vaddr → cached_entry + expected_gen`): mientras las líneas `[vaddr, vaddr + byte_len)` no se invaliden (`page_code_gen` intacto), el hit cuesta **1 comparación de entero sin recalcular el hash**.

#### B) Overlays relocados dinámicamente en heap (Clase 3 — Actores *Zelda OoT / MM*)
Cuando el runtime detecta que un bloque en RDRAM acaba de recibir `CACHE Hit_Invalidate_I` sobre una dirección no fija y contiene instrucciones que referencian su propio rango `[ovl_base, ovl_base + ovl_size)`:
1. **Nivel rápido en tiempo real (Sesión 1 — Cero pausas):** un **caché liviano de bloques decodificados (*threaded-code / pre-decoded IR cache*)** en memoria ejecuta funciones efímeras del heap **5–10× más rápido que el intérprete puro**, sin disparar compilación C99 por cada desplazamiento del heap.
2. **Promoción AOT independiente de dirección (Sesión 2+ — Hash Normalizado por Relocación):**
   - Para módulos con `hit_count >= 50` que aparezcan en ≥2 direcciones base distintas con la misma huella estructural, el capturador calcula un **`reloc_norm_hash`**: enmascara los 26 bits de destino de `J`/`JAL` que caigan dentro de `[ovl_base, ovl_base + ovl_size)` y los pares `LUI`/`ADDIU` intra-overlay, guardando los deltas relativos `offset = target - ovl_base`.
   - `n64recomp` emite la función C99 **una sola vez** con firma paramétrica `void func_ovl_hXXXX(N64CpuState* cpu, uint32_t ovl_base)` donde cada destino interno se calcula como `ovl_base + rel_off`. Así, el actor *Stalfos* o *Cofre* se compila **1 sola vez** y corre 100% nativo sin importar en qué dirección del heap lo aloje `ZeldaArena_Malloc`!
3. **Protección contra código automodificable (SMC):** si una línea de 32 bytes se invalida más de 16 veces en 1 segundo, se marca `volatile_interp_only` y no se envía a `overlay_cache.bin`.

### 4.3 Formato Binario de `overlay_cache.bin` y Presupuesto de Studio
Ubicado localmente en `build/studio_cache/<rom_sha1>/overlay_cache.bin` (gitignored, derivado estrictamente de la ROM del usuario):

```c
/* Cabecera de overlay_cache.bin (little-endian en disco) */
typedef struct OvlcHeader {
    char     magic[4];         /* "OVLC" */
    uint32_t version;          /* 1 */
    uint8_t  rom_sha1[20];     /* Vinculado estrictamente a la ROM del usuario */
    uint32_t record_count;
} OvlcHeader;

/* Registro por segmento/función capturado durante ejecución */
typedef struct OvlcRecord {
    uint32_t vaddr;            /* Dirección virtual observada */
    uint32_t byte_len;         /* Longitud exacta en bytes (múltiplo de 4) */
    uint64_t body_hash;        /* XXH64 exacto del bloque */
    uint64_t reloc_norm_hash;  /* XXH64 normalizado (0 si es dirección fija) */
    uint32_t flags;            /* bit0=relocatable, bit1=promoted_to_c99, bit2=volatile */
    uint32_t hit_count;        /* Llamadas observadas */
    uint64_t exec_cycles;      /* Ciclos ejecutados en intérprete */
    uint32_t entry_count;      /* Puntos de entrada/destinos indirectos descubiertos dentro del bloque */
    /* Seguido de: uint32_t entry_offsets[entry_count] + uint8_t raw_code[byte_len] */
} OvlcRecord;
```

**Política de presupuesto en DragonRecomp Studio (evita explosión de compilación):**
- **Umbral de promoción a C99:** solo se promueven registros con `hit_count >= 50` **o** `exec_cycles >= 100,000` (descarta código de inicialización ejecutado 1 vez que corre instantáneo en intérprete).
- **Compilación incremental por hash:** cada overlay o lote de 150 funciones se emite en su propio `ovl_<hash16>.c`; Studio conserva los `.o` previos y solo compila los `.c` nuevos con `-O1` (tiempo típico de re-optimización tras sesión: **1–3 segundos**).
- **Tope configurable:** máximo 2,000 funciones nuevas por pasada de auto-optimización (aviso no intrusivo en Studio).

---

## 5. Stage 3: Lifter VR4300i (MIPS III) y Contrato Compartido `common/mips`

En el [ROADMAP.md](ROADMAP.md), DragonRecomp construirá tres consolas MIPS: **PSP (Fase 2.3)**, **PS1 (Fase 3.1)** y **N64 (Fase 3.2)**. Diseñar `common/mips/` desde Fase 2.3 con soporte para los requisitos de N64 evita refactorizaciones posteriores.

### 5.1 Contrato Obligatorio de `common/mips/` (Desde Fase 2.3 PSP)
Para que `psprecomp`, `psxrecomp` y `n64recomp` compartan >75% del frontend/emitter sin reescrituras, `common/mips/` debe exponerse con estas **5 invariantes desde el día 1**:
1. **`MipsProfile` parametrizable:** `gpr_bits` (`32` o `64`), `big_endian` (`false` PS1/PSP, `true` N64), `has_load_delay` (`true` solo PS1), `has_branch_likely` (`true` PSP/N64), `fpu_mode` (`NONE` PS1, `F32_ONLY` PSP, `F64_FR_SWITCHABLE` N64).
2. **Decodificador estructurado (`MipsInsn`) + validador estricto de legalidad por perfil** (la misma puerta anti-data-bleed de §3.2).
3. **Analizador compartido de CFG, Delay Slots y Jump Tables:**
   - Captura automática de condición y dirección destino antes de emitir el delay slot.
   - Emisión condicional de delay slots en instrucciones *Branch-Likely* (`BEQL`/`BNEL`/`BC1TL`...).
   - Detector de tablas de salto IDO + GCC `-O2` (ventana de 28 instrucciones) + propagador `LUI + ADDIU/ORI → JR/JALR`.
4. **Tabla de hooks de bus desacoplada (`MipsEmitHooks`):** callbacks para emitir lecturas/escrituras de memoria, `SYSCALL`, `BREAK`, `CACHE`, `COP0`/`COP2` y chequeo de `next_event`, permitiendo a cada consola inyectar su LUT de memoria y manejo de excepciones.
5. **Soporte nativo de modo `--verify` lock-step** comparando `gpr[]`, `hi/lo`, `fpr[]` y `pc` entre código C99 e intérprete.

### 5.2 Estructura `N64CpuState` (C99 Puro, Cero Asignaciones en Hot Paths)
```c
typedef struct N64CpuState {
    uint64_t gpr[32];         /* gpr[0] == 0; resultados 32-bit SIEMPRE sign-extended a 64-bit */
    uint64_t hi, lo;
    uint32_t pc;              /* PC virtual 32-bit */
    uint32_t next_pc;         /* Usado por el intérprete para delay slots */

    /* CP1 FPU: 32 registros de 64 bits (soporta CP0.Status.FR == 0 y FR == 1) */
    union {
        uint64_t u64[32];
        double   f64[32];
        uint32_t u32[64];
        float    f32[64];
    } fpr;
    uint32_t fcr0, fcr31;     /* FCSR: rounding mode [1:0], condition bit 23, FS bit 24 */

    /* CP0 System Control */
    uint64_t cp0[32];         /* Index(0), Random(1), EntryLo0(2), EntryLo1(3), Context(4),
                                 PageMask(5), Wired(6), BadVAddr(8), Count(9), EntryHi(10),
                                 Compare(11), Status(12), Cause(13), EPC(14), PRId(15),
                                 Config(16), LLAddr(17), WatchLo/Hi(18-19), XContext(20), ErrorEPC(30) */
    uint8_t  ll_bit;          /* Reserva atómica LL/SC, LLD/SCD */
    uint8_t  in_delay_slot;   /* Para Cause.BD en excepciones precisas */
    uint8_t  halted;
    uint8_t  reserved;

    uint64_t cycles;          /* Ciclos VR4300i a 93.75 MHz */
    uint64_t next_event;      /* Próximo evento hardware (VI/AI/SP/DP/PI/SI/Compare) */
    void    *bus;             /* Puntero opaco a N64Bus (C++20) */
} N64CpuState;
```

### 5.3 Semántica Crítica VR4300i (Endianness, TLB CP0, FPU y Excepciones)
1. **RDRAM Big-Endian Nativo + `MOVBE`/`bswap`:** almacenar RDRAM exactamente en orden big-endian elimina el truco `addr ^ 3` de los emuladores clásicos, haciendo que `LB`/`SB`, `LWL`/`LWR`/`SWL`/`SWR`, PI DMA, RSP DMA, RDP TMEM y el capturador de overlays trabajen sobre buffers contiguos exactos.
2. **Extensión de signo 32→64 obligatoria:** toda operación de 32 bits (`ADDU`, `ADDIU`, `SLL`, `SRL`, `SRA`, `LW`, `MULT`...) escribe `(uint64_t)(int64_t)(int32_t)res`.
3. **TLB de 32 Entradas + Contrato Exacto de Excepción TLB:**
   - LUT de 2 niveles (`L1[1024] → L2[1024]`, páginas de 4 KiB) para traducción en 2 instrucciones sin virtual dispatch; `TLBWI`/`TLBWR` actualizan solo los rangos mapeados (`PageMask`: 4 KiB hasta 16 MiB, respetando `G`, `ASID`, `V`, `D`).
   - `CP0.Random` (`$1`) cuenta hacia atrás en `[Wired..31]` a cada paso (o `31 - ((cycles + wired_bias) % (32 - Wired))`), garantizando nunca sobrescribir entradas fijadas por `Wired` (`$6`).
   - **Obligatorio en TLB Miss / Invalid / Mod** (crítico para los manejadores de *GoldenEye*, *Perfect Dark*, *Conker*, *RE2*): el hardware del runtime DEBE rellenar automáticamente:
     - `CP0.BadVAddr` (`$8`) = dirección virtual que falló.
     - `CP0.EntryHi.VPN2` (`$10`, bits `31:13`) = `bad_vaddr & ~0x1FFF` (conservando `ASID` bits `7:0`).
     - `CP0.Context.BadVPN2` (`$4`, bits `22:4`) = `(bad_vaddr >> 13) << 4` (conservando `PTEBase` bits `31:23`).
     - `CP0.XContext` (`$20`) actualizado equivalentemente en modo 64-bit.
     - Vector de salto: **`0x80000000`** si es TLB Refill con `Status.EXL == 0`; **`0x80000180`** si es TLB Invalid/Mod o `EXL == 1`.
4. **FPU (CP1):** soporte completo de `CP0.Status.FR` (`0` vs `1`), modos de redondeo `FCSR[1:0]`, flush-to-zero `FCSR.FS` y saturación `CVT.W.*` ante NaN/overflow.

### 5.4 Ejecución Segura de `__osDispatchThread` y Excepciones Sin Parchear `libultra`
`libultra` es un microkernel preemptivo donde las interrupciones (`VI`, `SP`, `DP`, `AI`, `PI`, `SI`, `Compare`) entran a `0x80000180`, guardan el `OSThread` actual en RDRAM y saltan a `__osDispatchThread`, que carga el contexto de **otro hilo** y ejecuta `ERET`.

Para evitar desbordar la pila nativa de C (sin `longjmp`, sin corrutinas OS, sin parchear `libultra`):
- **Llamada directa (`JAL`):**
  ```c
  cpu->gpr[31] = 0x800A1208ULL;
  func_800A3400(cpu);
  if (unlikely(cpu->pc != 0x800A1208U)) return; /* Desenrolla al trampolín en IRQ/ERET/switch */
  ```
- **Retorno (`JR $ra`):** guarda `_ret = (uint32_t)cpu->gpr[31]`, ejecuta delay slot, `cpu->pc = _ret; return;`.
- **Trampolín raíz (`n64_runtime_run`):** sincroniza `next_event` (si salta excepción fija `cpu->pc = 0x80000180` o `0x80000000`) y despacha `cpu->pc`.
- **Invariante de registros:** antes de cualquier punto potencialmente interrumpible (`runtime_poll`, MMIO, `SYSCALL`, `BREAK`, `TLB` miss), todo estado vivo está volcado en `cpu->gpr[]`/`cpu->fpr[]`, nunca en temporales C vivos a través de la frontera.

---

## 6. Stage 4: Subsistema RSP + RDP Dual-Tier y Contrato `common/gpu3d`

### 6.1 Protocolo Obligatorio SP Yield (`SP_STATUS_REG` `0x04040010`)
Uno de los deadlocks más frecuentes en emuladores/recompiladores de N64 ocurre cuando `libultra` (`osScMain`) intenta pausar una tarea gráfica `M_GFXTASK` para procesar una tarea de audio `M_AUDTASK` antes de que se vacíe la FIFO del AI:

| Bit | Lectura (`SP_STATUS_REG`) | Escritura (`SP_STATUS_REG`) | Uso en protocolo Yield (`osSpTaskYield`) |
| :---: | :--- | :--- | :--- |
| `0` | `HALT` | `CLR_HALT` (`0x0001`) | `CLR_HALT` inicia tarea RSP |
| `1` | `BROKE` | `SET_HALT` (`0x0002`) | `BROKE` indica que el microcódigo ejecutó `BREAK` |
| `2` | `DMA_BUSY` | `CLR_BROKE` (`0x0004`) | — |
| `3..4` | `DMA_FULL`, `IO_FULL` | `CLR_INTR` (`0x0008`), `SET_INTR` (`0x0010`) | Interrupción `MI_INTR_SP` |
| `6` | `INTR_ON_BREAK` | `CLR/SET_INTR_BREAK` (`0x0080`/`0x0100`) | Genera `MI_INTR_SP` cuando RSP hace `BREAK` |
| **`7`** | **`SIG0`** (`SP_STATUS_YIELD`) | `CLR_SIG0` (`0x0200`) / **`SET_SIG0` (`0x0400`)** | **CPU → RSP:** `osSpTaskYield()` activa `SIG0` pidiendo pausa |
| **`8`** | **`SIG1`** (`SP_STATUS_YIELDED`) | `CLR_SIG1` (`0x0800`) / **`SET_SIG1` (`0x1000`)** | **RSP → CPU:** microcódigo confirma yield activando `SIG1`, guarda estado en `yield_data_ptr`, y hace `BREAK` |
| **`9`** | **`SIG2`** (`SP_STATUS_TASKDONE`) | `CLR_SIG2` (`0x2000`) / **`SET_SIG2` (`0x4000`)** | **RSP → CPU:** microcódigo terminó completamente sin yield |

**Regla para Tier 1 (HLE):** si `osSpTaskYield()` activa `SIG0` mientras una tarea HLE tiene su finalización programada en `next_event`, el runtime puede completar limpiamente la tarea fijando `HALT | BROKE | SIG2` + `MI_INTR_SP` (entonces `osSpTaskYielded()` retorna `0` = *"terminó antes del yield"*, caso oficial documentado en `libultra`) **o** responder con `SIG1` si se soporta reanudación parcial. En **Tier 2 (LLE)**, el microcódigo real lee `SIG0` y ejecuta el yield de forma 100% auténtica.

### 6.2 Despacho Dual-Tier por Huella de `OSTask` (DMEM `0x0FC0–0x0FFF`)
Al recibirse `CLR_HALT` en `SP_STATUS_REG`:
1. Se inspecciona `OSTask` (64 bytes en `DMEM[0xFC0..0xFFF]`: `type`, `flags`, `ucode`, `ucode_data`, `data_ptr`, `output_buff`, `yield_data_ptr`).
2. Se calcula el **XXH64 de `ucode` / `IMEM`** (y cadena embebida en `ucode_data`).
3. **Despacho automático por tarea** (incluso **mixto dentro del mismo juego**, p. ej. *Conker's BFD*: video F3DEX2 por Tier 1 HLE + audio MP3 custom por Tier 2 RSP LLE!):
   - **Tier 1 (HLE rápido, ~95% del catálogo):**
     - **Video GBI:** `Fast3D`, `F3DEX`/`F3DLX`/`F3DLP`, `F3DEX2`/`F3DZEX`, `L3DEX`/`L3DEX2`, `S2DEX`/`S2DEX2`.
     - **Color Combiner de 2 ciclos** `(A - B) * C + D` compilado a caché de pipelines SPIR-V / SDL3_GPU (clave = `{combine_hi, combine_lo, othermode_hi, othermode_lo}`).
     - **TMEM de 4 KiB** fiel a todos los formatos N64 (`RGBA16/32`, `CI4/8` + TLUT, `IA4/8/16`, `I4/8`, `YUV16`) + **filtrado bilineal de 3 puntos** en fragment shader.
     - **Framebuffer Copy/Readback:** rastrea `G_SETCIMG` vs `G_SETTIMG` para efectos *render-to-texture* (*OoT* pausa, *MK64* Jumbotron, *Paper Mario* transiciones) y readback bajo demanda cuando la CPU accede a páginas del framebuffer activo.
     - **Audio HLE:** `ABI1` (*SM64*, *MK64*), `ABI2` (*OoT*, *MM*, *Banjo*), `ABI3` (*DK64*), `NAudio` (*Star Fox 64*, *F-Zero X*) + `M_NJPEGTASK`.
     - **Sincronización DP:** emite `MI_INTR_DP` al procesar `G_RDPFULLSYNC` y actualiza `DPC_CURRENT = DPC_END`.
   - **Tier 2 (LLE completo, ~100% del catálogo):**
     - **RSP LLE:** intérprete scalar + VU SIMD 128-bit (`V0..V31`, acumulador `VACC` 48-bit) acelerado con SSE4.1/AVX2/NEON (~2,000 líneas C++20; 4 KiB IMEM + 4 KiB DMEM) + micro-caché de bloques básicos por hash de IMEM.
     - **RDP LLE:** rasterizador por tiles en **Compute Shaders (arquitectura tipo *paraLLEl-RDP*)** respetando los 2 bits ocultos de RDRAM (9 bits/byte para cobertura AA y Z-buffer comprimido de 18 bits), más un backend RDP LLE por software como referencia de tests unitarios.

### 6.3 Contrato Obligatorio de `common/gpu3d/` (Desde Fase 2.2 NDS)
Dado que `common/gpu3d` se implementará primero para **Nintendo DS (Fase 2.2)** y se reutilizará en **PSP (Fase 2.3)**, **PS1 (Fase 3.1)** y **N64 (Fase 3.2)**, debe construirse sobre **SDL3_GPU** (con Vulkan/D3D12/Metal debajo) garantizando estas **5 capacidades desde Fase 2.2**:
1. **Pipelines gráficos + Compute Pipelines + Storage Buffers (`SSBO`)** (indispensables para RDP LLE compute y post-procesado VI en N64, además de efectos de framebuffer en PSP/PS1).
2. **Render-to-Texture de baja latencia + Readback asíncrono/síncrono a CPU** (para copy-framebuffers y lecturas CPU del Z-buffer/color-buffer).
3. **Caché de pipelines por clave de estado de shader** (para combiners dinámicos de N64 y blends de PSP/NDS sin stutter).
4. **Caché de texturas indexado por `(guest_addr, format, palette_hash, pixel_hash)`** con invalidación rápida cuando el bus escribe en el rango de textura.
5. **Interfaz limpia `IGpu3DBackend`** desacoplada de la consola, con paso final de composición VI/LCD/CRT (aspect ratio 4:3/16:9, scanlines `F9`, fullscreen `F11`, upscale 1x–4x).

---

## 7. Periféricos, Guardado, VI, AI, SI y PIF CIC-6105

### 7.1 Video Interface (VI)
- En Tier 1 (HLE): presenta la salida escalada de `common/gpu3d` respetando `VI_ORIGIN`, `VI_WIDTH`, `VI_H_START`/`VI_V_START`, y compone automáticamente escrituras directas de CPU a `RDRAM[VI_ORIGIN]` (`RGBA5551` 16-bit o `RGBA8888` 32-bit, usadas en pantallas de título 2D, menús de *GoldenEye* y FMVs de *RE2*).
- En Tier 2 (LLE): escanea siempre `RDRAM[VI_ORIGIN]` con filtro VI opcional (AA, dedither, divot, gamma) en shader.

### 7.2 Audio Interface (AI)
- FIFO de 2 slots (`AI_DRAM_ADDR`, `AI_LEN`), tasa exacta $\text{sample\_rate} = \text{VI\_CLOCK} / (\text{AI\_DACRATE} + 1)$, remuestreado continuo a **48,000 Hz estéreo `int16_t`** hacia `SDL_AudioStream` con pacing nanosegundo (`SDL_GetTicksNS` + `SDL_DelayNS`, sin doble-sleep VSync).

### 7.3 Serial Interface (SI), PIF Joybus y Auto-Detección de Guardado (`.sav`)
- **Joybus Canal 0–3 (Mandos):** comandos `0x00`/`0xFF` (info), `0x01` (botones + stick analógico `int8_t X/Y` con mapeo octagonal `±80`), `0x02`/`0x03` (**Controller Pak 32 KiB** `.mpk` + **Rumble Pak** vía `SDL_RumbleGamepad`).
- **Auto-detección de guardado (sin requerir base de datos manual para ROMs nuevas/hacks):**
  1. Consulta rápida en `knowledge/n64.toml` por código de 4 bytes (`0x3B..0x3E`).
  2. Heurística automática en caliente: comando Joybus `0x04`/`0x05` en canal 4 → **EEPROM** (4 Kbit; promueve a 16 Kbit si bloque `>= 0x40`); comandos FlashRAM (`0xE1`/`0xF0`/`0xD2`/`0xA5`/`0xB4`) en `0x08010000` → **FlashRAM 128 KiB**; PI DMA directo a `0x08000000` → **SRAM 32 KiB**.

### 7.4 Protocolo PIF CIC-6105 Challenge-Response (Antipiratería en Caliente)
Confirmado en 8 ROMs del pack auditado (*Zelda OoT*, *Majora's Mask*, *Banjo-Tooie*, *Perfect Dark*, *Conker's BFD*, *DK64*, *Jet Force Gemini*): cuando el juego escribe `0x02` en el byte de control **`PIF_RAM[63]` (`0x1FC007FF`)** mediante `SI_PIF_ADDR_WR64B`, el PIF **no ejecuta Joybus**, sino el algoritmo criptográfico de la familia CIC-6105 sobre el desafío de 15 bytes en **`PIF_RAM[0x30..0x3E]` (`0x1FC007F0..0x1FC007FE`)** (nibbles con las dos LUTs públicas documentadas en `n64brew` / X-Scale), escribe la respuesta de 15 bytes de vuelta en `PIF_RAM[0x30..0x3E]` y limpia el bit `0x02` de `PIF_RAM[63]`.
- Sin esta función (~35 líneas de C++20), *Banjo-Tooie* y *DK64* se congelan o borran el guardado minutos después de iniciar partida.

---

## 8. Save States (`DRST` v2), DragonRecomp Studio y Verificación

### 8.1 Save States (`DRST` v2 con Compresión LZ4)
Un snapshot completo de N64 ocupa ~8.5 MiB sin comprimir:
- `RDRAM` (4 o 8 MiB) + `SP DMEM` (4 KiB) + `SP IMEM` (4 KiB) + `PIF RAM` (64 B)
- `N64CpuState` completo (GPRs, FPRs, CP0, `cycles`, `next_event`) + **32 entradas TLB**
- Estado de periféricos (`MI`, `VI`, `AI` FIFO, `PI`, `RI`, `SI`, `SP`, `DPC`, estado `FlashRAM`/`EEPROM`/`SRAM`)
- **Compresión LZ4 en bloque** (reduce 8.5 MiB → **~1.2–2.2 MiB**, guardado/carga <15 ms en `F5`/`F7`).
- **Invariante obligatoria al hacer `F7` Quick Load:**
  1. Reconstruir la LUT software del TLB desde las 32 entradas restauradas.
  2. Incrementar `page_code_gen[]` en todas las páginas ejecutables (forzando re-validación perezosa de overlays cargados en RDRAM).
  3. Invalidar cachés de texturas/TMEM/framebuffers en `common/gpu3d` y vaciar la cola de `SDL_AudioStream`.

### 8.2 Integración en DragonRecomp Studio y Esquema TOML
```toml
[game]
name     = "Super Mario 64"
platform = "n64"
rom      = "../../../roms/n64/sm64.z64"
sha1     = "..."

[n64]
expansion_pak = false            # auto | true (8 MiB) | false (4 MiB)
save_type     = "auto"           # auto | none | eeprom4k | eeprom16k | sram | flashram
rsp_mode      = "auto"           # auto (HLE + LLE fallback por tarea) | hle | lle
rdp_mode      = "auto"           # auto | hle_gpu3d | lle_compute | lle_sw
overlay_cache = "overlay_cache.bin"

[output]
dir         = "generated"
split_every = 150
```
- **Drag & Drop** de `.z64`/`.v64`/`.n64`, detección por magic + CIC CRC32, tarjeta de controles N64 (Stick analógico + C-Buttons + Z + L/R + Start), panel en Studio mostrando *"Overlays descubiertos / % ejecución nativa"* y botón de optimización incremental.

### 8.3 Estrategia de Verificación (Sin ROMs Comerciales en CI)
- `common_mips_unit_tests`: decodificador estricto MIPS I/III/32R2, puerta de legalidad, delay slots, *branch-likely*, jump tables IDO + GCC `-O2`, 64-bit sign-extension.
- `n64_cpu_unit_tests`: VR4300i completo + suites open-source **n64-systemtest** (CPU, FPU, TLB, `BadVAddr`/`Context`, `CACHE`, MI/PI/SI/AI/VI) y **PeterLemon N64 Tests**.
- `n64_rsp_unit_tests`: 32 instrucciones vectoriales VU SIMD (`VMULF`, `VMACF`, `VADD`, `VRCP`, `VRSQ`, `VSAW`, clamping 48-bit) bit-exact + protocolo SP Yield `SIG0`/`SIG1`/`SIG2` + test unitario del algoritmo CIC-6105.
- `n64_recomp_diff_tests`: modo `--verify` lock-step (C99 vs. intérprete) en programas sintéticos con `PI DMA` + `CACHE Hit_Invalidate_I`, overlays a dirección fija, overlays relocados en heap y cambio de contexto vía `ERET`.

---

## 9. Matriz Realista de Compatibilidad Esperada

| Juego | Tipo de Código / Overlays | TLB | RSP uCode | CIC / Guardado | Modo Esperado en DragonRecomp |
| :--- | :--- | :---: | :--- | :--- | :--- |
| **Super Mario 64** | Boot 1 MiB estático + MIO0 | Mínimo | Fast3D + ABI1 | 6102 / EEPROM 4K | **Tier 1 (Nativo ~100%)** — 118/119 JTs auto-resueltos en Stage 1. |
| **Mario Kart 64** | Boot 1 MiB + MIO0 | Mínimo | F3DEX + ABI1 | 6102 / EEPROM 4K | **Tier 1 (Nativo ~100%)** — Copy-framebuffer para Jumbotron. |
| **Star Fox 64** | Boot 762 KiB + overlays fijos | Mínimo | F3DEX.NoN + NAudio | 6101 / EEPROM 4K | **Tier 1 (Nativo ~99%)** — 129/131 JTs auto-resueltos + Stage 2 fijo. |
| **Zelda: Ocarina of Time** | Boot 24 KiB + Yaz0 + ~500 overlays heap | Parcial | F3DZEX + ABI2 | **6105** / SRAM 32K | **Tier 1 (Híbrido → >98% Nativo)** — Valida Stage 2 reloc-hash + CIC-6105. |
| **Zelda: Majora's Mask** | Boot pequeño + Yaz0 + ~600 overlays heap | Sí | F3DZEX + ABI2 | **6105** / FlashRAM | **Tier 1** — Requiere Expansion Pak (8 MiB) + copy-framebuffer (Lens/pausa). |
| **Paper Mario** | Boot 1 MiB (GCC `-O2`) + Yay0 + overlays fijos | Sí | F3DEX2 + ABI2 | **6103** / FlashRAM | **Tier 1 (Nativo ~99%)** — Valida ajuste CIC-6103 (`-0x100000`) + JTs GCC `-O2`. |
| **GoldenEye 007** | Boot + RareZip | **Extenso** | F3DEX + ABI2 | 6102 / EEPROM 4K | **Tier 1** — Valida LUT TLB + `BadVAddr`/`Context` + lectura CPU de FB. |
| **Banjo-Kazooie / Tooie** | Boot 15–19 KiB + RareZip | Sí | F3DEX/F3DEX2 + ABI2 | 6103 / **6105** / EEPROM | **Tier 1 (Híbrido → Nativo)** — Valida captura de núcleo descomprimido + CIC-6105. |
| **Conker's Bad Fur Day** | Boot 160 KiB + RareZip | **Extenso** | F3DEX2 + **MP3 custom** | **6105** / EEPROM 16K | **Mixto: Tier 1 Video + Tier 2 Audio (RSP LLE)** por `OSTask` automático. |
| **Resident Evil 2** | Boot + FMV 64 MiB | **Extenso** | F3DEX2 + **custom H.263** | 6102 / SRAM 32K | **Tier 2 (RSP LLE + RDP Compute)** — Cambios dinámicos VI + mezcla CPU/RDP. |
| **Star Wars: Rogue Squadron** | Boot 1 MiB + overlays | Sí | **Factor 5 Custom + MusyX** | 6102 / EEPROM 4K | **Tier 2 (RSP LLE + RDP Compute)** — 100% cubierto sin hacks por juego. |

---

## 10. Plan de Implementación por Hitos (Fase 3.2) y Riesgos

| Hito | Alcance | Criterio de Aceptación |
| :---: | :--- | :--- |
| **N64-1** | Cargador magic-based + HLE-IPL3 (`0x80000300` + CIC 6101–6106), PIF CIC-6105, Bus Big-Endian + LUT TLB (`BadVAddr`/`Context`), intérprete VR4300i, MI/PI/SI/VI/AI/RI | `n64_cpu_unit_tests` y `n64-systemtest` verdes; arranca homebrew `libdragon` y muestra salida por VI. |
| **N64-2** | **Tier 1 HLE Graphics & Audio:** GBI (`Fast3D`/`F3DEX`/`F3DEX2`/`L3DEX`/`S2DEX`) sobre `common/gpu3d`, protocolo SP Yield `SIG0..2`, Audio ABI/NAudio, auto-saves | *Super Mario 64* y *Mario Kart 64* jugables con audio y guardado en modo intérprete. |
| **N64-3** | **Lifter `n64recomp` (Stage 1 + Stage 3):** Extensión 64-bit de `common/mips`, propagación CRT0, puerta de legalidad, JTs IDO + GCC `-O2`, trampolín `__osDispatchThread` | `n64_recomp_diff_tests` (`--verify`) 0 divergencias; *SM64* y *Star Fox 64* corren nativos en el boot segment. |
| **N64-4** | **Overlays Genéricos (Stage 2):** Bitmap I-Cache de 32 bytes, `(vaddr, body_hash)`, `reloc_norm_hash`, `overlay_cache.bin` (`OVLC` v1), bloque rápido para heap y compilación incremental | *Zelda: OoT* y *Banjo-Kazooie* arrancan y juegan en sesión 1, y tras auto-optimización alcanzan >98% nativo en sesión 2. |
| **N64-5** | **Tier 2 LLE Fallback:** Intérprete RSP LLE (SIMD host) + RDP LLE Compute sobre `common/gpu3d` + despacho mixto por huella de `OSTask` | `n64_rsp_unit_tests` verdes; *Conker* audio, *Rogue Squadron* y *RE2* ejecutan sin hacks específicos por título. |
| **N64-6** | **Studio + Save States `DRST` v2:** Drag & drop `.z64`/`.v64`/`.n64`, LZ4 save states, tarjeta de controles N64, panel de progreso de overlays y empaquetador portable | Build sin warnings (`-Wall -Wextra`), CTests 100% verdes, paquetes portables Windows/Linux listos. |

### Riesgos Residuales y Mitigaciones
1. **Tiempo de compilación C99 en juegos con miles de funciones:** mitigado por compilación incremental por unidad `ovl_<hash16>.c`, umbral `hit_count >= 50` y `-O1` por defecto en Studio.
2. **Interacción CPU ↔ Framebuffer en Tier 1:** mitigado rastreando páginas de `G_SETCIMG`/`VI_ORIGIN` para sincronizar GPU↔RDRAM bajo demanda, y promoviendo títulos con abuso extremo a Tier 2 (RDP LLE) vía `knowledge/n64.toml`.
3. **Complejidad del RDP LLE en Compute Shaders:** mitigado detrás de la interfaz desacoplada `common/gpu3d::IRdpBackend`, permitiendo avanzar en paralelo con Tier 1 HLE + LLE software de pruebas antes de cerrar los compute shaders estilo *paraLLEl-RDP*.
4. **Temporización sensible a `CP0.Count` y latencia DMA/RSP:** `Count = cpu->cycles >> 1` determinista y finalización de PI DMA / RSP programada en `next_event` (nunca 0 ciclos cuando el juego espera `DMA_BUSY`/`SP_HALT`).

---

## 11. Conclusión del R&D

El diseño **v2.0** cierra los seis riesgos críticos detectados en la revisión técnica y está respaldado por mediciones reales sobre **296 ROMs comerciales**:
- **Stage 1** evita el bloqueo de 14 instrucciones de `makerom`, bloquea el sangrado en datos comprimidos y resuelve >95% de jump tables IDO/GCC sin ELF.
- **Stage 2** elimina el *false sharing* `.text`/`.data` usando líneas de 32 bytes y cubre tanto overlays fijos como overlays relocados en heap (*OoT*/*MM*).
- **Stage 3 y 4** ejecutan `libultra` real sin parches por juego (incluyendo `__osDispatchThread`, SP Yield `SIG0..2` y CIC-6105) y garantizan ~95% de cobertura rápida en Tier 1 HLE + ~100% con Tier 2 LLE, dejando fijados los contratos exactos que guiarán **`common/gpu3d` (Fase 2.2 NDS)** y **`common/mips` (Fase 2.3 PSP / 3.1 PS1)**.
