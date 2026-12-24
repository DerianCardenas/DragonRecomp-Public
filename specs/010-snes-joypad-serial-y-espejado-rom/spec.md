# Spec 010: Lectura Serie de Mandos tras Auto-Joypad y Espejado de ROM No Potencia de Dos (SNES)

> **Estado:** COMPLETADA (2026-12-24 en `feats-and-fixes-2026`).
> **Tipo:** bug
> **Prioridad:** P1 (rompe el input en juego de un título comercial verificado)
> **Riesgo:** R1 — runtime de emulación; no toca autenticación, permisos, identidad,
> datos personales, aislamiento ni dinero.
> **Origen:** reporte del usuario (2026-12-24) sobre
> *Super Mario All-Stars + Super Mario World (USA)*: el ROM arranca, los menús
> responden, pero al entrar a cualquiera de los juegos del compendio las teclas
> dejan de funcionar. Depuración con la metodología `bp-debug` (6 fases).
> **Alcance:** `snes/runtime/src/bus.cpp`, `snes/runtime/src/cartridge.cpp`,
> `snes/runtime/tests/snes_cpu_unit_tests.cpp`.
> **Specs relacionadas:** ninguna spec previa define la conducta de `$4016`/`$4017`
> tras la lectura automática de mandos ni el espejado de cartuchos cuyo tamaño no
> es potencia de dos: es un **hueco de spec**, no una regresión.

---

## 1. Resumen Ejecutivo y Problema

Dos defectos independientes del runtime SNES, ambos encontrados al depurar el
mismo cartucho.

### 1.1 El input muere al entrar a un juego del compendio (causa del reporte)

La lectura automática de mandos (`NMITIMEN` `$4200` bit 0) rellena `$4218`–`$421B`
pero **no toca los registros de desplazamiento serie** que sirven a `$4016`/`$4017`.
En hardware real esa lectura automática engancha ambos mandos y les saca los 16
bits de botones; a partir del bit 17 un mando estándar sigue metiendo **1s**, y eso
es lo que ve una lectura manual posterior. En `Bus` los registros
`joy1_shift_`/`joy2_shift_` solo se recargan al **escribir** `$4016`, así que una
lectura manual después de la automática devolvía **0**.

*Super Mario All-Stars* usa exactamente ese valor para averiguar en qué puerto
está cada jugador, en `$00:86F9`:

```asm
$00:86F9  LDA $4016 : AND #$01 : EOR #$01 : ASL : STA $701FF4   ; índice del jugador 1
$00:8705  LDA $4017 : AND #$01 :            ASL : STA $701FF6   ; índice del jugador 2
```

Con 0 en ambas lecturas queda `$701FF4 = 2` y `$701FF6 = 0`. La rutina de input
`$05:C800` hace después `LDA $701FF4 → TAX → LDA $4218,X`, de modo que **el jugador 1
lee `$421A` (mando 2, siempre vacío) y el jugador 2 lee `$4218`**. Los menús siguen
respondiendo porque leen `$4218` directo, sin pasar por el índice; el juego en sí no,
porque todo su input pasa por `$05:C800`.

### 1.2 Espejado incorrecto de ROMs que no son potencia de dos (latente)

`map_rom_address()` plegaba la dirección lineal con `idx % rom_size`. Para los
cartuchos de chips mixtos cuyo total no es potencia de dos —este lo es: 2 MiB +
512 KiB = 2 621 440 bytes— el decodificador real mapea linealmente el trozo
potencia de dos más grande y **espeja el resto por encima**, no vuelve al offset 0.
Con el módulo, el banco `$50` caía en el offset `0x000000` en vez de `0x200000`.

No se disparó en la reproducción (*All-Stars* no pasa del banco `$49`), pero afecta
a la mitad *Super Mario World* de este mismo cartucho y a cualquier otro título de
tamaño no potencia de dos.

---

## 2. Causa Raíz

1. **`$4016`/`$4017` tras auto-joypad:** la lectura automática no consume los
   registros de desplazamiento serie, así que una lectura manual posterior devuelve
   0 en lugar de 1 y los juegos que sondean los puertos así asignan mal los mandos.
   Presente desde que existe el bus SNES.
