# C++ conventions

Use C++23 for bRunner.

| Construct | Convention | Example |
| --- | --- | --- |
| Namespace | Lowercase letters, no separators within a name | `runner` |
| Class, struct, enum | PascalCase | `TitleThread`, `HUDRenderer` |
| Freestanding function with a plain, unqualified name declared directly in the global namespace | PascalCase | `::bRunnerLoad` |
| Free function in a named or anonymous namespace, including helpers with internal linkage | camelCase | `runner::registerGuestCallback`, `findSymbol` |
| Member function, including static member functions | camelCase | `registerHook`, `getUUID` |
| Public data member, including static members and function-pointer fields | PascalCase | `ImageSHA1`, `RegisterHook` |
| Non-public instance data | `m_` followed by PascalCase | `m_ThreadID` |
| Non-public static members and internal variables with static storage | `s_` followed by PascalCase | `s_ActiveHUD` |
| `constexpr` variable, at any scope: namespace, class, function or template | PascalCase, without `s_` | `MaxQueuedFrames`, `PushBufferSize` |
| Preprocessor macro, including include guards and build definitions | SCREAMING_SNAKE_CASE | `RUNNER_HASH_X86`, `THIS_IS_A_DEFINE` |

A `constexpr` variable is named in PascalCase wherever it is declared, as a value fixed at compile time, rather than by the rules for its scope.

Reserve PascalCase function names for plain freestanding functions in the global namespace. Determine scope at the declaration, even when a call site uses an unqualified name. Constructors, destructors, operators and externally mandated entry point spellings retain their language or ABI names.


Keep acronyms fully uppercase wherever they appear in identifiers and filenames. Examples include API, ABI, UUID, ID, HUD, GPU, DXR and FSR. Namespace names retain their lowercase spelling. Numeronyms are not acronyms: write them as words, as `I18n` and `L10n`. Preserve externally specified spellings in third-party interfaces, serialized keys and generated code.

## JSON

Use lowercase `snake_case` for project-defined JSON property names, including acronyms. For example, use `always_active` and `image_sha1`. Preserve published field names when reading existing schemas and follow the required spelling in third-party schemas.

## Organization

Executables follow the platform: lowercase words joined by hyphens on Linux, as `brunner`, and the project's casing on Windows, as `bRunner.exe`. Libraries keep the project's casing on every platform: `libbRunnerCore.so`, `bRunnerCore.dll`.

Design around objects with clear responsibilities and ownership. Keep invariants, resource lifetimes and cleanup with the class that owns the state. Group related types in feature subfolders. Split independently changing responsibilities into separate files.

Name a class for its role. A class that owns or manages things of a kind is named for what it does with them, as `HookManager` or `BindingTable`, not as their plural (`Hooks`, `Bindings`). Plural names suit a bundle of values that together describe one thing, as `Settings`, `Statistics` or `TranslationOptions`.

Name C++ files after the principal type or responsibility using PascalCase and the extensions `.hpp` and `.cpp`. For example, a title thread table belongs in `src/threads/ThreadTable.hpp` and `ThreadTable.cpp`. Put declarations in the header and implementation in the source. Keep exported entry points small and delegate stateful work to the owning objects.

Code written once for each architecture or platform goes in a subfolder named for it, under the feature's folder, with the same file names in each, never in a suffix or behind `#ifdef`s: `src/platform/posix/Restart.cpp`, not `RestartPOSIX.cpp` or an `#ifdef` around each system's code. What every system shares stays in the feature's folder. Architectures are named `i386` (the title's), `amd64`, `aarch64` and `aarch32`; platforms `posix`, `windows` and `android`, which takes posix's file where it has none of its own. `#ifdef`s remain for a line or two, and for what differs by compiler.

## Game memory layouts

Model game state with named types. Put verified game globals on their owning type, for example `Game::CurrentDifficulty` for a public field. Represent object fields with fixed-width members, 32-bit pointer fields (`bjit::Pointer32`) and explicit padding. Keep address calculations inside the layout or ABI adapter that owns them. Call sites should use the named field or accessor.

Where original symbols are missing, use a descriptive name supported by observed behavior. Leave unknown regions as padding. Record the executable revision or evidence for inferred layouts, and check field offsets and structure sizes at compile time where known.

## Game functions

Always refer to a game function by a named symbol. Give each function that code calls, replaces or looks up a descriptive name, define it once with the evidence for it, and use that name instead of a raw address or `sub_XXXXXXXX`.

## Building

Compile with 80% of the machine's processor cores, rounded down and at least one, so that the rest of the machine stays responsive: for example `cmake --build <build directory> -j $(( $(nproc) * 4 / 5 ))`.

## Formatting

Format project C and C++ sources with clang-format 23.1.5 and the repository’s `.clang-format`. Run `bash tools/format.sh --write` to format the working tree and `bash tools/format.sh --check` to run the same check as CI.

Separate adjacent definition blocks, including struct and class definitions, with one blank line. The shared clang-format preset enforces this spacing.

A braced list sits on one line, or is a full block: the opening brace ends the line, the elements follow indented one level, and the closing brace starts its own line. It never begins on one line and goes on aligned under it. With `ColumnLimit: 0` clang-format keeps the breaks it is given, so this is kept by hand. A trailing comma after the last element makes clang-format put each element on its own line; leave it out where the elements are rows, as in a lookup table.

Do not chain the conditional operator (`a ? x : b ? y : z`): clang-format always breaks such a chain across aligned lines. Choose among more than two with an `if`/`else if` chain, a `switch` or a function of its own; a single `? :` is fine. Nor make one operand of `? :` a lambda or anything else that spans lines: name it first.

## Logs

Logs are for someone reading a terminal or a log file to find what happened, not prose addressed to a reader. The documentation style of comments does not apply to them.

- Start with the subsystem as a lowercase tag, `vulkan:` or `[bKRNL file]`, then the event or state in as few words as carry it: `vulkan: HDR10 available`, not `vulkan: the window can show HDR10`.
- Name things by their technical names, not by descriptions of them: `title mapped at native addresses`, not `title memory: at its own addresses`.
- Put values as `name value` or `name=value` pairs, units included, after the event: `thread 24 started at 0x000259CB, stack 64 KB`.
- No full sentences, no articles or possessives that carry nothing, no explanations of why the event matters, no addressing the user.
- A warning or error says what failed and on what, then the cause where it is known: `mods: my-mod: load failed: missing symbol Foo`.
- Keep one event per line, and wording stable, so that lines can be searched and compared between runs.

## File references in agent sessions

When an agent or session message refers to a file, folder or line, write it as a Markdown link with a path relative to the repository root, so it opens from the editor: `[Main.cpp](src/Main.cpp)`, `[Main.cpp:20](src/Main.cpp#L20)`, `[Main.cpp:20-27](src/Main.cpp#L20-L27)`, `[src/](src/)`. Do not use backticks or HTML tags in place of a link. Name a file outside the repository by its complete absolute path.

## Commits

Author commits as `contact@raony.dev`.
