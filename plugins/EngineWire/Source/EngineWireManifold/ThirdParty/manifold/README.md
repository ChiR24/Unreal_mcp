# Manifold (vendored)

Manifold, guaranteed-manifold mesh booleans: https://github.com/elalish/manifold

- Version: v3.5.5, commit 32271a1a999ce721ffaf5ab10e9746ceeb696547
- License: Apache-2.0 (LICENSE, AUTHORS)
- Taken: `include/manifold/*.h` and `src/*.{h,cpp}`, unchanged except for the patches below.
- For Win64, return a quiet NaN directly for out-of-domain acos, brace debug checks that expand to empty statements
  and scope the MSVC warning settings in `common.h` to the library's own compilation units.
- Built by the EngineWireManifold module, an Unreal module of its own, so the public interface carries its linkage:
  `include/manifold/common.h` defines `MANIFOLD_API` (with `MANIFOLD_SHARED`: dllexport in the library, which defines
  `MANIFOLD_BUILD_LIBRARY`, and dllimport in its users on Windows, default visibility elsewhere; empty without it), and
  every function the headers declare and the sources define carries it: the public members of `Manifold`,
  `ExecutionContext` and `Quality` (not the whole classes, so their private members need no export),
  `ManifoldParams`, `Triangulate`, `TriangulateIdx`, `ReadOBJ`, `WriteOBJ`, and `MeshGL::Merge` and
  `MeshGL64::Merge`, whose specializations (defined in `src/sort.cpp`) `include/manifold/mesh.h` now declares.
- `include/manifold/common.h` turns clang's remarks about unused variables off while the library itself is built
  (`MANIFOLD_BUILD_LIBRARY`), not for its users: UE 5.0 compiles for the Mac with `-Wall -Werror`.
- Patched in `src/sdf.cpp` (`LevelSet`):
  - The hash table resize after a full pass read `vertPos[index[0] - 1]` even when the pass had moved no vertex
    (`index[0] == 0`), and scaled the table by a ratio that could be under 1, NaN or round to the same power of two.
    The read overran the buffer and the new size could be zero, which crashed the next pass. It now estimates only
    when a vertex was moved and always at least doubles the table.
  - A `snapToSurface` argument (default `true`, Manifold's behaviour) on `Manifold::LevelSet` and
    `Impl::CreateLevelSet`. The snap moves lattice points onto the surface with a bound that holds for smooth fields;
    on distance fields with creases it can fold the surface through itself. EngineWire's remesh turns it off.
- Left out: `CrossSection` (2D polygons: its Clipper2 backend is a separate library, and the built-in
  `boolean2` backend fails 12 of Manifold's own tests at this version), the bindings, samples, tests and the
  TBB parallel backend. It is built serial (`MANIFOLD_PAR=-1`); EngineWire parallelises its own work around it.

Manifold's own test suite (389 tests, without CrossSection) passes on this source when built with CMake on Linux.
