# Spec 011: Autoguardado, Capa de Input Compartida, Soporte de Mando y Configurador de Teclas por Juego

> **Estado:** EN PROGRESO (iniciada 2026-12-24 en `feats-and-fixes-2026`).
> **Tipo:** bug (1) + feature (2, 3, 4)
> **Prioridad:** P1
> **Riesgo:** R1 — frontend y runtime de emulación; no toca autenticación, permisos,
> identidad, datos personales, aislamiento ni dinero.
> **Origen:** reporte del usuario (2026-12-24): «el autoguardado con F5 no funciona,
> agrega un configurador de teclas por juego y soporte de mando», jugando
> *Super Mario All-Stars + Super Mario World* desde el **ejecutable empaquetado**.
> **Alcance:** `common/frontend/` (nuevo), `common/include/dragon/save_state.h`,
> `{nes,snes,gb,gba,sms,pce,md,nds,psp,ps1}/runtime/`, `studio/src/{app,pipeline}.cpp`.
> **Relación con Spec 008:** este es el primer trozo real de la tarea **5.5**
> (`common/frontend`, `dragon::SdlHost`). Aquí se extrae y comparte la **capa de
> input**; ventana, audio, CRT y aspecto siguen duplicados y quedan para esa tarea.

---

## 1. Problema

### 1.1 El autoguardado solo guardaba (bug)

Studio lanza el juego con `--save-state <workdir>/autosave.state` cuando
«auto save state» está activo, y **nunca** con `--load-state`
([`studio/src/app.cpp:499`](../../studio/src/app.cpp), [`studio/src/pipeline.cpp:1951`](../../studio/src/pipeline.cpp)).
En los frontends, F5 y F7 resolvían su ruta cada uno contra **su propia** opción:

```cpp
// F5
(save_state_path.empty() || slot != state_slot) ? slot_state_path(rom, slot) : save_state_path
// F7
(load_state_path.empty() || slot != state_slot) ? slot_state_path(rom, slot) : load_state_path
```

Resultado: **F5 escribía en `autosave.state` y F7 leía `<rom>.state0`**, que no existe.
Y como Studio no pasa `--load-state`, el autoguardado tampoco se recuperaba al volver
a abrir el juego. Verificado en el paquete real del usuario:
`ALL_STARS__WORLD_Linux/autosave.state`, 272 452 bytes, cabecera `DRST`+`SNES` v2,
escrito hoy — un estado perfectamente válido que nadie volvía a leer.

Además no hay **ninguna señal en pantalla** al guardar o cargar: los frontends solo
imprimen en stdout, que desde Studio o desde el paquete nadie ve.

### 1.2 El mando casi no existe

De las 10 consolas, **solo PSP y PS1 leen un mando de verdad**. GB, GBA y NDS pasan
`SDL_INIT_GAMEPAD` pero nunca abren ni consultan uno, y NES, SNES, SMS, PCE y Genesis
no tienen nada. El usuario juega SNES, donde no hay soporte alguno.

### 1.3 Las teclas no se pueden cambiar

Están cableadas en cada `frontend.cpp`. No hay forma de reasignarlas, ni global ni
por juego.

### 1.4 Los 10 frontends están duplicados

~4 982 líneas casi iguales. Implementar mando y teclas configurables diez veces es
inviable; de ahí la petición explícita del usuario de que **el selector de controles
sea reutilizable**.

---

## 2. Requisitos

### 011-R1 — El autoguardado se guarda y se recupera *(cerrado)*

- **CA1:** `dragon::resolve_state_path()` resuelve la misma ruta para guardar y cargar
  en el slot que indicó la línea de comandos, de modo que F7 lee lo que F5 escribió.
  Cubierto por `test_resolve_state_path` en `common/tests/common_tests.cpp`.
- **CA2:** las 10 consolas usan ese resolutor; ninguna conserva su propio
  `slot_state_path` local.
- **CA3:** Studio pasa `--load-state <workdir>/autosave.state` cuando el autoguardado
  está activo y el archivo existe, en los dos sitios de lanzamiento.
- **CA4:** elegir un slot con 0–9 sigue usando el archivo junto a la ROM y nunca pisa
  el autoguardado.

### 011-R2 — Capa de input compartida (`common/frontend`)

Un único componente, sin dependencia de cada consola, que las 10 reutilizan:

- Tabla de botones por consola (`dragon::input::ConsoleButtons`) declarativa.
- `dragon::input::InputMap`: teclado + mando → máscara de botones de la consola, con
  valores por defecto equivalentes a los actuales de cada frontend.
- Persistencia **por juego** en TOML, junto a la ROM o en la carpeta del paquete.
- **CA1:** tests unitarios headless del mapeo y del round trip del TOML.
- **CA2:** los defaults de cada consola coinciden con la máscara de hardware y la tecla
  principal que esa consola tenía cableadas antes del cambio (test por consola).
- **Cambio consciente:** cada botón admite **dos** teclas (principal y alias), no una
  lista. Donde un frontend aceptaba más de dos alias se conservan los dos primeros y se
  pierden los demás: SNES `A` pierde Espacio y `C`, SNES `B` pierde `U`, SNES `Select` y
  PCE `Select` pierden Retroceso. En el SNES, además, `C` estaba cableada a la vez a `A`
  y a `X`, así que una misma tecla disparaba dos botones; ahora `C` es solo `X`. Todas
  son reasignables desde el overlay, que es justamente lo que se pedía.

### 011-R3 — Soporte de mando en las 10 consolas

- Apertura, cierre en caliente (conectar/desconectar) y lectura de mandos SDL3.
- D-Pad + sticks analógicos con zona muerta; botones mapeables.
- **CA1:** las 10 inicializan `SDL_INIT_GAMEPAD` y leen el mando a través de la capa
  compartida.
- **CA2:** el mapeo de ejes a direcciones y la zona muerta están cubiertos por tests
  headless.

### 011-R4 — Configurador de teclas por juego, en overlay

- Overlay dentro del propio runtime (funciona en el paquete portable, sin Studio).
- Lista los botones de la consola, permite reasignar tecla o botón de mando
  capturando la siguiente pulsación, guardar y restaurar valores por defecto.
- **CA1:** la lógica de la máquina de estados del overlay (navegación, captura,
  guardar, cancelar) es headless y está cubierta por tests; solo el dibujado depende
  de SDL.
- **CA2:** lo que guarda el overlay lo vuelve a leer el mismo juego al reabrirlo.

### 011-R5 — Aviso en pantalla

- **CA1:** guardar y cargar estado muestran un aviso breve en pantalla, no solo en
  stdout.

### 011-R6 — Sin regresiones

- **CA1:** `ctest --output-on-failure` en verde.
- **CA2:** build sin warnings nuevos en Clang y GCC.

---

## 3. Fuera de alcance

- La extracción completa de `dragon::SdlHost` (ventana, audio, CRT, aspecto, VSync):
  sigue siendo la tarea 5.5 de la Spec 008.
- Configurar controles desde la interfaz de Studio: el usuario eligió overlay in-game.
- Remapeo de los controles táctiles de NDS y de los analógicos específicos de PSP/PS1
  más allá del mapeo genérico.
