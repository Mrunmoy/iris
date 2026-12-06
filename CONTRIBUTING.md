# Contributing to Iris

Thank you for your interest in contributing to **Iris**.

## Branch & Pull Request Workflow

- `main` is protected; always branch off `main` and open a Pull Request.
- Keep commit history clean and linear using conventional prefixes (`feat(...)`, `fix(...)`, `docs(...)`, `test(...)`, `ci(...)`, `chore(...)`).
- Every merged PR into `main` automatically triggers [`.github/workflows/release.yml`](.github/workflows/release.yml), increments the SemVer patch tag, and publishes a new GitHub Release with prebuilt archives.

## Engineering Invariants

Follow [`docs/CODING_STANDARD.md`](docs/CODING_STANDARD.md) and [`docs/DESIGN_DECISIONS.md`](docs/DESIGN_DECISIONS.md):

- **Zero dynamic allocation & freestanding C++20:** No `new`, `delete`, `malloc`, exceptions, or RTTI anywhere in `src/` static libraries (enforced automatically by `tools/check_no_alloc.py` on x86_64, ARM Cortex-M4F, and ARM Cortex-A9).
- **Caller-owned storage:** Keep library static RAM (`.data + .bss`) at `0 B` on ARM targets; pass storage in from callers via spans or fixed-capacity templates.
- **Strict warnings & hygiene:** Code must compile cleanly with `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Werror`, pass `clang-format --dry-run --Werror`, avoid relative `#include ".."` paths, and handle all `[[nodiscard]]` return values explicitly (zero `(void)` casts).
- **Specification provenance:** Never commit copyrighted specification PDFs; keep local reference copies under the gitignored `references/` directory.
- **License headers:** Include `// SPDX-License-Identifier: MIT` at the top of new source files.

## Checks Before Opening a Pull Request

Run the local verification suite before pushing:

```bash
./tools/build.sh format     # Verify clang-format and static hygiene (or format-fix)
./tools/build.sh            # host-debug, host-sanitizers, MinSizeRel no-alloc, ARM Cortex-M4F & Cortex-A9
```

When modifying hardware controller drivers (`src/drivers/dwc2`, `src/drivers/chipidea`) or USB device/host class logic, also run the hardware-free QEMU silicon and Linux kernel interop suites:

```bash
./tools/build.sh qemu-arm   # Bare-metal QEMU raspi2b (DWC2) & xilinx-zynq-a9 (ChipIdea EHCI)
./tools/build.sh qemu-linux # Unprivileged Linux 6.6.68 vhci-hcd USB/IP interop across all 8 profiles
```

## License

By contributing to Iris, you agree that your contributions will be licensed under the MIT License (see [`LICENSE`](LICENSE)).
