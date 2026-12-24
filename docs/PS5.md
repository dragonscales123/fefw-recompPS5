# PlayStation 5 port

A homebrew title for a jailbroken console, built from your own dump on your own machine. This page says what works, what is left, and what
could still stop it. How to build: [ps5/README.md](../ps5/README.md).

## State

| Part | State |
|---|---|
| Windows API layer (`runtime/compat/win32`) | done for what the runtime without graphics uses |
| Runtime without graphics, on Linux | all 83 test groups pass; the write tracker and memory groups also with 16 KiB pages |
| Runtime without graphics, for the PS5 | compiles and links, as a payload and as a title. As a payload on a console: `smoke` and `sync` pass, `memory` stopped at its 256 MiB heap; the title has not run yet |
| Game code for the PS5 | all six modules lift, compile and link against stubs (`fefw_link_check`, 190 MB, about 9 minutes on 16 threads); not yet joined to the runtime, never run |
| Audio (`sceAudioOut`) | written, never run |
| Graphics, window, controller, title package | not started |
| Movies | the PC version plays them through Windows Media Foundation: no picture yet (`compat/host/movie_none.cpp`) |

## Steps

1. **Run the tests on the console.** Settles the memory layout, faults, threads and timers before anything is built on them.
2. **Join the game code to the runtime** (`game-build/fefw` has a Windows link only). The objects of a Windows build cannot be used (other calling
   convention and object format). The translated shaders of a PC setup should be usable as they are.
3. **Boot without graphics** on Linux, then on the console: the game's start-up code, its threads and file reads.
4. **Graphics.** `cmake/gfx_deps.cmake` builds Windows-only parts (libusb, `VK_USE_PLATFORM_WIN32_KHR`); 31 files in `src/gfx` include
   `windows.h`. The upscalers that are Windows DLLs (DLSS, FSR 3, XeSS) drop out. The driver is RADV from PS5_Vulkan, with a
   `VK_KHR_display` swapchain on VideoOut in place of SDL's window.
5. **Controller** through scePad in place of SDL.
6. **Title package**: link recipe, `param.json`, `eboot.bin`, as the earlier ports in the same toolchain do it.
7. **Speed.**

## Risks, the largest first

- **Memory.** The game is given 9 GiB (`runtime/games/fefw/fefw_data.cpp`); a title has about 11.9 GiB of direct memory for the CPU and the GPU
  together. What remains, under 3 GiB, must hold the code's data, render targets, textures the driver keeps itself, and shaders. The PC version
  copies pools into video memory; with one memory for both that copy has to go. `[memory] app_memory_mb` can give the game less, if it
  accepts that.
- **GPU access to the game's memory.** The runtime imports the game's pools with `VK_EXT_external_memory_host`. The driver offers it, by giving
  the pages GPU access with `sceKernelMprotect`. Two things are untested: addresses as high as the game's heap (0x78_0000_0000), and the
  write tracker, whose protection changes must keep the GPU's access bits. `host_ps5.cpp` sets only the CPU's bits today.
- **Cost of write tracking.** A protection change takes about 26 us and a fault about 57 us on the console, and a page is four times as large. The
  sizes of runs armed at once will need tuning.
- **Shader extensions.** The PC build uses fragment shader interlock and float atomics where the driver has them. AMD has no interlock: the
  runtime's path for AMD GPUs has to be the one taken.
- **Size.** The title is one file of about 200 MB, nearly all of it game code. The earlier ports linked large titles by merging the compiler's per-function
  sections first.

## Host pages

The PS5 protects 16 KiB at a time, the game and the runtime count in 4 KiB. The write tracker arms, releases and guards whole host pages
(`src/mem/write_watch.cpp`): a write to one 4 KiB page also marks its armed neighbours as written, and two pools that share a host page cannot
both be tracked there. Both cost extra copies; no write is missed (tests `write_watch`).

## Handoff, 2026-12-23

- The heap of the compat layer (`SectionObject` in `runtime/compat/win32/src/memory.cpp`, `host_ps5.cpp`) now takes memory in 2 MiB units as it
  is committed, and names refused kernel calls in the log. Linux: 1,003 cases, 83 of 83 groups. Not run on a console yet.
- The first console run (payload): `smoke` 2 of 2, `sync` 17 of 17; in `memory` the 256 MiB `heap_create` failed and the run stopped there, so
  `write_watch`, `kernel_threads` and `kernel_sync` have not run. The kernel's error was not in the log.
- The test title (`PPSA99242`; the game's is to be `PPSA99241`) links and passes the import check. It has never been started.
- Next: start the test title on the console and read `fefw-tests.log` and `boot.txt` in its folder; fix what fails there; then step 2 above.
