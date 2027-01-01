# Contributing

How this project stays professional: every change lands behind the
golden suite, a version bump, and a CHANGELOG entry. No vibe commits.

## Ground rules

1. **Tests gate everything.** Add `tests/valid/NNN_feature.alpha` +
   `.expected` (stdout golden); error cases get an invalid twin
   (`tests/invalid/` + `.expected_msg`, stderr substring). Run from the
   repository root:

   ```sh
   powershell -ExecutionPolicy Bypass -File tests\run_tests.ps1   # Windows
   sh tests/run_tests.sh ./build/alpha                            # POSIX
   ctest --test-dir build                                         # CTest
   ```

2. **VM coverage.** Features the bytecode VM should execute natively get
   a `NNN_feature_vm.alpha` test (runs under `--vm` after `--verify`).
   Where the VM falls back to the interpreter, the output must still
   match, the fallback is part of the contract.

3. **Message parity.** Runtime error messages are a feature: keep them
   identical between the interpreter and the VM (index bounds,
   remove/swap, len, etc.).

4. **Version + changelog + tag.** Bump `src/version.h` (single source of
   truth, used by `--version`, `__VERSION__`, CMake), bump
   `CMakeLists.txt`, add a `## [x.y.z]` entry to `CHANGELOG.md`
   (Keep-a-Changelog format), and `git tag v x.y.z`.

5. **Docs.** User-visible changes update the relevant markdown
   (README / LANGUAGE / BUILTINS / LIBRARIES / ASSUMPTIONS / ROADMAP /
   AUDIT). Then regenerate the site:

   ```sh
   powershell -ExecutionPolicy Bypass -File build_docs.ps1
   ```

6. **Zero dependencies.** C11 only, no external libraries. New builtins
   are added to the `BUILTINS[]` table in `src/interp.c`, the VM builtin
   table when applicable, and both doc tables.

## Repository layout

```
src/         lexer, parser, AST, interpreter, bytecode compiler, VM, IR, AOT, JIT
tests/       golden suite (valid/ + invalid/ + fixtures/ + modules/)
examples/    sample programs (tour, structs, effects, primes, ...)
libs/        pure-Alpha library helpers + scaffolds
apps/        demo applications
benchmarks/  interp vs VM vs AOT-C benchmark runner
docs/        generated documentation site (HTML pages + assets/), served by GitHub Pages
*.md         reference docs at repo root (LANGUAGE, BUILTINS, CHANGELOG, ...)
build_docs.ps1  static-site generator (handcrafted pages embedded)
README.md    GitHub front page     CONTRIBUTING.md  this file     LICENSE  MIT
```

## Release checklist

- [ ] suite green (currently 291 tests)
- [ ] `src/version.h` + `CMakeLists.txt` + `CHANGELOG.md` updated
- [ ] docs site rebuilt (`build_docs.ps1`)
- [ ] benchmarks sanity run (`benchmarks\run_benchmarks.ps1`)
- [ ] commit + `git tag v<x.y.z>`