2. **Espejado de ROM:** `idx % rom_size` no modela el decodificador de direcciones
   del cartucho cuando `rom_size` no es potencia de dos. Presente desde que existe
   `map_rom_address()`.

---

## 3. Requisitos

### 010-R1 — La lectura serie refleja el estado posterior a la lectura automática

Al terminar la lectura automática de mandos, `$4016` y `$4017` deben devolver 1 en
el bit 0, y una secuencia manual completa (latch alto, latch bajo, 16 lecturas) debe
seguir entregando los botones reales en orden B, Y, Select, Start, Up, Down, Left,
Right, A, X, L, R.

- **CA1:** `test_joypad_serial_state_after_automatic_read` en
  `snes/runtime/tests/snes_cpu_unit_tests.cpp` pasa. Con `NMITIMEN = $81` y tras
  recorrer la scanline 227, `$4016 & 1 == 1` y `$4017 & 1 == 1`.
  **Visto fallar** sin el arreglo (`Assertion '(bus.read(0x00U, 0x4016U) & 0x01U) == 0x01U' failed`).
- **CA2:** el mismo test comprueba que `HVBJOY` `$4212` bit 0 vale 1 durante la
  lectura (scanline 225–226) y 0 al terminar (227).
- **CA3:** el mismo test comprueba que una secuencia manual posterior devuelve
  `B + Right` ($8100) y que la siguiente lectura automática vuelve a dejar el
  registro agotado, con `$4218 = $00` y `$4219 = $81`.
- **CA4 (verificación E2E, requiere ROM):** en
  *Super Mario All-Stars + Super Mario World (USA)*, entrando a Super Mario Bros y
  manteniendo Derecha, Mario camina, la cámara avanza y pierde una vida con el
  Goomba. El índice de puerto pasa de `P1→$421A, P2→$4218` a `P1→$4218, P2→$421A`.

### 010-R2 — Los cartuchos de tamaño no potencia de dos espejan el chip final

`map_rom_address()` debe plegar la dirección como el decodificador del cartucho en
los tres modos (LoROM, HiROM, ExHiROM): el mayor bloque potencia de dos mapea
linealmente y el resto se espeja por encima.

- **CA1:** `test_non_power_of_two_rom_mirroring` en
  `snes/runtime/tests/snes_cpu_unit_tests.cpp` pasa. Para LoROM de 2.5 MiB:
  banco `$00`→`0x000000`, `$4F`→`0x278000`, `$50`→`0x200000`, `$5F:FFFF`→`0x27FFFF`,
  `$60`→`0x200000`, `$7C`→`0x260000`.
  **Visto fallar** sin el arreglo (`Assertion 'map_rom_address(..., 0x50U, 0x8000U) == 0x200000' failed`).
- **CA2:** ninguna dirección mapeada de los bancos `$00`–`$7D` cae fuera de la ROM.
- **CA3:** los tamaños potencia de dos conservan la conducta de módulo
  (LoROM 2 MiB: `$3F`→`0x1F8000`, `$40`→`0x000000`).
- **CA4:** HiROM de 3 MiB: `$C0`→`0x000000`, `$EF`→`0x2F0000`, `$F0`→`0x200000`.

### 010-R3 — Sin regresiones

- **CA1:** `ctest --output-on-failure` pasa igual que antes del cambio.
- **CA2:** build sin warnings nuevos en Clang y GCC.

---

## 4. Fuera de Alcance

- `Bus::map_sram_address()` sigue usando `% sram_.size()`: los tamaños de SRAM del
  catálogo SNES son potencias de dos y la depuración confirmó que el mapeo de SRAM
  de este cartucho (8192 bytes, `$70:1FF4` → índice 8180) es correcto.
- Valor de `$4016`/`$4017` antes de la primera lectura automática y conducta de un
  puerto sin mando conectado distinto de "devuelve 1": no hay evidencia que lo exija
  y se deja como está.

---

## 5. Referencias

- fullsnes — lectura automática de mandos y puertos serie:
  <https://problemkaputt.de/fullsnes.htm#snescontrollersioportsautomaticreading>
- fullsnes — tamaños de ROM y espejado de cartucho:
  <https://problemkaputt.de/fullsnes.htm#snescartromsizes>
