# import-miner

Lists every import in a codebase: which file imports what, and on which line. Use it to see where a project uses its libraries.

- **Fast:** all 100,000 imports of Apache Kafka in about a second. It is a small C program built on [tree-sitter](https://tree-sitter.github.io).
- **Offline and discreet:** it uses no network and writes only the imports, never other source code.
- **15 languages:** Java, Scala, Kotlin, Python, JavaScript, TypeScript, Vue, Svelte, Go, C#, Rust, Ruby, PHP, C and C++.

## Quick start

    make
    build/native/import-miner path/to/project results

`results/<project>-imports.csv` then looks like this:

```csv
file,language,import,kind,names,line
src/App.java,java,org.junit.Assert.assertEquals,static,,3
web/main.ts,typescript,react,normal,useState;useEffect,1
tools/run.py,python,logging,normal,,17
```

It is also a [Voyager](https://github.com/dxworks/voyager) instrument: `scripts/package.sh` builds the zip, with `instrument.yml` (Voyager 1) and `instrument.v2.yml` (Voyager 2) inside.

## Usage

    import-miner <target> <output folder> [threads]

- A target with a `.git` is one project. Otherwise every visible subfolder is one project, or the target itself when it has none.
- Each project gives `<project>-imports.csv`. Files of an earlier run (`*-imports.csv` and the report) are removed first.
- Only imports are written, never other source code. Nothing goes over the network.
- Exit code: 0 done, 1 wrong target or results not written, 2 wrong arguments. Problem files do not stop the run.

## `<project>-imports.csv`

UTF-8, comma separated, quoted where needed, `\n` line ends. Rows are sorted by file (byte order), then by place in the file.

| Column | Content |
|---|---|
| `file` | path inside the project, with `/` |
| `language` | `java scala kotlin python javascript typescript go csharp rust ruby php c cpp` (Vue and Svelte: the language of the script) |
| `import` | full imported name, without wildcard or alias: `import static a.B.c` gives `a.B.c`, `import a.b.*` gives `a.b`. Grouped imports (Rust, Scala, PHP, Go) give one row per name |
| `kind` | see below |
| `names` | what is taken from the module, separated by `;`: JS `import d, {a, b as c} from 'x'` gives `default;a;b`, Python `from x import a` gives `a`. `*` means everything. Empty when the language puts the name in `import`, or nothing is named |
| `line` | line of the statement, or of the name in a grouped import |

| `kind` | Meaning |
|---|---|
| `normal` | everything not listed below, also `require('x')` |
| `wildcard` | all names: `a.b.*`, `from x import *`, `import * as x`, Go `. "x"` |
| `static` | a member instead of a type: Java `import static`, C# `using static`, PHP `use function` and `use const` |
| `type` | TypeScript only: used for types, gone at run time |
| `re-export` | passed on to others: JS `export ... from`, Rust `pub use`, Scala `export` |
| `dynamic` | loaded while running: `import('x')`, `require.resolve`, `importlib.import_module('x')`, `__import__`, Ruby `autoload` |
| `relative` | a file named by path: C `#include "x.h"`, Ruby `require_relative`, PHP `include` and `require` |
| `system` | C and C++ `#include <x.h>` |

JS `./x` and Python `.x` keep their dots in `import`, so their kind is `normal`. A C library can also be included with quotes.

## `import-miner-report.csv`

Everything that may be missing from the results: `project,path,problem,detail`.

| `problem` | Meaning |
|---|---|
| `syntax_errors` | the parser did not understand part of the file; imports in that part may be missing |
| `unreadable`, `binary`, `too_large` (64 MB), `timeout` (60 s) | the file was not used |
| `skipped_folder` | see below |
| `outside_projects` | a source file next to the project folders |

## Skipped folders

- Always: `.git .hg .svn node_modules bower_components site-packages __pycache__ .gradle .venv .tox`
- `vendor` next to `go.mod`, `composer.json` or `Cargo.toml`; `target` next to `pom.xml`, `Cargo.toml` or `build.sbt`
- `build` next to `build.gradle(.kts)`; `dist` next to `package.json`; `bin` and `obj` next to a `.csproj`

Symbolic links are not followed, except for the project folders themselves.

## Not covered

- Imports computed at run time (`require(name)`, `#include MACRO`), AMD `define([...])`, and libraries used without an import (reflection, full names in code, `/// <reference>`).
- Java `module-info` (`requires`), C# `extern alias` and aliases of tuples.
- Files without a known extension, notebooks, Blade directives, Razor (`.cshtml`, `.razor`), Groovy, Objective-C.
- Template files that are not valid code, such as Java archetypes with `package ${package};`, can lose the import after the bad line. They are in the report.

## Build and test

    make          # build/native/import-miner; needs a C compiler
    make test     # fixtures in tests/fixtures against tests/expected; needs Python 3
    make dist     # binaries for macOS, Linux (static) and Windows; needs zig
    scripts/package.sh 1.0.0    # build/import-miner-voyager.zip

`tests/compare.py` counts the imports of real repositories in a second, independent way and lists every difference.

`vendor/` holds tree-sitter and the grammars, copied from [codebase-memory-mcp](https://github.com/DeusData/codebase-memory-mcp) at the commit in `vendor/CBM_COMMIT`. `scripts/vendor.sh <clone> [commit]` refreshes it.

## License

[Apache-2.0](LICENSE). The import rules started from codebase-memory-mcp's `extract_imports.c`. It, tree-sitter and the grammars are MIT licensed; their notices are in `vendor/`.
