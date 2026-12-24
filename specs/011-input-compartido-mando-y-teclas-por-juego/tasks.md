# Tasks 011: Autoguardado, Input Compartido, Mando y Configurador de Teclas

> **Spec Asociada:** [Spec 011](spec.md) · [Plan](plan.md)
> **Estado:** EN PROGRESO. Fase A cerrada el 2026-12-24; fases B–F pendientes.

---

## Fase A — Autoguardado

- [x] **1.1 F5 y F7 resuelven la misma ruta, y Studio recupera el autoguardado** *(2026-12-24)*
  - [x] `dragon::resolve_state_path()` en `common/include/dragon/save_state.h`: en el
        slot que indicó la línea de comandos cada dirección prefiere su propia opción
        y, si falta, cae en la de la otra, de modo que F7 lee lo que F5 escribió.
        Cualquier otro slot (0–9) sigue usando el archivo junto a la ROM.
  - [x] Las 10 consolas migradas a ese resolutor (20 puntos de llamada). SMS y PCE
        tenían además su propio `slot_state_path` local, que ignoraba por completo
        `--save-state`/`--load-state`; eliminado en ambas.
  - [x] Studio pasa `--load-state <workdir>/autosave.state` cuando el autoguardado
        está activo y el archivo ya existe, en los dos sitios de lanzamiento
        (`app.cpp` y `pipeline.cpp`). Antes solo pasaba `--save-state`, así que el
        autoguardado se escribía y no se recuperaba nunca.
  - [x] `test_resolve_state_path` en `common/tests/common_tests.cpp`: caso sin
        opciones, caso de Studio (solo `--save-state`), caso espejo (solo
        `--load-state`), ambas opciones a la vez, slots 0–9 sin pisar el autoguardado
        y `--state-slot` distinto de 0.
  - [x] `ctest` **65/65 (100%)**, build sin warnings.

## Fase B — Núcleo de input compartido

- [x] **2.1 `dragon::input`: `ButtonDesc`, `InputMap` y TOML por juego** *(2026-12-24)*
  - [x] `common/include/dragon/input.h` + `common/src/input.cpp`, dentro de
        `dragon_common`, que las 10 consolas ya enlazan. **Sin SDL**: las constantes de
        scancode, botón y eje van espejadas como enteros para poder probar el mapeo en un
        build headless de CI sin SDL instalado.
  - [x] `common/src/input_sdl_abi.cpp`: 50 `static_assert` que comparan esas constantes
        con las de SDL3 donde SDL3 está disponible, de modo que un desajuste es un error
        de compilación y no un binding por defecto silenciosamente equivocado.
  - [x] `InputMap`: defaults, reasignación que libera la tecla o botón allí donde ya
        estuviera (una tecla nunca dispara dos botones), `poll()` de teclado + botones +
        ejes con zona muerta, TOML y archivo `<rom>.controls.toml`.
- [x] **2.2 Tablas de botones y defaults de las 10 consolas, con test por consola** *(2026-12-24)*
  - [x] Las 10 tablas con la máscara de hardware real de cada consola (`kButton*`,
        `kBtn*`, `kPspCtrl*`, `kPs1Pad*`); SMS y PCE, que manejan un struct de bools en
        vez de una máscara, llevan bits propios de esta capa.
  - [x] 7 tests nuevos: tablas (máscaras e ids únicos y no vacíos), defaults contra el
        hardware, zona muerta de ejes, `poll()` multi-dispositivo, reasignación con
        liberación, round trip de TOML (incluidos archivo de otra consola, TOML inválido
        y archivo parcial) y E/S de archivos.
  - [x] `ctest` **65/65 (100%)**, sin warnings en Clang ni en GCC.

## Fase C — Mando

- [x] **3.1 `dragon::frontend::GamepadManager`** *(2026-12-24)*
  - [x] Nueva lib `dragon_frontend` (`common/frontend/`), solo lo que habla con SDL;
        la lógica sigue en `dragon_common`, sin SDL y probada headless.
  - [x] Abre todos los mandos presentes, y los atiende conectados y desconectados en
        caliente vía `SDL_EVENT_GAMEPAD_ADDED` / `_REMOVED`.
  - [x] Varios mandos se fusionan en un `PadState`: cualquiera mueve cualquier botón, y
        los ejes se mezclan por magnitud para que un mando en reposo no cancele el empuje
        de otro.
