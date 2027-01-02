# Agent guidance

> Document only information a future session needs that is not readily discoverable from
> the code. Edit existing guidance before adding more. Do not move redundant prose into
> another document merely to keep this file short.

## Goals and conventions

### Goals

- Aim for pixel-for-pixel compatibility over time with the original AVS. Favor
  compatibility, research, and experimentation over shortcuts. Reference:
  `vis_avs-2.81d.dll`, SHA-256
  `49327419d653798268a18f3cb677a02151b858a469367a0e41109c36f0ed1eab`.
- Keep the public API minimal and simple. Before 1.0, improving its design takes
  precedence over preserving API compatibility.
- Performance is central to this software renderer. Continue optimization,
  vectorization, and SIMD work.
- Target Linux and Windows 64-bit, with a best-effort legacy 32-bit Winamp plugin.
- Backward-incompatible improvements belong to modern presets through effect versioning.
  Legacy presets must retain their original rendering behavior.

### Conventions

- **Documentation:** _only_ the maintainer writes project copy, including README text,
    API documentation and doc comments. Agents may leave placeholders with content
    hints.
- **C++:** C++14 is the supported baseline. The C++17 filesystem implementation in
    `avs/vis_avs/files.cpp` is future-use work, not permission to use C++17 elsewhere.
    Prefer RAII and explicit ownership. Compile-time programming is encouraged;
    localize infrastructure complexity to keep effects and APIs simple.
- **Exceptions:** avoid them if at all possible. Any use needs strong justification,
    such as accommodating `nlohmann::json`. Confine throwing operations and their
    handlers to the smallest necessary subsection.
- **Rust:** minimize dependencies, check `cargo tree`; production code must be
    panic-free. Tests may panic. Keep Clippy happy.
- **Boundaries:** consumers, including C++ and Rust wrappers, access the library only
    through its public C API. Co-location is for build convenience, not access to
    internals. The legacy Winamp plugin is object-coupled to the common core, not
    API-coupled; see `CMakeLists.txt`.
- **Vendoring:** keep sources close to upstream. Every local change needs a patch
    registered in `../vis_avs_tooling/update_3rdparty_deps.py`. Maintain sources,
    licenses, and patch lists there; run the updater from this repository's root. Do
    not incidentally reformat vendored code.
- **Testing:** favor meaningful internal rendering-engine module contracts over tests of
    incidental implementation details. `webtest/` is the LLM-generated, substantially
    developed legacy/new rendering comparison harness, including careful PRNG
    alignment. Compare frame sequences, not only isolated frames. See
    `webtest/README.md` for operation.

### Building

Run builds with `.ci/tasks.sh` which contains a few scenarios for building and testing.
For a quick build do `.ci/tasks.sh build-linux64`. Check other targets only from time
to time. If you must compile with your own commands, use nproc - 1 cores, so the builds
are faster.

### Committing

Agents must not commit themselves without explicit request from maintainer.

When committing use one of the existing tag prefixes, discoverable through
  git log --oneline | rg '\[\w+\]' -o | sort | uniq -c | sort -rh
which also shows usage (don't use rarely-used tags without very good reason).

Ideally keep summary line below 60chars, wrap body lines to 70chars.

Levels of git-trailers should describe the maintainer's contribution and review.
If committing yourself and not already instructed, ask which level is appropriate.

| Trailer | Meaning |
| --- | --- |
| None | Maintainer authored roughly 90% or more. |
| `LLM-Assisted: <model-id>` | Mostly LLM-authored; maintainer has personally read all of it. |
| `LLM-Authored: <model-id>` | Maintainer has not personally read and verified every line. |

Record the model used if possible, not strictly required. Agent review cannot substitute
for maintainer review. `LLM-Authored` commits use author `LLM <llm>`; other commits use
the maintainer's normal author identity. Retain the actual committer identity.

## Direction

> Maintain this section by replacement, not accumulation. Before finishing work, remove
> entries completed or superseded by that work, and shorten partially completed entries
> to what remains. Do not retain completed items, session summaries, or implementation
> history. Add an item only if it changes what a future session should do or avoid. Do
> not invent follow-up work to replace removed items. If nothing remains under a
> heading, remove the heading.

- Text: prioritize fonts, size and placement over hinting; use the frozen reference in
  `experiments/text-baseline/`. User-selectable legacy code pages are deferred.
- Validate Winamp rendering/display compatibility: broaden Convolution coverage beyond
  `../presets/convolution.avs`, align Texer2 audio before judging pixel differences, and
  exercise the Windows display paths on real DirectDraw hardware.
- Beat detection: Add real tempo/phase tracking in a separate new detector mode while
  preserving the legacy detector. Allow richer, confidence-qualified results without
  fixing event categories prematurely or assuming known meter/bar phase. Plan for
  runtime method selection.
- Validate WASAPI loopback capture on Windows: silence, device selection, startup and
  shutdown, and endpoint loss/recovery. Runtime capture remains untested.
- Design and establish module-level unit/functional testing. No framework is
  established; its design remains undecided.
- Add new blendmodes to the generic list of blendmodes available in many effects:
    divide, overlay, screen, darken, lighten, color_dodge, color_burn, hard_light,
    soft_light, ... (Photoshop/GIMP as reference?)
- Add alpha channel support: Use pixel_format.h to enable ARGB_8 format. Port every
  effect & blendmode to support it.