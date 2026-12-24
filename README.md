# AlphaCore

The shared core of the Alpha ports, which bring Minecraft Java Alpha 1.1.2 to the 3DS
([3DAlpha](https://github.com/Grisu-FTP/3DAlpha)), the Wii U (AlphaU) and the Switch
(AlphaSwitch). It is platform-independent C++17: worlds and storage, world generation,
entities, ticking, networking, meshing, GUI primitives and audio mixing, plus the host
test suite that checks them.

Every port includes this repository as a Git submodule at `AlphaCore/`. It does not build
on its own: a port's host build compiles it and runs its tests.

## Layout

| Path | What it is |
| --- | --- |
| `src/core/` | The engine |
| `src/impl/<slot>/<variant>/` | Version slots. The port's `tools/configure.py` picks one variant per slot from `versions/<version>.json` |
| `tests/` | The host unit suite and its reference vectors |
| `data/<version>/` | The version's tables, generated once from an original jar and checked in |
| `tools/` | The maintainer tools that made them, run by hand from this directory with your own jar, and `nbtdiff.py` for comparing saves. No build runs them |
| `docs/` | How a1.1.2 behaves and what the core does about it: physics, ticking, mobs, world generation, the protocol, sound, saves, online play |

When a port's docs name `src/core/...`, `src/impl/...` or `tests/...`, the path is
relative to this repository. In `docs/`, "this port" is the family of them, most often the 3DS
original, and `platform/ctr/...` is 3DAlpha's `src/platform/ctr/...`.

## What a port provides

- **Include roots:** `AlphaCore/src`, for `core/...` and `impl/...`, and the port's own
  `src`, for `platform/...`.
- **Generated headers on the include path:** `blocks.hpp`, `drops.hpp`, `harvest.hpp`,
  `items.hpp`, `paintings.hpp`, `placement.hpp`, `recipes.hpp`, `selection.hpp`,
  `version_config.hpp` and `version_slots.hpp`. The port's `tools/configure.py` writes them
  from its `versions/<version>.json` and the tables here that its `data` entry names
  (`AlphaCore/data/<version>`).
- **`src/platform/port/`**, compiled into the core library on every build, including the
  host build and the test build:
  - `port.cpp` defines the values that core declares `extern` and that differ between
    consoles only by a word: `settings::kSettingsPath`, `audio::kResourcesDir`,
    `texture::kPacksDir` and `kSkinsDir`, `net::kServerListPath`, `net::ac::kGameTag`,
    `kIdentityKeyPath` and `kIdentityKeyPrefix`.
  - `about.hpp` and `about.cpp` hold the build's About text and licence notices.
    `tests/about_test.cpp` includes `platform/port/about.hpp`.
- **Drawing**, by subclass: a port that uses core's flat GUI gives it textures and a draw call
  (`gui::Sheet`, `gui::GuiDraw`), and one that uses the menu preview its buffers
  (`preview::ListPreview`). Core never calls a graphics API.
- **Optional per-console tuning**, set by the platform layer through core's setters:
  `gui::setIconCubeHalfWidth`, `PathFinder::setNodeLimit`, `tick::TickTimer`'s tick cap and
  the renderer's mob budget.
- **Compiler flags:** C++17, `-fno-exceptions -fno-rtti -fno-threadsafe-statics`,
  `-ffp-contract=off` and `-Werror=stack-usage=8192`.

## Changing the core

1. Edit the core in a port's `AlphaCore/` checkout, which is a full clone.
2. Test it with that port's `make host && make test`.
3. Commit and push here.
4. Commit the new submodule pointer in every port, so that all three stay on the same core.

If a change needs a value that differs per console, declare it `extern` in core and define
it in each port's `src/platform/port/`. Don't use an `#ifdef`. [AGENTS.md](AGENTS.md) lists
the rules the core follows.
