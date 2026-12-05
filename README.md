# bRunner

bRunner runs BLACK (2006, original Xbox) natively on PC by translating its code at run time with [bJIT](vendor/bJIT), on the Xbox kernel exports of [bKRNL](vendor/bKRNL).

bRunner is built for Windows and Linux and renders with Vulkan. It replaces the XDK's Direct3D, DirectSound and XInput libraries inside the game, and runs the rest of the game's own code. The previous static recompiler, with its Direct3D 12 renderer and the modding Runtime, is [Blackout Legacy](https://github.com/raonygamer/blackout-legacy).

bRunner was named Blackout until December 2026. On its first run it moves the data Blackout kept, the console's hard disk with the game's saves and the shader caches, to its own folders.

## Status

bRunner is incomplete. On Linux, BLACK plays its videos and menus at full speed and renders its gameplay, with its render targets and post-processing, sound and controllers. Known gaps:

- Z24S8 depth the title reads as A8R8G8B8 colors, or colors it reuses as depth, are converted on the GPU without the stencil, which reads as zero; 16-bit depth is not shared with color.
- Vertex arrays and textures are copied to the GPU again only when bJIT reports writes to their pages, and vertex arrays that stay unchanged are kept in GPU buffers. bJIT marks the pages each of the game's stores writes, so asking costs no system call, the same on Windows and Linux.
- Pipelines no earlier run used are built in the background while their draws use general shaders, which interpret the NV2A state at run time, linked from graphics pipeline libraries. On drivers without fast-linking graphics pipeline libraries, those draws wait for their pipelines instead. Pipelines of earlier runs are built before their draws.
- bRunner runs both releases of BLACK, the USA's and the European one, which tells apart by its header. It names the game's functions and data by their addresses in the USA release; the European release has the same code, moved by a fixed amount past a point in each section, so each address maps to it by rule.
- The game counts its time in console frames. bRunner gives its timer a step of real time, capped at the console's, and the frames the display paces, and adjusts what the game counts per frame so that physics, debris, sounds, weapons and movement keep the console's speed at any frame rate (`BRUNNER_CONSOLE_TIMING=1` keeps the console's timing). It also skips a wait the loader adds for nothing and shortens the profile messages' hold. These fixes check the game's code where they change it, and are left out where it differs.
- There is no OpenGL backend yet, so a system without Vulkan 1.1 and the extensions below runs the game without rendering.
- The Windows build, cross-compiled from Linux, runs the game under Wine, which serves only as a test harness; it has not been run on Windows itself yet.

## Building

```sh
git submodule update --init --recursive
cmake --preset linux-release
cmake --build --preset linux-release
ctest --preset linux-release
```

To build for Windows from Linux, with clang-cl, lld-link and the Windows SDK and CRT that [xwin](https://github.com/Jake-Shadle/xwin) splats, where `ctest` runs the tests under Wine when it is installed:

```sh
XWIN_ROOT=<xwin splat output> cmake --preset windows-cross
cmake --build --preset windows-cross
ctest --preset windows-cross
```

bJIT and bKRNL are built as shared libraries, `libbjit.so` and `libbkrnl.so` on Linux and `bJIT.dll` and `bKRNL.dll` on Windows, which bRunner loads from its own folder: copy them with it.

Needs CMake 3.25, Ninja and GCC 14 or newer. SDL3, the Khronos headers, safetyhook and libhat are submodules; on Linux, SDL3 needs the X11 or Wayland development headers to open a window. Vulkan needs, at run time and not the SDK, a Vulkan 1.1 driver with dynamic rendering, synchronization2, timeline semaphores and extended dynamic state 1 and 2, the extensions Vulkan 1.2 and 1.3 made core. It uses graphics pipeline libraries with fast linking where the driver has them.

## Running

```sh
out/build/linux-release/bin/brunner [path to BLACK's default.xbe]
```

On Windows the executable is `bRunner.exe`.

Use your own copy of the game. Without a path, it runs the `default.xbe` beside the executable, with the disc's files around it. It opens a window, or renders offscreen where there is no display. If the game reaches something not implemented yet, it stops and reports where. It plays the title's sound on the default audio device. `--storage <folder>` puts the console's hard disk elsewhere than the user data folder. `BRUNNER_VULKAN_VALIDATION=1` turns on the Vulkan validation layer where it is installed.

For testing and profiling:
- `BRUNNER_SKIP_FILMS=1` skips the front end's films, all but the menus' backgrounds. It works the way pressing a button does, so a run reaches gameplay in under a minute.
- `BRUNNER_FALLBACK_SHADERS=always` draws everything with the general shaders, to check them against the specialized ones; `0` turns them off.
- `BRUNNER_PUSH_DESCRIPTORS=0` has draws allocate descriptor sets, as on devices without `VK_KHR_push_descriptor`, instead of pushing their descriptors.
- `BRUNNER_WRITE_TRACKING=0` turns off write tracking, so that textures are hashed and vertices streamed as they are without it.
- `BRUNNER_UNCAPPED=1` lets the game's frames go without waiting for vertical blanks, and presents without vertical sync where the driver can, to measure how fast it runs. The game's own timing is left as it is, so it runs faster than it should.
- `BRUNNER_GPU_THREADS` sets the threads the graphics work on apart from the game's: `2` gives the NV2A layer and the renderer one each, `1` one for both, and `0` none, decoding and rendering on the game's own thread as each draw is made. By default it is `2` on processors that run six threads or more at once, and `1` below.
- `BRUNNER_TITLE_ADDRESSING=based` places the game's memory in a 4 GB block of its own, as bJIT does where the game's own addresses are taken, such as under Wine; `identity` requires its own addresses. Based addressing costs some speed, so it is used only where needed.
- `BRUNNER_LOG` shows more of what bJIT and bKRNL do, on standard error and in color on a terminal, as a comma-separated list: `jit` for the blocks translated, `magnum` for what bJIT's optimizer did to them, `drops` for translations dropped, `links` for exits linked, which are many; `threads`, `memory`, `files` and `sections` for what the game asks the kernel for; or `bjit`, `bkrnl` and `all`. The game's debug output and the kernel's warnings always show. The rest costs a check where bJIT translates and links and where the game calls the kernel, so only debug builds have it by default: configure with `-DBJIT_LOGGING=ON` and `-DBKRNL_LOGGING=ON` to have it in a release build.
- `BRUNNER_MAGNUM=1` has Magnum, bJIT's optimizer, rewrite blocks as they are first translated, and `BRUNNER_MAGNUM=background` only the hot ones, on a thread of its own while the game runs; either reports at exit what it rewrote.
- `BRUNNER_PERF_MAP=1` writes a map of the translated code to `/tmp/perf-<pid>.map` on Linux, so that profilers can name the title's code.

## License

GPLv3, see [LICENSE](LICENSE). bJIT, bKRNL and libhat are MIT licensed, SDL3 is zlib licensed, safetyhook is under the Boost Software License, and the Khronos headers are Apache-2.0 or MIT.

Read [AGENTS.md](AGENTS.md) and [CONVENTIONS.md](CONVENTIONS.md) before contributing.
