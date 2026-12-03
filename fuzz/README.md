# Parser fuzzing

Each harness exposes `LLVMFuzzerTestOneInput` and has a deterministic smoke executable.
Successful codec decodes are re-encoded with checked return values, decoded again,
and checked for stable canonical encoding. This allows reserved bytes and string
padding to normalize. Stateful parsers use bounded buffers, a memory block store,
and a network sink with frame-size invariants. Failures abort in release builds too.

| Harness | Exercised surfaces |
| --- | --- |
| `fuzz_setup_packet` | SETUP, PID byte, token and SOF codecs |
| `fuzz_descriptors` | Configuration and raw descriptor walkers; device, qualifier, configuration, other-speed configuration, interface, endpoint, IAD, BOS, USB 2 extension and strings |
| `fuzz_bot_cbw` | CBW/CSW, raw and CBW-contained SCSI CDB `plan()`/`execute()` against an eight-block, 512-byte memory store |
| `fuzz_ncm_ntb` | NTH16/32, NDP16/32, NTB parameters, both streaming datagram walkers with CRC policy on/off, EEM headers/transfers and CDC functional descriptors |
| `fuzz_rndis` | PACKET_MSG header/payload extraction, INITIALIZE, KEEPALIVE, and device command processing through SEND/GET_ENCAPSULATED control requests, before and after initialization |
| `fuzz_hid_report` | HID descriptor, report items, Push/Pop, local usages/ranges, collections and long items |
| `fuzz_uac_uvc` | All available UAC1/2 descriptor codecs, FS/HS feedback, MIDI events, UVC descriptors, 1.1/1.5 probe/commit blocks and payload headers |
| `fuzz_usbip` | OP common/import busid, device/interface records, submit/unlink headers and ISO packet descriptors |

SuperSpeed descriptor seeds exercise the raw walker. `usb3_seams.hpp` currently
provides layout-only types, so there are no SS encode/decode functions to call.
Likewise, UAS IU codecs are explicitly unavailable in `uasp.hpp`; the harnesses do
not invent their wire formats. See [test strategy](../docs/TEST_STRATEGY.md) §5 and
[specification manifest](../docs/SPEC_MANIFEST.md): USB-2.0, USB-MSC-BOT-1.0,
USB-CDC-NCM-1.0, MS-RNDIS, USB-HID-1.11, USB-UAC, USB-UVC and LINUX-USBIP families.

## Deterministic CI coverage

For **every** static seed the runner executes the original and 200 mutations:
40 each of single-bit flips, truncations, random length extensions of 1–32 bytes,
zero-byte substitutions and `0xff` substitutions. Mutations start from the seed
again, preserving most structural fields rather than repeatedly destroying them.
A fixed xorshift32 stream then supplies 500 random buffers of length 0–128;
the first 129 guarantee every length, including zero. Empty seeds are safe.

The exact input count is `201 * seed_count + 500`, printed by each runner.
All eight harnesses execute at least 2,108 inputs per run. Corpus definitions,
including generated token/SOF seeds, compile only with `IRIS_FUZZ_SMOKE`.

```sh
cmake --preset host-debug
cmake --build --preset host-debug
ctest --preset host-debug -L 'fuzz|bench' --output-on-failure

cmake --preset host-sanitizers
cmake --build --preset host-sanitizers
ctest --preset host-sanitizers -L 'fuzz|bench' --output-on-failure
```

If sandbox ptrace restrictions prevent LeakSanitizer from working, set
`ASAN_OPTIONS=detect_leaks=0` for both build (GoogleTest discovery runs binaries)
and tests. A local GoogleTest checkout can be supplied through
`-DFETCHCONTENT_SOURCE_DIR_GOOGLETEST=/path/to/googletest` when offline.

## Coverage-guided fuzzing

```sh
cmake -S . -B build/fuzz-clang -G Ninja \
  -DCMAKE_CXX_COMPILER=clang++ -DIRIS_ENABLE_LIBFUZZER=ON \
  -DIRIS_BUILD_TESTS=OFF -DIRIS_BUILD_EXAMPLES=OFF -DIRIS_BUILD_USBLAB=OFF
cmake --build build/fuzz-clang
mkdir -p /tmp/iris-ncm-corpus
build/fuzz-clang/fuzz/fuzz_ncm_ntb /tmp/iris-ncm-corpus \
  -max_len=4096 -max_total_time=60
```

Replace `fuzz_ncm_ntb` with any harness from the table. Supply protocol-specific
seed files in the corpus directory for deeper coverage; smoke seeds are compiled
into the separate smoke runners and are not automatically exported there.

CMake instruments the linked Iris parser libraries and their Iris dependencies
with `-fsanitize=fuzzer-no-link,address,undefined`, then links each standalone
harness with `-fsanitize=fuzzer,address,undefined`. Runtime link options propagate
to other consumers of the instrumented libraries. Vptr checks are disabled to
match the library's no-RTTI build. Use a separate build directory: instrumentation
changes these library targets for every consumer in that build. Non-Clang builds
provide smoke runners only.
