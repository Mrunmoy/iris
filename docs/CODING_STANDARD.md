# Iris coding standard

Applies to every file under `src/`, `examples/`, and `tools/` written for
`iris`. `.clang-format` and `.clang-tidy` at the repository root enforce the
mechanical parts; this document is the source of truth.

## 1. Language

- **C++20** only. No C source files; `extern "C"` only where an OS, RTOS, or
  vendor C ABI explicitly requires a C symbol.
- Library code (everything under `src/` except host-only test harnesses):
  - **No dynamic memory allocation** (`malloc`, `calloc`, `realloc`, `free`,
    allocating `new`/`delete`, `std::vector`, `std::string`, `std::list`,
    `std::map`, `std::unordered_map`, `std::shared_ptr`, `std::function`, or
    any container with hidden heap allocation).
  - **No exceptions** (`-fno-exceptions`).
  - **No RTTI** (`-fno-rtti`).
- Prefer compile time: `constexpr`, `consteval`, `static_assert`,
  `if constexpr`, `std::span`, concepts, and templates where they clarify
  contracts without bloating flash or compile times.
- Avoid macros for constants or logic; use `constexpr`, `enum class`, and
  `inline` functions.

## 2. Naming (follows the C++ standard library)

| Element | Style | Example |
|---|---|---|
| Files, folders | `snake_case` | `setup_packet.hpp`, `bot_transport.cpp` |
| Namespaces | `snake_case`, rooted at `iris` | `iris::core`, `iris::device` |
| Classes, structs, unions | `snake_case` | `setup_packet`, `endpoint_table`, `cbw` |
| Enums and their values | `snake_case` | `enum class error { ok, no_buffer }` |
| Functions, methods | `snake_case` | `parse_header()`, `enqueue_rx()` |
| Variables, parameters | `snake_case` | `timeout_ms`, `payload_len` |
| Private/protected members | `m_` + `snake_case` | `m_pool`, `m_clock` |
| Constants (`constexpr`, `static const`) | `k_` + `snake_case` | `k_mtu`, `k_max_retries` |
| Template parameters | `PascalCase` | `template <typename T, size_t Capacity>` |
| Type aliases | `snake_case`, `_t` suffix not used | `using timestamp_ms = uint64_t;` |
| Macros (only when unavoidable) | `SCREAMING_SNAKE_CASE` | `IRIS_ASSERT_STATIC` |
| Test files | `test_<name>.cpp` | `test_setup_packet.cpp` |

Include units in names when not obvious: `timeout_ms`, `interval_us`, `max_packet_bytes`.

## 3. Files

### 3.1 Licence header (every file)

```cpp
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>
```

CMake, Python, and shell files use the same two lines with `#`. Formats with no
comment syntax (JSON such as `CMakePresets.json`) are covered by `LICENSE`.

### 3.2 Headers (`.hpp`)

- `#pragma once`.
- File-level Doxygen block: `@file` and `@brief`.
- Every declaration visible outside the file is documented with Doxygen
  (`@brief`, `@param`, `@return`, and `@note`/`@warning` for ownership,
  reentrancy, ISR, or timing rules).
- Include order, each group alphabetical and separated by a blank line:
  1. this module's own header (in its `.cpp` only),
  2. other `iris` headers (`"iris/core/error.hpp"`),
  3. external/platform headers (`<gtest/gtest.h>`, `<linux/if_tun.h>`),
  4. standard library (`<cstdint>`, `<span>`).

### 3.3 Sources (`.cpp`)

- No Doxygen repeats. The header documents *what*; `.cpp` comments explain
  non-obvious *why* (spec and section, edge case, trade-off).
- File-local constants, helpers, and statics go at the top in an anonymous
  namespace before any function definition.
- Definitions appear in the same order and under the same section markers as
  in the header.

### 3.4 Section markers (headers and sources)

```cpp
// ── construction ─────────────────────────────────────────────
// ── parsing ──────────────────────────────────────────────────
// ── file-local ───────────────────────────────────────────────
```

Lower-case title, box-drawing rule to column 64.

