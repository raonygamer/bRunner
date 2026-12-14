# Instruction-level debugging in bRunner

Launch bRunner with `--debugger` to instrument guest instructions. The [bJIT debugger](../vendor/bJIT/README.md#instruction-debugger) is available through `runner.Machine->GetDebugger()` before the runtime starts. Leave the flag off for ordinary play and performance measurements. The debugger skips Magnum and translation rules and increases code size.

With bFoundry and the separate renderer thread (`--gpu-threads=2`), press F6 to stop, or open CPU in F7 while the title runs. The inspector runs on the window thread. Its draw list goes to the renderer independently of the title, so it stays interactive even during a stop inside a game drawing function. The renderer keeps the last completed game image on the GPU. Drag or dock the inspector windows over it, or press Space to hide them and keep stepping. F5 resumes all guest threads. F7 or Escape resumes and returns to the previous view.

The ordinary F7 scene runs on the title thread. Use an independent host thread for blocking waits. bRunner closes the session after the title stops, before runtime destructors call back into the guest.

## Local client

The [Python client](../tools/debug-client.py) talks to bFoundry on 127.0.0.1. The endpoint is disabled by default. Choose an unused port and generate a fresh token. For read-only access omit `--debug-write`. For ordinary play with counters and scene controls omit `--debugger`.

```sh
export BRUNNER_DEBUG_TOKEN="$(python3 -c 'import secrets; print(secrets.token_hex(32))')"
out/build/linux-release/bin/brunner.sh --debugger --gpu-threads=2 --debug-http=8765 --debug-write &
```

After the listener starts, in the same shell, inspect the guest threads. Substitute the ID of a guest thread executing title code for 3.

```sh
python3 tools/debug-client.py --port 8765 status
python3 tools/debug-client.py --port 8765 threads
python3 tools/debug-client.py --port 8765 --wait pause thread=3
python3 tools/debug-client.py --port 8765 --wait step thread=3
python3 tools/debug-client.py --port 8765 resume
```

The window and the client share the same debugger. Both can release a stop, even while the guest is parked inside the F7 scene. The [command reference](../packages/bFoundry/docs/debug-http.md) covers breakpoints, settings, telemetry, scene experiments, timeouts and failure handling.

## Example session

1. Launch bRunner with `--debugger` and set a breakpoint at the start of a guest function. Restrict it to the title thread if several threads call that function.
2. Run to the breakpoint. The debugger shows the instruction about to execute and the registers it will read. Choose whether to park the remaining guest threads.
3. Step through a calculation. For a vector add, inspect both XMM operands, step once, and compare the resulting lanes. Follow the next store with a memory watch.
4. To follow a longer sequence, set a rate in guest instructions per second. Return to full speed on leaving the function or on request.

## Integration checks

Use a separate test profile at the title screen with no other debugger clients. Run `python3 tests/DebugHTTP.py --port 8765` against a read-only listener to check authentication, request validation, catalog reads and write denials. For an instance launched with `--debugger --debug-write --debug-http=8765`, add `--exercise-thread 3`, substituting the current guest title thread ID. The test parks all threads, reads registers and code, checks that a frame request times out, adds and removes a scoped breakpoint, steps once and resumes. It requires a running session with no previously set breakpoints.

## Responsibilities

| Component | Responsibility |
| --- | --- |
| bRunner | Parse the launch flag, enable debugging before translation starts, and keep window events and debugger controls responsive while the title is paused. |
| bJIT | Preserve guest instruction boundaries, park and resume guest threads, implement stepping and breakpoints, and expose consistent snapshots of stopped threads. |
| bFoundry | Provide the F7 workspace, independent inspector, game-specific tools and opt-in HTTP listener. |
| bKRNL | Retain ownership of Xbox thread suspension, kernel waits and wakeups. Debugger pauses must leave the game's suspension counts intact. |

## Execution control

bJIT links translated blocks directly. A tight guest loop can therefore run without visiting the dispatcher. In debugger mode, emit a check before each original guest instruction, including instructions reached through linked branches, calls and returns. Keep guest flags and register values intact across the check. In ordinary runs, emit no debugger checks and allocate no debugger state.

Start with translations that preserve every guest instruction boundary. Disable Magnum rewrites and multi-instruction translation rules in this mode wherever they would hide intermediate state. Running the resulting native code still uses the JIT.

| Control | Behavior |
| --- | --- |
| Pause thread | Park the selected thread at its next guest instruction boundary and acknowledge the stop. |
| Pause all | Request a stop on every guest thread. Show outstanding requests and threads inside host calls or kernel waits until each reaches a safe boundary. |
| Resume | Release the selected thread or all debugger-paused threads. Leave independent kernel waits and suspensions in effect. |
| Step into | Execute one original instruction. Stop at the actual successor, following a taken branch or guest call. |
| Step over | For a call, stop when execution returns to its continuation at the original call depth. Otherwise step once. |
| Step out | Run until the current guest call returns. Honor intervening breakpoints, faults and thread exit. |
| Slow execution | Pace the selected thread against a monotonic clock with an adjustable instruction rate. Reset the pacing deadline on resume so a pause cannot cause a burst of execution. |

Represent a host binding as a visible transition. A thread blocked inside one may need another thread to make progress. Show that dependency when known and allow the user to resume the other thread. Avoid forcibly suspending host threads that may hold locks. Shutdown must wake parked threads.

## Live inspection

Show the selected thread's guest EIP, disassembly, general registers, EFLAGS, XMM lanes and stack. Highlight changes after each step. Capture x87 and MMX state explicitly where supported. Mark unavailable state clearly.

Copy the snapshot while the thread is stopped. bJIT's instruction context is borrowed for the duration of a hook. The UI must never retain references into it. If other threads are running, label shared memory as live. The debugger must accept commands even when the title produces no new frames.

## First checks

- Step through a linked loop, a taken branch and a nested guest call. Verify the next EIP, flags and register values against a short known instruction sequence.
- Pause two threads, step one and verify that the other stays parked. Repeat with a thread waiting in the kernel, then quit while paused.
- Break immediately before and after a memory write. Verify the watched value and ensure resuming from the breakpoint executes the instruction exactly once.
- Compare ordinary translations with the existing release path to verify that leaving the flag off adds no per-instruction work.

## Delivery order

1. Make F7 usable at full size, release the pointer reliably, and let both the overlay and mods visit options and control the game.
2. Add opt-in bJIT execution control with guest thread snapshots, breakpoints and forward stepping. Keep ordinary translations free of debugger checks.
3. Integrate the inspector with bFoundry. Show decoded instructions and stopped registers, code blocks, rule and hook ownership, and controls gated by what each owner can change safely. Give host process and thread usage a separate view. Report the game's heaps separately from host resident memory.
4. Inspect physics updates, contacts and ragdolls in a running mission.
5. Manipulate scene objects through the title's own lifecycle, including placement, creation and removal.
6. Build a repeatable flat test scene for collision and object experiments.
7. Drive the same operations through an opt-in local HTTP interface. Bind only to loopback, authenticate requests and require an explicit grant for changes. A client must be able to inspect and resume a parked guest without waiting for another title frame.

The C++ operations belong to the layer owning the state. Both F7 and automation are callers. F7 settings and title controls are documented in [the overlay guide](../packages/bFoundry/docs/debug-overlay.md).

## Translation review queue

Open function `0x00011000` in F7 → Functions. Compare the i386 and AMD64 columns with the T1 and T2 diffs.

1. **Page tracking at `0x00011034`.** A successful `movaps [eax], xmm0` writes 16 aligned bytes. The last possible start within a 4 KiB page is offset `0xFF0`. Review [ToPages and MarkPages](../vendor/bJIT/bJIT/src/translate/amd64/Translator.cpp) for a single post-store mark when the instruction guarantees alignment. Preserve fault behavior, unaligned writes and [gathered spans](../vendor/bJIT/bJIT/src/translate/WritePlan.hpp) that can touch two pages. Test both sides of a page boundary with and without BMI2.
2. **Stack round trip at `0x00011027` and `0x0001102F`.** The store and reload of XMM0 through `[esp+0x10]` already appear in the guest. Check [stack forwarding](../vendor/bJIT/bJIT/src/magnum/amd64/StackForwarding.cpp) for redundant reloads separately from host register spills. Verify aliasing, observable stack writes and hook or debugger boundaries before eliminating either operation. Compare emitted instructions and execution time.
