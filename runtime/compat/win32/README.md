# nxwin: the runtime without Windows

The runtime is written against the Windows API. This folder has the part of it the runtime uses, for Linux (where the runtime's own tests
run) and the PlayStation 5. Windows builds never see it: `cmake/compat.cmake` is included only for other targets.

- `include/`: `windows.h` and the few other headers the sources include. `nxwin_crt.h` is included into every C++ file and has the names
  MSVC gives without a header (`__try`, `_snprintf_s`, ...). `nxwin_host.h` is for questions Windows has no function for (host page size).
- `src/`: `sync` (SRW locks, condition variables, WaitOnAddress), `objects` (events, semaphores, timers, handles), `threads`, `memory`
  (VirtualAlloc, sections and views), `fault` (vectored handlers, `__try`, unhandled filter, over signals), `files`, `misc`.
- `src/host_linux.cpp` / `src/host_ps5.cpp`: everything that differs between the two hosts.
- `../host/`: replacements for whole runtime files (audio output, movies). `../nogfx/`: stubs for a build with `NXRT_BUILD_GFX=OFF`.

## What behaves differently from Windows

- **Page size.** `VirtualProtect` keeps a protection per 4 KiB page, but the host protects its own pages: 16 KiB on the PS5. A host page gets
  the widest protection of its 4 KiB pages. Code that relies on a page faulting must work in units of `nxwin::host_page_size()`, as
  `src/mem/write_watch.cpp` does. `NXWIN_HOST_PAGE=16384` makes a Linux build behave the same way, to test it.
- **Not there**, because the runtime does not need it: `PAGE_GUARD`, waiting for any one of several objects (only for all of them),
  `QueryWorkingSetEx`, a thread suspending itself. DLLs do not load on the PS5 (a title is one file).
- C++ exceptions are not Windows exceptions: a vectored handler never sees one.

## Tests

```
cmake -S runtime -B build-linux -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DNXRT_BUILD_GFX=OFF \
    -DCMAKE_C_COMPILER=clang-20 -DCMAKE_CXX_COMPILER=clang++-20
cmake --build build-linux
cd build-linux && ./nxrt_tests write_watch                      # one group; ctest runs them all
NXWIN_HOST_PAGE=16384 ./nxrt_tests write_watch                  # with the PS5's page size
```
