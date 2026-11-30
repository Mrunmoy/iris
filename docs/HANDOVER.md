# Iris Project Handover Document

This document captures the exact state of **Iris** so another agent can pick up as Lead Architect
without losing context.

---

## 1. Non-Negotiable Project Rules

1. **Zero AI Attribution:** Never include `Co-authored-by`, tool names, or AI references anywhere in commits, PR descriptions, comments, or documentation.
2. **Specification-Driven (No Recollection):**
   - All protocol constants, bit layouts, state transitions, and test vectors must be verified directly against the local authoritative PDFs in `references/` using `pdftotext -layout <pdf> -` (or equivalent local extractors when `pdftotext` is unavailable).
   - Cite the manifest specification ID, section, and page number in `.cpp` implementation comments and test comments (see [`docs/SPEC_MANIFEST.md`](SPEC_MANIFEST.md) and [`docs/SPEC_TRACEABILITY.md`](SPEC_TRACEABILITY.md)).
   - Never commit anything under `references/` (it is gitignored).
3. **Charon Engineering Discipline ([`docs/CODING_STANDARD.md`](CODING_STANDARD.md)):**
   - C++20, `-fno-exceptions`, `-fno-rtti`, `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Werror`.
   - **Zero dynamic allocation** in library targets (`src/`), enforced via `tools/check_no_alloc.py` (`iris_verify_no_alloc`).
   - Caller-owned static pools/containers (`0 B` static `.data + .bss` in libraries).
   - No relative `#include "../"` paths.
   - `clang-format --dry-run --Werror` must pass on all `.hpp`/`.cpp` files.
   - TDD: tests written first, passing under both `host-debug` and `host-sanitizers`, plus ARM cross-compilation (`arm-cortex-m4` and `arm-cortex-a9`).
4. **Worker Orchestration:**
   - Parallel workers in isolated git worktrees; workers never commit or push. The Lead reviews every diff, runs an independent review, and commits cleanly.

---

## 2. Completed on `main`

- **M0 / M1 / M2** merged (PRs #1–#3): core, usb vocabulary/CRC/codecs, PAL mocks + `sim_bus`, device stack Ch9 framework.
- Architectural decisions DD-001 through DD-013 recorded in [`docs/DESIGN_DECISIONS.md`](DESIGN_DECISIONS.md).

---

## 3. Current work

**M2 is merged; executing M3 → M9** per [`docs/IMPLEMENTATION_PLAN.md`](IMPLEMENTATION_PLAN.md).

- Branch template in this cloud environment: `cursor/<name>-5a53`.
- M3 branch: `cursor/m3-host-otg-drivers-5a53` (host enumerator/scheduler/hub, OTG FSM, ChipIdea/DWC2 descriptor + MMIO seams).
- Subsequent milestones: M4 MSC, M5 CDC/RNDIS, M6 HID/DFU, M7 AV, M8 composite/USB/IP/UsbLab, M9 fuzz/bench/Tier-2.

See [`docs/AGENT_TASKS.md`](AGENT_TASKS.md) for path ownership and frozen M3 contracts in [`docs/ARCHITECTURE.md`](ARCHITECTURE.md).
