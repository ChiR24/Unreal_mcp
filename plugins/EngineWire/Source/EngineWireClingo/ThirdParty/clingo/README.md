# clingo 5.8.3

The answer set solver of the Potassco project (https://potassco.org/clingo), MIT licensed (LICENSE.md; clasp and
libpotassco carry their own MIT notices, the header-only libraries under third_party theirs).

Taken from the release source archive `clingo-5.8.3.tar.gz` (sha256
28778784f8f4e8d842a027ceabc8afd3493d0ce49494c8a7dfe960a7556be0e9), library sources only: clasp, libpotassco,
libgringo, libclingo, libreify and the headers they include. No applications, tests, examples or scripting bindings.

The EngineWireClingo module builds it, as upstream builds it (exceptions, RTTI, one translation unit per file); its
users include only `libclingo/clingo.h`, whose functions it exports (`CLINGO_BUILD_LIBRARY`).

Changes from upstream:

- For Win64, use the container's pointer type instead of the deprecated allocator member, initialize the solver
  iterator and separate operator detection from assignment. The MSVC settings in potassco/platform.h apply to
  clingo's own compilation units, including its generated lexer and parser.
- `potassco/application.h` declares `Application::exit` with `POTASSCO_ATTR_NORETURN`: it calls `_exit`, so
  `onSignal` needs no unreachable return and compilers can see that it never falls through.

- The parser and lexer sources are the prebuilt ones from `libgringo/gen`, so no bison or re2c is needed. The
  `#line` directives bison and re2c wrote into them are removed (what `bison --no-lines` and `re2c -i` write): they
  named absolute paths on the machine that generated the files, and the `.yy` and `.xch` sources they pointed to are
  not part of this copy. The `\file` comments of the generated headers name their paths in this copy.
- `config/` holds the two headers CMake would generate: `clasp/config.h` (threads on) and `input/clingopath.hh`.
- Source files whose names repeat across folders carry their folder as a prefix (`input/literal.cc` is
  `input/input_literal.cc`), because the build writes one object file per file name.
- `clasp/clasp/util/pod_vector.h` reads the allocator's pointer types and `max_size` through `std::allocator_traits`,
  as C++20 removed them from `std::allocator`.
- `clasp/clasp/util/misc_types.h` defines its own `unary_function` and `binary_function` (removed in C++17) and
  `Clasp::random_shuffle` (removed in C++17), which draws the same sequence as libstdc++'s `std::random_shuffle`, so
  a seed keeps giving the same search; `compose_2_2` returns `bool`. `solver.cpp` and `clause.cpp` call it.
- The `std::bind1st`/`bind2nd`/`mem_fun` binders (removed in C++17) are lambdas or `std::mem_fn`: in `solver.cpp`,
  `model_enumerators.cpp`, `logic_program.cpp`, `clasp_facade.cpp` and `clasp_app.cpp`.
- `clasp/src/cb_enumerator.cpp` initializes its members in the order they are declared (`-Wreorder-ctor`).
- `libpotassco/src/program_options.cpp` prints with `snprintf`: Apple's SDK deprecates `sprintf`, an error in UE 5.2 to 5.5.
- `libgringo/src/input/nongroundparser.cc` (with the generated lexer it includes) and `libclingo/src/astv2_str.cc` turn
  clang's remarks about unused names and unhandled conditions off: UE 5.0 compiles for the Mac with `-Wall -Werror`.
- `third_party/wide-integer/math/wide_integer/uintwide_t.h` named `std::allocator<void>` (deprecated in C++17, an
  error in the UE 5.0 Linux toolchain's libc++) only as the allocator to rebind when none is given; it names
  `std::allocator<char>`, which rebinds to the same limb allocator.
