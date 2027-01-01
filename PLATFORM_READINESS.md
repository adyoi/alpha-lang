# Alpha Platform Readiness (Web / Desktop / Mobile)

Baseline: v0.1.253, C11 core, zero external dependencies, 4 execution engines + WASM emit.

## Web

- **WASM emit**: `alpha --wasm program.alpha out.wat` emits WebAssembly Text (self-contained subset). Assemble with WABT/wasmtime.
- **Browser demo**: `web/index.html` (HTML5) loads WAT and runs via WebAssembly API (uses WABT.js CDN for WAT->WASM assembly).
- **Desktop webview**: `alpha --aot-c` emits C; link with a tiny webview host for webapp-style desktop.
- Next: wasm binary emitter (.wasm), WASI target, browser playground compiling Alpha source.

## Desktop

- Native binary (`alpha.exe` / `alpha`), zero deps.
- AOT: `alpha --aot-c program.alpha out.c` -> compile with any C11 compiler (Windows/Linux/macOS).
- JIT VM path for dev; AOT for distribution.
- Packaging script: `tools/package-desktop.ps1` (bundles alpha + examples + docs).

## Mobile

- Strategy: AOT-to-C (`--aot-c`) then cross-compile the generated C with Android NDK / Xcode.
- Runtime is small, no GC, no external deps - suitable for embedded/mobile.
- Next: provide NDK/CMake toolchain presets, iOS/Android sample host, ABI-stable C runtime for generated code.

## Systems (kernel/firmware/IoT/ICS/microcontroller)

- See `SYSTEMS_READINESS.md` (scope, constraints, safety profile).
