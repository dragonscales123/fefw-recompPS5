# PlayStation 5 build

State and remaining work: [docs/PS5.md](../docs/PS5.md). Needs clang and lld 20, CMake, Ninja, NASM and the PS5 payload SDK with its platform
library (`libps5platform.a`). `SDK` below is the built SDK (the folder with `toolchain/prospero.cmake` and `target/`).

## The runtime's tests

```
export PS5_CLANG=clang-20
cmake -S runtime -B build-ps5 -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DNXRT_BUILD_GFX=OFF \
    -DCMAKE_TOOLCHAIN_FILE=$SDK/toolchain/prospero.cmake
cmake --build build-ps5
```

`build-ps5/nxrt_tests` is a payload ELF for the console's ELF loader (`$SDK/bin/prospero-strip` makes it small). A payload has little memory of
its own, so the tests that make a game-sized heap need the title below. Both run the groups named in `fefw-tests.txt`, or a few basic ones, and
write `fefw-tests.log`, in `/data` (payload) or `/app0` (title). After a crash the log's last line names the test.

## The tests as a title

A title gets a game's memory. This also needs a PS5_Vulkan checkout with its RADV release archive and `ps5-native-tool` built.

```
cmake -S runtime -B build-title -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DNXRT_BUILD_GFX=OFF -DNXRT_PS5_TITLE=ON \
    -DNXRT_PS5_VULKAN_DIR=$PS5_VULKAN -DCMAKE_TOOLCHAIN_FILE=$SDK/toolchain/prospero.cmake
cmake --build build-title --target nxrt_tests
```

`build-title/dist/PPSA99216` is the title's folder; on the console it goes to `/data/homebrew/PPSA99216`, which the title sees as `/app0`.
`boot.txt` there has a line per start-up step, crashes before the runtime's own handler included, and `env.txt` (`KEY=VALUE` lines) sets
environment variables. `ps5/link-title.sh` does the link; `runtime/compat/ps5/title.cpp` is the start and the way out.

## The game code

From your own dump, on your own machine. `EXEFS` is a folder with `main` (uncompressed, as the PC version's setup writes it), `sdk`,
`subsdk0` to `subsdk2` and `rtld`; `WORK` is a folder outside this checkout. Everything written to `WORK` is derived from the game: never
commit or share it.

```
python3 -m venv $WORK/venv && $WORK/venv/bin/pip install capstone==5.0.9 lz4 pyelftools zstandard unicorn==2.1.4
cmake -S recomp/games/fefw -B $WORK/build-game -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE=$SDK/toolchain/prospero.cmake -DNX_ROOT=$PWD -DFEFW_EXEFS=$EXEFS -DFEFW_GEN=$WORK/lift \
    -DNX_PYTHON=$WORK/venv/bin/python
cmake --build $WORK/build-game --target fefw_modules -- -j 10
```