## 4. Formatting

- **Allman** braces for namespaces, classes, functions, and control flow.
- 4-space indent, no tabs, 100-column limit.
- One declaration per line; pointer/reference binds to the type (`uint8_t* buf`).
- Enforced by `.clang-format`; `clang-format --dry-run --Werror` must pass.

## 5. Class layout

1. `public:` type aliases and nested types
2. `static_assert`s
3. `static constexpr` members
4. constructors / destructor
5. deleted or defaulted copy / move
6. public methods, grouped under section markers
7. `protected:` virtual methods
8. `private:` helper methods, then data members

## 6. Correctness & Embedded Safety Rules

- **Const correctness:** non-mutating methods are `const`; read-only parameters
  are `const&` / `const*` / `std::span<const uint8_t>`; locals that do not
  change are `const`.
- **`[[nodiscard]]`** on every function returning `bool`, an error/result type,
  or a value the caller must inspect.
- **Explicit error propagation:** return `iris::core::error` or
  `iris::core::result<T>`. Let error codes trickle up to the caller without
  translating them unless translation is strictly required to preserve
  encapsulation. Every error return must be checked—never silence errors with
  `(void)` casts. Never throw, never use `errno`-style globals.
- **Slim signatures & SOLID:** keep functions focused (Single Responsibility)
  with small parameter lists; group cohesive parameters into typed structs.
- **No globals:** state lives in objects wired by the composition root and
  passed by reference.
- **Atomics:** always specify explicit memory order (`acquire`, `release`,
  `relaxed`, `acq_rel`).
- **RAII:** every pool lease, lock, or resource acquisition uses an RAII guard.
- **Safe parsing:** never reinterpret raw wire or descriptor bytes via packed C++ structs.
  Always bounds-check and decode explicitly using byte-order helpers.
- **`auto`:** restrict to iterators, structured bindings, and lambdas.
- **No unbounded operations:** every loop, queue, retry, and timer list has a
  compile-time or explicitly configured upper bound.

## 7. Tests (TDD)

- GoogleTest / GoogleMock on host.
- Every module keeps its tests under `<module>/tests/` with its own
  `CMakeLists.txt` that consumes the module's CMake library target (`iris::<mod>`).
- Toggle tests cleanly via `-DIRIS_BUILD_TESTS=ON|OFF` or per-module
  `-DIRIS_BUILD_TESTS_<MODULE>=ON|OFF`.
- Write tests first (TDD); every bug fix lands with a regression test.
- Never use real-time sleeps in unit/integration tests; inject mock clocks and
  advance simulated time explicitly.

## 8. CMake

- Every directory has its own `CMakeLists.txt` to build its contents.
- Modules produce library targets with `iris::<module>` aliases; dependent
  modules and tests consume them via CMake `target_link_libraries`.
- All shared headers are exposed via CMake `target_include_directories`
  (`#include "iris/<mod>/<header>.hpp"`); never use relative paths (`../`)
  in `#include` directives.
- Compiler warnings: `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Werror`.
- Library targets compile with `-fno-exceptions -fno-rtti`.

## 9. Git, PRs & Documentation

- Never push directly to `main`. Create a feature/milestone branch, open a PR,
  and merge only after review and green CI.
- Keep commit messages short, imperative, and concise. No AI attribution
  anywhere in code, docs, commits, or PRs.
- Every milestone workstream includes a `README.md` linking the authoritative
  specifications it implements by manifest ID (`docs/SPEC_MANIFEST.md`; raw
  specification files are never committed), a development journal under
  `docs/journal/`, and Mermaid diagrams where helpful.

## 10. Specification traceability

- Protocol code cites the specification ID and section it implements in a
  `.cpp` comment, for example `// USB-2.0 §9.4.6: address applies after status`.
- Every conformance test names the requirement ID it validates
  (`docs/SPEC_TRACEABILITY.md`) in the test name or a comment.
- Constants, field layouts, and state machines come from the locally downloaded
  documents in `references/`, never from memory, books, or tutorials. When a
  document is unavailable from an official source, say so in the code comment.
