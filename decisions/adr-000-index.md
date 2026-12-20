# Índice de ADRs

Registro global y secuencial de decisiones de arquitectura (ver
`spec-methodology`). El número es único a nivel de proyecto, no por spec.

| ADR | Título | Estado | Spec |
|-----|--------|--------|------|
| [ADR-001](../specs/001-studio-runtime-fixes/adr-001-diagnostico-honesto.md) | Diagnóstico/auto-reparación → hacerlo honesto | Implementado | 001-studio-runtime-fixes |
| [ADR-002](../specs/001-studio-runtime-fixes/adr-002-jump-engine-por-config.md) | Targets de motor-de-saltos/truco-RTS por configuración (quitar 0x0884) | Implementado | 001-studio-runtime-fixes |
| [ADR-003](../specs/001-studio-runtime-fixes/adr-003-subproceso-sin-shell.md) | Ejecución de subprocesos sin shell (argv explícito) | Implementado | 001-studio-runtime-fixes |
| [ADR-004](adr-004-gba-save-state-v2.md) | GBA Save State v2 con hardware completo y retrocompatibilidad | Implementado | 002-studio-gba-stability |
| [ADR-005](adr-005-proportional-ui-layout.md) | Diseño proporcional y dinámico de controles en Studio | Implementado | 002-studio-gba-stability |
| [ADR-006](../specs/003-ci-e2e-verificacion/adr-006-topologia-ci-dos-niveles.md) | Topología de CI en dos niveles (hosted + local/self-hosted ROM-gated) | Implementado | 003-ci-e2e-verificacion |
| [ADR-007](../specs/003-ci-e2e-verificacion/adr-007-resolucion-roms-y-skip.md) | Resolución de ROMs por `DRAGON_ROM_DIR`/SHA-1 y "skip ≠ pass" | Implementado | 003-ci-e2e-verificacion |
| [ADR-008](../specs/003-ci-e2e-verificacion/adr-008-contrato-e2e-tres-niveles.md) | Contrato E2E de tres niveles con golden-hash y verify como equivalencia | Parcial (NES/SNES con `--verify`; `report.toml` en 5/10 — cierre en Spec 008) | 003-ci-e2e-verificacion |

> Última sincronización (2026-12-14, base `origin/main` `daeabce` / PR #3, rama activa `feats-and-fixes-2026`): auditoría integral de código ([`docs/audits/2026-12-14-code-review.md`](../docs/audits/2026-12-14-code-review.md)) y creación de **Specs 006–009** (Fase 1 Bloques A/B/C de estabilización y paridad de las 10 consolas + Fase 2 N64 `N64-A`/`N64-B`). Línea base verificada: `296/296` targets con `0 warnings` (GCC 16.2.0 MinGW), `61/61` CTests locales con Studio (`56 passed` + `5 ROM-gated skipped`) y `3/3` checks de CI headless en `main`. Ver memoria de trabajo multi-equipo en `.orchestrator/HANDOFF-2026-12-14.md`.
