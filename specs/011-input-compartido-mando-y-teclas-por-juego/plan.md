# Plan 011: Autoguardado, Input Compartido, Mando y Configurador de Teclas

> **Spec Asociada:** [Spec 011](spec.md)
> **Rama de trabajo:** `feats-and-fixes-2026`

---

## 1. Fases

### Fase A — Autoguardado (`011-R1`) ✅
- `dragon::resolve_state_path()` en `common/include/dragon/save_state.h`, con su test.
- Las 10 consolas pasan a usarlo; se eliminan los `slot_state_path` locales de SMS y PCE.
- Studio añade `--load-state` en `app.cpp` y `pipeline.cpp`.

### Fase B — Núcleo de input compartido (`011-R2`)
- `common/frontend/include/dragon/input/{buttons,binding}.h` + `src/binding.cpp`:
  `ButtonDesc`, `ConsoleButtons`, `Binding`, `InputMap`, defaults por consola y
  serialización TOML. **Sin SDL**, para poder probarlo headless.
- Tablas de botones de las 10 consolas, con los defaults actuales de cada frontend.
- Tests: mapeo, defaults por consola, round trip TOML, rutas de archivo.

### Fase C — Mando (`011-R3`)
- `dragon/input/gamepad.h` + `src/gamepad.cpp` (bajo `DRAGON_HAVE_SDL3`): abrir/cerrar
  en caliente, leer botones y ejes, zona muerta configurable.
- La conversión eje → dirección vive en el núcleo sin SDL, para poder probarla.

### Fase D — Overlay (`011-R4`, `011-R5`)
- `dragon/input/overlay.h` + `src/overlay.cpp`: máquina de estados headless
  (navegar, capturar, guardar, restaurar, cancelar) + dibujado con `SDL_Renderer` y
  una fuente de mapa de bits 8×8 embebida, para no añadir SDL_ttf ni ImGui.
- Avisos en pantalla reutilizando el mismo dibujado.

### Fase E — Migración de los 10 runtimes
- Sustituir en cada `frontend.cpp` el bloque de teclado cableado por la capa común.
- Orden: SNES primero (es donde el usuario reprodujo el problema), luego NES, GB, GBA,
  SMS, PCE, MD, NDS, y por último PSP y PS1, que ya tienen mando propio y hay que
  reconciliar.

### Fase F — Verificación
- `ctest` en verde, build sin warnings en Clang y GCC, prueba manual con el paquete
  portable de SMAS.

## 2. Riesgos

| Riesgo | Mitigación |
|---|---|
| Cambiar las teclas por defecto al migrar | Un test por consola fija los defaults contra los valores cableados actuales |
| El overlay necesita texto y los runtimes no enlazan SDL_ttf ni ImGui | Fuente de mapa de bits 8×8 embebida en el propio componente |
| Tocar 10 frontends de golpe | Se migra consola a consola, compilando y pasando `ctest` en cada una |
| `--load-state` apuntando a un archivo inexistente aborta el arranque | Studio solo lo pasa si el archivo existe |
