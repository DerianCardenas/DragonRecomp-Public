# Plan 010: Lectura Serie de Mandos tras Auto-Joypad y Espejado de ROM No Potencia de Dos

> **Spec Asociada:** [Spec 010](spec.md)
> **Rama de trabajo:** `feats-and-fixes-2026`
> **Estado:** ejecutado el 2026-12-24.

---

## 1. Fases de Implementación

### Fase A — Registros serie de mandos (`010-R1`)
- **Archivos:** `snes/runtime/src/bus.cpp`, `snes/runtime/tests/snes_cpu_unit_tests.cpp`
- **Detalles:**
  1. En `Bus::on_scanline()`, al cerrar la lectura automática en la scanline 227
     (solo si estaba activa, es decir si `NMITIMEN` bit 0 la arrancó en la 225),
     dejar `joy1_shift_` y `joy2_shift_` en `0xFFFF`: los 16 bits de botones ya
     salieron y el mando estándar sigue metiendo 1s.
  2. No tocar la ruta de lectura ni la de escritura de `$4016`: la secuencia manual
     (latch alto → latch bajo → 16 lecturas) ya recarga el registro desde
     `joy1_state_`/`joy2_state_` y funciona.
  3. Test `test_joypad_serial_state_after_automatic_read` cubriendo CA1–CA3.

### Fase B — Espejado de ROM (`010-R2`)
- **Archivos:** `snes/runtime/src/cartridge.cpp`, `snes/runtime/tests/snes_cpu_unit_tests.cpp`
- **Detalles:**
  1. Añadir `mirror_rom_address(addr, rom_size)` en el namespace anónimo de
     `cartridge.cpp`: resta el bit más alto de la dirección hasta que cabe,
     arrastrando el tamaño restante y la base, de modo que el mayor bloque potencia
     de dos mapee lineal y el resto se espeje por encima. Para tamaños potencia de
     dos equivale a `addr % rom_size`.
  2. Sustituir los **6** `idx % rom_size` de `map_rom_address()` (LoROM ×2,
     HiROM ×2, ExHiROM ×2) por la nueva función.
  3. Test `test_non_power_of_two_rom_mirroring` cubriendo CA1–CA4.

### Fase C — Verificación
1. `cmake --build build` y `ctest --output-on-failure`.
2. Comprobar cada test **visto fallar** neutralizando su arreglo correspondiente.
3. Verificación E2E con el cartucho real (fuera de CI, requiere ROM local).

---

## 2. Estrategia de Pruebas

- Unitarias y sin ROM, en `snes_cpu_unit_tests`, para que corran en el CI hospedado.
- Cada test se valida contra el código sin arreglar antes de darlo por bueno.
- La verificación con cartucho comercial se hace con un arnés headless desechable
  (guion de teclas + volcado PPM); no se añade al repo ni se commitea ninguna ROM.

## 3. Riesgos

| Riesgo | Mitigación |
|---|---|
| Dejar los registros serie en `0xFFFF` rompe un juego que lee `$4016` sin latch previo | El arreglo solo actúa al cerrar una lectura automática ya iniciada; la secuencia manual con latch sigue intacta y está cubierta por CA3 |
| El nuevo espejado cambia direcciones en ROMs potencia de dos | CA3 fija la equivalencia con el módulo para esos tamaños |
