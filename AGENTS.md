# Working in AlphaCore

The core shared by 3DAlpha (3DS), AlphaU (Wii U) and AlphaSwitch (Switch and Switch 2). It is
C++17 with no exceptions or RTTI. It is checked out as the `AlphaCore/` submodule of each port, and
it is built and tested from a port. See [README.md](README.md) for the contract between the core and
a port. The behaviour docs (`physics-`, `tick-`, `worldgen-`, `protocol-`, `world-format.md`, ...)
are in `docs/`. A doc named in a comment that is not there (`status.md`, `3ds-performance.md`,
`assets.md`, ...) is 3DAlpha's.

## Constraints

- **Every change here reaches every console.** It must build for the 3DS, the Wii U and both
  Switches. Each port moves its submodule pointer to the new commit.
- **No platform code.** Don't include console SDK, EGL or GL headers. Don't add `_3DS`, `__WIIU__`
  or `__SWITCH__` conditionals, apart from a newlib capability check like the one in
  `posix_file_system.cpp`. A value that differs per console is declared `extern` here and
  defined in each port's `src/platform/port/`. Per-console tuning goes through core's setters.
- **No `thread_local`.** The Wii U's RPX has no TLS, and `elf2rpl` rejects the relocations at
  the end of the build.
- **The Wii U is big-endian.** Convert between byte buffers and integers with explicit shifts.
  Never `memcpy` a multi-byte value or use a `reinterpret_cast`. After touching anything that
  serialises data, packs vertices or pixels, or hashes bytes, run AlphaU's `make test-be`.
- **`-ffp-contract=off` stays.** Espresso and AArch64 both have FMA, and seed-exact worldgen
  depends on this flag. Never add `-ffast-math` or `-Ofast`. `core/diag/self_check` is the proof
  on the console.
- IDs and dimensions come from generated registries and config. Version differences use
  generated feature constants or slots, never version comparisons or preprocessor branches.
- No allocations in frame hot paths. The main thread never waits on workers. Worker results
  get revision checks. Each stack frame stays under 8 KB, because the 3DSX main-thread stack is
  32 KB.
- Preserve unknown NBT. Test negative chunk coordinates when changing storage. **Copy real
  worlds before opening them**, because opening and closing storage writes locks and level data.
- Derive Alpha behaviour from the local client jar and JVM tools, not from memory or a wiki.
  Never ship jar contents.
- New source files start with a useful summary comment. New core logic needs host test
  coverage.
- Commit messages carry no AI attribution trailers.