- [x] **3.2 Conversión eje → dirección con zona muerta, con tests headless** *(2026-12-24)*
  - [x] `axis_active()` en el núcleo sin SDL, con su test (umbral exacto, signo, `dir`
        cero y zona muerta negativa). Los gatillos solo cuentan en positivo.

## Fase D — Overlay y avisos

- [x] **4.1 Máquina de estados del overlay, headless y con tests** *(2026-12-24)*
  - [x] `dragon::input::OverlayModel` en `dragon_common`: abrir, navegar con vuelta,
        capturar tecla, capturar botón o eje, quitar asignación, restaurar valores por
        defecto, guardar. Nombrar un scancode o un botón se deja al renderizador, que sí
        tiene SDL a mano.
  - [x] Test de 1 caso con 40 asertos: comandos ignorados con el overlay cerrado, vuelta
        en los extremos, captura cruzada rechazada, cancelar que sale de captura antes de
        cerrar, y guardado que se relee igual.
- [x] **4.2 Dibujado con `SDL_Renderer`** *(2026-12-24)*
  - [x] Se usa `SDL_RenderDebugText`, que SDL3 ya trae: ni fuente embebida, ni SDL_ttf, ni
        ImGui en los runtimes empaquetados.
- [x] **4.3 Aviso en pantalla al guardar y cargar estado** *(2026-12-24)*
  - [x] `dragon::frontend::Toast`, en las 10 consolas. MD, NDS, SMS, PCE, PSP y PS1
        además ignoraban el valor de retorno de `save_state` / `load_state`, así que un
        fallo no se notaba en ningún sitio; ahora se mira y se dice en pantalla.

## Fase E — Migración *(2026-12-24, las 10)*

- [x] **5.0 `dragon::frontend::HostInput`** — fachada que reúne bindings, overlay, mandos
      y aviso en un solo miembro y se construye sola en el primer frame, de modo que
      migrar una consola son ~8 puntos de contacto y no hay que cablear nada por `main()`.
- [x] **5.1 SNES** · [x] **5.2 NES, GB, GBA** · [x] **5.3 SMS, PCE, MD** · [x] **5.4 NDS**
- [x] **5.5 PSP y PS1** — tenían su propio mando, que abría solo el primero; ahora usan el
      compartido. El stick analógico de PSP sigue siendo suyo (un binding mapea a un
      botón, no a un valor) y lee los ejes vía `HostInput::read_pads()`.
- [x] Las 10 inicializan `SDL_INIT_GAMEPAD`, cargan `<rom>.controls.toml` al arrancar,
      abren el overlay con **F1** y le dan los eventos antes que al juego.
- [x] Studio enlaza `libdragon_frontend.a` y lo compila también en el empaquetado de
      Windows, donde ya pasaba `common/src/*.cpp`.
- [x] SMS y PCE manejan un struct de bools: la máscara compartida se reparte a sus campos.

## Fase F — Verificación

- [x] **6.1 `ctest` 65/65 (100%), build completo sin warnings en Clang; en GCC solo los
      dos `-Wformat-truncation` que ya venían de `psp/recompiler/src/emitter.cpp` y
      `ps1/recompiler/src/emitter.cpp`, que esta spec no toca** *(2026-12-24)*
- [x] **6.2 Prueba con el paquete portable de SMAS** *(2026-12-24)* — reprodujo **dos
      regresiones que introdujo esta misma spec**, ambas corregidas en 6.3 y 6.4.
      Queda pendiente del usuario lo que solo se ve en pantalla: el overlay dibujado y un
      mando físico.
- [x] **6.3 Reanudar desde un estado no puede abortar el arranque** *(2026-12-24)*
  - **Síntoma:** Studio mostraba «El ejecutable portable termino con error (codigo 1).
    Verifica que la ROM este en la carpeta 'roms/' del paquete», y el juego no abría.
  - **Causa raíz:** al pasar Studio `--load-state` (tarea 1.1), el estado deja la CPU
    donde estuviera el juego — aquí `$03:81AC` — y solo los puntos de entrada tienen
    función compilada propia. El arranque en modo recompilado hacía `return 1` si no la
    encontraba. Nada que ver con la ROM: el mensaje de Studio culpaba a `roms/` ante
    cualquier salida distinta de cero.
  - **Corrección:** `runtime_dispatch()` ya interpreta cuando no hay función compilada y
    vuelve al código compilado en la primera dirección que sí la tiene, así que el
    arranque ahora avisa y entra al bucle en vez de abortar. El aviso de Studio ya no
    acusa a la ROM.
  - **Verificado:** paquete real reconstruido con las fuentes corregidas, reanudando su
    `autosave.state` de 272 452 bytes — antes salida 1, ahora salida 0 tras 240 frames.
