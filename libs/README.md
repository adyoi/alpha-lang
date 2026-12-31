# libs/

Alpha library scaffolds (contracts + pure-Alpha helpers).

- See `../LIBRARIES.md` for roadmap and security constraints.
- Pure-Alpha helpers are runnable today (common strings/result/log, os
  path/env/time, web middleware/form, ...); the rest are contracts/TODOs
  requiring C/runtime bindings (sockets, GUI, processes, crypto).
- Security note: no hand-rolled crypto. PQC must use validated FIPS 203/204/205 implementations via trusted bindings.
