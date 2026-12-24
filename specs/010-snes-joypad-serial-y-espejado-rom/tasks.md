# Tasks 010: Lectura Serie de Mandos tras Auto-Joypad y Espejado de ROM No Potencia de Dos

> **Spec Asociada:** [Spec 010](spec.md) · [Plan](plan.md)
> **Estado:** COMPLETADA (2026-12-24). Las 3 tareas cerradas, `ctest` en verde y
> verificación E2E hecha con *Super Mario All-Stars + Super Mario World (USA)*.

---

## Fase A — Registros serie de mandos

- [x] **1.1 Dejar los registros de desplazamiento agotados al cerrar la lectura automática** *(2026-12-24)*
  - [x] `Bus::on_scanline()` (`snes/runtime/src/bus.cpp`): en la scanline 227, si la
        lectura automática estaba activa, `joy1_shift_ = joy2_shift_ = 0xFFFF`. El
        hardware sacó los 16 bits de botones y el mando estándar sigue metiendo 1s;
        antes los registros quedaban intactos (en 0) porque solo los recargaba una
        escritura a `$4016`.
  - [x] Comentario en el código con el porqué, el sitio concreto que lo usa
        (`$00:86F9` de *Super Mario All-Stars*) y el enlace a fullsnes.
  - [x] Test `test_joypad_serial_state_after_automatic_read`: `HVBJOY` bit 0 en 1
        durante la lectura y en 0 al terminar; `$4016`/`$4017` devuelven 1 después;
        una secuencia manual completa sigue entregando `B + Right`; la siguiente
        lectura automática vuelve a agotar el registro y deja `$4218 = $00`,
        `$4219 = $81`. **Visto fallar** sin el arreglo.

## Fase B — Espejado de ROM

- [x] **2.1 Modelar el decodificador de direcciones del cartucho** *(2026-12-24)*
  - [x] `mirror_rom_address()` nueva en el namespace anónimo de
        `snes/runtime/src/cartridge.cpp`; sustituye los 6 `idx % rom_size` de
        `map_rom_address()` (LoROM ×2, HiROM ×2, ExHiROM ×2).
  - [x] Test `test_non_power_of_two_rom_mirroring`: LoROM de 2.5 MiB (bancos `$00`,
        `$4F`, `$50`, `$5F:FFFF`, `$60`, `$7C`), ninguna dirección fuera de la ROM en
        `$00`–`$7D`, equivalencia con el módulo en tamaños potencia de dos y HiROM de
        3 MiB. **Visto fallar** sin el arreglo.

## Fase C — Verificación

- [x] **3.1 Suite y verificación E2E** *(2026-12-24)*
  - [x] `ctest --output-on-failure`: **65/65 (100%)**, build completo sin warnings
        nuevos.
  - [x] Cada test nuevo validado contra el código sin arreglar (ver Fases A y B).
  - [x] E2E con *Super Mario All-Stars + Super Mario World (USA)* (2 621 440 bytes,
        LoROM, SRAM 8 KiB) en arnés headless con guion de teclas: entrando a Super
        Mario Bros y manteniendo Derecha, el índice de puerto pasa de
        `P1→$421A, P2→$4218` a `P1→$4218, P2→$421A`, Mario camina, la cámara avanza
        y pierde una vida con el Goomba. Antes del arreglo quedaba inmóvil y el
        único efecto del mando eran 2 bytes de WRAM (`$7E:0FF5`, `$7E:0FFF`, los del
        jugador 2).

---

## Evidencia de la depuración (fases 1–4 de `bp-debug`)

| Paso | Hallazgo |
|---|---|
| Reproducción | Arnés headless + guion de teclas; menús responden, el juego no |
| Diff de WRAM | Solo 2 bytes cambian con Derecha pulsada, y son los del jugador 2 |
| Histograma de PC | El bucle `$03:81A9/81AC` es el sync de frame normal (60 salidas por 60 frames): el juego **no** está colgado |
| Traza de `$4218` | El bus entrega el valor correcto (`data=0100`) — el hardware no era el problema |
| Traza del índice | `$05:C80E` con `X=2` → el jugador 1 leía `$421A` |
| Traza de SRAM | `$70:1FF4 = 02`, `$70:1FF6 = 00`, mapeo de SRAM correcto → el propio juego lo escribió |
| Desensamblado | `$00:86F9` deriva esos índices de una lectura manual de `$4016`/`$4017` |

## Fuera de alcance / seguimiento

- `Bus::map_sram_address()` conserva `% sram_.size()` (tamaños potencia de dos).
- No se revisó si otros runtimes (GB, GBA, MD…) tienen el mismo patrón de espejado
  con `% rom_size` para tamaños no potencia de dos.