- [x] **6.4 El paquete portable no llevaba las fuentes del frontend compartido** *(2026-12-24)*
  - **Causa raíz:** el empaquetador copia `common/src/*.cpp` pero se creó con
    `common/frontend/` sin existir, así que un paquete recién generado no podía
    compilarse solo: su `frontend.cpp` incluye `dragon/frontend/host_input.h`.
  - **Corrección:** copia `common/frontend/{src,include}` y añade `src/frontend/*.cpp` al
    `CMakeLists.txt` que genera.
  - **Prueba de regresión:** `test_packager_standalone_cmake_3d_and_escaping` comprueba
    los seis archivos y la línea del glob. **Se vio fallar** con la copia neutralizada:
    `Assertion 'exists(... / "src" / "frontend" / "host_input.cpp")' failed`.
- [x] **6.5 El estado guardaba el flag de salida, así que el juego se cerraba al reanudar**
      *(2026-12-24)*
  - **Síntoma:** desde Studio el juego «se lanza y se cierra de inmediato», ya sin aviso
    de error, porque ahora salía con código 0. Lanzado a mano sin `--load-state` iba bien.
  - **Causa raíz:** en el runtime de SNES `cpu.halted` no es estado del invitado sino el
    **flag de salida** del frontend (Escape, cerrar la ventana y el límite de frames lo
    ponen a 1), y el autoguardado de cierre se escribe *después* de que el bucle
    principal ya lo haya puesto. El estado lo serializaba, así que el arranque siguiente
    restauraba «ya estoy saliendo» y cerraba antes de dibujar un frame. GB no se ve
    afectado: usa un `should_quit` aparte, y su `halted` sí es el HALT real.
  - **Corrección:** `save_state` nunca graba el flag, y `load_state` tampoco se fía del
    que venga en el archivo, lo que además **repara los autoguardados ya escritos** por
    las versiones anteriores.
  - **Prueba de regresión:** `test_snes_state_does_not_carry_the_quit_flag`, que además
    comprueba que `waiting` (WAI, estado real del invitado) sí sobrevive. **Se vio
    fallar** con el arreglo deshecho: `Assertion 'resumed.halted == 0U' failed`.
  - **Verificado:** paquete reconstruido y reanudando el `autosave.state` real del
    usuario — antes salía en el acto con código 0, ahora sigue corriendo (y registra
    `1 gamepad(s) connected`).
- [ ] **6.6 Reportado: el selector de controles solo funcionó en SNES** *(2026-12-24)*
  - **Reporte del usuario**, textual: «el selector de controles solo funciono en snes».
    Queda **documentado, sin corregir**, por decisión suya.
  - **Qué sí está hecho:** las 10 consolas están migradas a `HostInput` (T04) y el overlay
    es código compartido, no por consola. Lo que no se ha comprobado en pantalla es si
    abre y responde en las otras 9.
  - **Por dónde empezar cuando se retome**, de más a menos probable:
    1. **El bucle no llama a `handle_event` o a `render`.** SNES fue la primera migrada y
       la única probada a mano; las otras nueve recibieron el mismo patrón de ~8 puntos
       de contacto sin verificación en pantalla. Un `continue` ausente antes del resto del
       `switch` de eventos deja al overlay sin teclado; un `render()` ausente lo deja
       invisible aunque funcione.
    2. **`ensure()` no llega a ejecutarse** en consolas cuyo bucle no pasa por donde se
       insertó, o se llama con `headless` activo.
    3. **El `console_id` no coincide** con ninguna entrada de `console_buttons()`, que
       entonces devuelve `nullptr` y deja el mapa sin botones. Las pruebas cubren los 10
       identificadores, así que esto es lo menos probable.
  - **Nota:** `dragon_frontend` y el modelo del overlay sí tienen pruebas
    (`test_overlay_model`, las 7 de `InputMap`), pero ninguna puede ver la ventana: esto
    es justo lo que la tarea 6.2 dejó en manos del usuario.

---

## Evidencia de la Fase A

El paquete real del usuario, `ALL_STARS__WORLD_Linux/`, tenía un `autosave.state` de
272 452 bytes con cabecera `DRST`+`SNES` v2 escrito el mismo día — exactamente el
tamaño que produce `Bus::save_state()` para ese cartucho, comprobado aparte. Es decir:
el guardado siempre funcionó y el problema era que nadie volvía a leer ese archivo.
