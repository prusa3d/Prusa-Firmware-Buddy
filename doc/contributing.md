# Contribution Guidelines

## Git

### Merging: Use rebase whenever possible

The goal is to have a simple and linear git history.
It is not always possible; for example when merging master into private.
In such cases, it is ok to use git-merge.

### Commit: Atomicity

A commit should be a single complete unit of work.
Every commit should be buildable and follow the rules in this document.

### Commit: Message

- Commit message comprises a subject and an optional body (separated by an empty line).
- Commit message is written in English.
- Subject uses the imperative mood.
- Subject starts with a capital letter and does not end with a period.
- When a commit is relevant to some subset/module of the project (most of the time), use it as a prefix of the subject as follows:
  ```
  metrics: Add support for syslog
  ```
  or
  ```
  gui: Add touch support
  ```
- Write the module in lowercase
- Limit the subject to 72 letters.
- Wrap the body to 72 letters per line.
- Put an issue tracker reference (PD-xxxx) at the end of the body if you have one. Do not put it in the subject line.

## Formatting & Code Organization

### Formatting

All the source code in this repository is automatically formatted:

- C/C++ files using [clang-format](https://clang.llvm.org/docs/ClangFormat.html),
- Python files using [yapf](https://github.com/google/yapf),
- and CMake files using [cmake-format](https://github.com/cheshirekow/cmake_format).

Running `./utils/bootstrap.py` installs the [prek](https://github.com/j178/prek) Git hooks for you, so all your future commits will be formatted appropriately. Our build server automatically rejects improperly formatted pull requests. To run the checks manually, use `prek run -c .pre-commit-config.yaml`. The `-c .pre-commit-config.yaml` flag pins prek to the root config so it does not descend into the nested configs of vendored libraries under `lib/`; bootstrap bakes the same flag into the installed hook.

### Files: Include Guards
Use the `#pragma once` as a file guard.
Do not use the `#ifdef FILE_X`, `#define FILE_X`, `#endif` pattern.

### Files: Includes

- Include a header next to the including file (its own header, private
  headers) with `#include "x.hpp"`.
- Include module headers with `#include <module/x.hpp>`, even from inside the
  same module.
- Do not rely on a bare `#include <x.hpp>` being found through a global include
  directory - a same-named header elsewhere on the include path can be picked
  up instead.
- Never include through `../`.
- Include what you use, e.g. `<option/has_x.h>` for every `HAS_X()` you test.

### Files: Author & Copyright

Do not add file headers with author/creation time/copyright, etc.
Those data are already stored in the commit, and we don't want to duplicate them.

This does not apply to 3rd party code in our repository.

### Files: Doxygen Header

Start every new source file with a bare `/// @file` line (before `#pragma once`
in headers). Do not add the file name or anything else to it.

### Code Style: C/C++ Naming Conventions

- Types & Classes are in `PascalCase`.
- Global constants in `SCREAMING_CASE`
- Variables (local, class, etc), class-level constants, `enum class` items, non-type template parameters, methods and namespaces are in `snake_case`.
- File names are in `snake_case.cpp` (even if the only thing the file contains is a class named in `PascalCase`).
- Types never end with a `'_t'`.
- Do not use a leading underscore or the `m_` prefix.
- New code follows these conventions even in files that use a different legacy style.
- Put the unit into the name of a physical quantity: `timeout_ms`, `delay_s`, `length_mm`.
  If a strong type carrying the unit is available, prefer it over a plain number.

### Code Style: Coding Conventions
- (recommendation) Prefer using anonymous namespaces instead of `static` cpp members.

### Code Style: Feature Options

- Condition code on a capability (`#if HAS_NOZZLE_CLEANER()`), not on a printer
  model. If no option expresses the intent, introduce one.
- Feature options are function-like macros (`#define HAS_X() 1`), tested with
  `#if HAS_X()`. Do not use `#ifdef` or `defined()` for them.
- End every `#if`/`#elif` chain over printers or variants with
  `#else` + `#error`, so that a new configuration fails to compile.
- Compile out a missing feature completely - definitions, members, enum values,
  config store items, menu items - not just the call site.
- Exclude source files of a missing feature in CMake rather than wrapping
  their whole content in `#if`.

### Code Style: Switching on Enums

- Do not use `default:` in a `switch` over an `enum class`; list every item, so
  that the compiler reports a newly added one. Put `bsod_unreachable()` after the
  `switch` to catch invalid values.
- Exception: enums loaded from the config store or other external input must
  fall back to a safe value instead of a BSOD - an unknown value can come from a
  different firmware version.

## Documentation

### Documentation: API

API documentation goes to the declaration (header file), using doxygen syntax.
Prefer `///` over `/** */` variant. This includes whatever the user of the API
might need to know - invariants, corner cases, error conditions, intended uses.
No need to overdo on the formal part of doxygen - eg. there's no need to fill in
`@return` for a `bool is_enabled() const` method, since the meaning of it is
obvious.

### Documentation: Comments

Implementation details can be documented as inline comments inside the relevant
code.

Do not restate what the code already says. If a comment is needed to make code
readable, first try rewriting the code so the comment is not needed.

Reserve comments for intent the code cannot carry: rationale, trade-offs,
constraints, workarounds.

Comments tend to rot as the codebase evolves. A comment that contradicts the
code is worse than no comment. Avoid referring to aspects of the source code
that are likely to change: identifiers, file names, line numbers, etc.
When you change code, update or delete the comments around it.

Write for a reader who has never seen any other version of the code.
It is always now and history is in the version control system.
A comment says what is, not what changed.

Be terse if possible.

### Documentation: G-Code command
 - Use following format and syntax
```
/**
*### [G|M]<number>: <Description><web link to RepRap wiki> (no space between * and ### . Header size)
*
*#### Usage  (no space between * and #### . Sub-header size)
*
* G<number> [ <parameter 1> | <parameter 2> | ... | <parameter n> ] (four spaces between *  and [G|M] to format a code)
*
*#### Parameters (no space between * and #### . Sub-header size)
*
* - '<parameter 1' - <description parameter 1> (one space between * and -)
*
*    -  '<param. value>' -  <description param.value>
*
*#### Examples
*
*    [G|M]<number> <parameter 1><param. value> ; <Description of this example gcode> (four spaces between *  and [G|M] to format a code)
*
*/
```

 - Example G-Code documentation

```
/**
 *### G27: Park the nozzle <a href="https://reprap.org/wiki/G-code#G27:_Park_toolhead">G27: Park toolhead</a>
 *
 *#### Usage
 *
 * G27 [ X | Y | Z | P ]
 *
 *#### Parameters
 *
 * - `X` - X park position
 * - `Y` - Y park position
 * - `Z` - Z park position
 * - `P` - [value] Z action
 *   - `0` - (Default) Relative raise by NOZZLE_PARK_Z_RAISE_MIN before XY parking
 *   - `1` - Absolute move to NOZZLE_PARK_POINT.z before XY parking. This may move the nozzle down, so use with caution!
 *   - `2` - Relative raise by NOZZLE_PARK_POINT.z before XY parking.
 * - 'W' - [value] Pre-defined positions. Usable only if X, Y and Z are not present as they override pre-defined behaviour. Positions defined in configuration via NOZZLE_PARK_POINT, WASTEBIN_POINT and AXIS_LOAD_POS. WASTEBIN is replaced by PARK in case it is not defined (currently defined only for iX).
 *   - `0` - Predefined park position
 *   - `1` - Predefined purge position
 *   - `2` - Predefined load position
 */
```
