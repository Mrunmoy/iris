# Iris workstreams and file ownership

The lead owns the frozen contracts (`docs/ARCHITECTURE.md`) and merges every workstream after
review. Workers run in separate git worktrees, touch only the paths they own, and never commit,
push, or add attribution of any kind; the lead reviews the diff and commits.

| Workstream | Owned paths | Depends on | Milestone |
|---|---|---|---|
| Governance | `docs/`, `CMakeLists.txt`, `cmake/`, `tools/`, `.github/`, frozen headers | — | all |
| Spec audit | `tools/fetch_specs.py`, `docs/SPEC_MANIFEST.md`, `docs/SPEC_TRACEABILITY.md` | corpus | M0 |
| Core | `src/core/` (except frozen headers) | — | M1 |
| USB vocabulary | `src/usb/` (except `types.hpp`) | core | M1 |
| PAL mocks | `src/pal/` (except frozen headers) | core, usb | M1 |
| Descriptor codecs | `src/usb/` (descriptor files only) | core, usb | M2 |
| Device stack | `src/device/` (except frozen headers) | core, usb, pal | M2 |
| Virtual bus | `src/pal/include/iris/pal/sim/`, `src/pal/tests/` (sim tests only) | core, usb, pal | M2 |
