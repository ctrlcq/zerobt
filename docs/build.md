# Build

[← back to the README](../README.md)

**Requirements:** gcc 16+ (for `#embed`), cmake, LuaJIT (`pkg-config luajit`).

QuickJS-ng is a git submodule in `vendor/quickjs/` (v0.18, commit `d06a85c`). Clone with `--recursive`, or run `git submodule update --init` after a normal clone. The first `make` builds it automatically (into `vendor/quickjs/build/`), later builds reuse it.

| Target | Result |
|---|---|
| `make` | `./zbt` (fast, `-O2`) |
| `make debug` | `./zbt-debug` with ASan + UBSan |
| `make test` | engine tests on fake bars (ASan on) |
| `make run` | build + run on `data.bin` |
| `make clean` | remove build output |
| `sudo make install` | `zbt` → `/usr/local/bin`, headers → `/usr/local/include/zerobt` |
| `make install PREFIX=~/.local` | same without sudo (`~/.local/bin` must be on your `PATH`) |
| `make uninstall` | uninstall (use the same `PREFIX`) |

After `make install`, C/C++ strategies compile against the installed headers, so the repo can be deleted. They're compiled at runtime with `cc` / `c++`, so those need to be installed too.
