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
| [ADR-008](../specs/003-ci-e2e-verificacion/adr-008-contrato-e2e-tres-niveles.md) | Contrato E2E de tres niveles con golden-hash y verify como equivalencia | Parcial (NES/SNES listos; falta `--verify` GB/GBA) | 003-ci-e2e-verificacion |

> Última sincronización (2026-12-04, commit `33818a8`, PR #2): estabilización de arranque comercial PSP (loader PRX multi-`HI16`/deduplicación/Prometheus `EBOOT.OLD`, `module_start`+`kModuleReturnStub`, HLE cooperativo vblank-aware, GE reversed-Z/clear-mask/sprites/swizzle-stride) verificada bit-exacta en *Capcom Classics Collection Reloaded* y *Corpse Party*, más reportes en `.orchestrator/research/` (PSP lifecycle/decrypt, N64Recomp internals, validación N64 Stage 1). Suites en verde: **8/8 CTests** locales PSP/`common`, **59/59 CTests** headless en CI (54 passed + 5 ROM-gated skipped con código 77) y **3/3 checks de CI** (`linux-clang`, `linux-gcc`, `windows-mingw`) en `main` (+ `sync-public`).
