# Alpha Libraries (Scaffold / Roadmap)

This folder prepares **library scaffolding** for building applications with Alpha.
Current Alpha runtime is a small tree-walk interpreter (no OS/socket/GUI/syscall bindings yet), so most modules here are **API contracts + pure-Alpha helpers** and require future C/runtime bindings.

## Security constraints (must follow)
- **No hand-rolled crypto.**
- For standard PQC security encryption/signatures, use validated implementations of:
  - **FIPS 203 (ML-KEM)**
  - **FIPS 204 (ML-DSA)**
  - **FIPS 205 (SLH-DSA)**
- `rand()` in Alpha is **not** for security.
- Crypto/TLS should be provided by trusted external bindings (OS/lib), not implemented in Alpha.

## Structure
- `libs/common/`, shared types/helpers (result, strings, logging)
- `libs/web/`, web app scaffold (http, routing, middleware, form helpers)
- `libs/desktop/`, desktop app scaffold (app/window/event/ui contracts)
- `libs/network/`, network scaffold (tcp/udp/dns/http client contracts)
- `libs/os/`, OS/service scaffold (fs/process/env/time/path)
- `libs/router/`, router/network appliance scaffold (interfaces/routes/firewall/nat)

See `libs/README.md` for the per-module file list and status.

## Status
- ✅ Pure-Alpha helpers: common (result/strings/log), os (fs/env/time/path),
  web (http/router/app/middleware/form), runnable today without bindings.
- ✅ Scaffolded: remaining module files + API shape + TODOs
- ⏳ Needed in runtime (C builtin/binding layer): sockets, TLS, filesystem/process APIs, timers/event loop, GUI bridge, packet/interface control
- ⏳ Needed in language/tooling: package/module system improvements, FFI/binding mechanism

## Suggested implementation order
1. **Common + OS + Network primitives** (fs, env, tcp/udp, DNS, timers)
2. **Web** (HTTP client/server, router, middleware)
3. **Desktop** (event loop + window/UI bridge)
4. **Router** (interface/route/firewall management bindings; privileged ops)
5. **Security bindings** (FIPS 203/204/205 via validated external libs; TLS integration)

## Notes
- `.alpha` files in `libs/` are intentionally lightweight and safe (no native syscalls).
- Where runtime support is missing, functions return placeholder values or are documented as TODO/binding-required.
