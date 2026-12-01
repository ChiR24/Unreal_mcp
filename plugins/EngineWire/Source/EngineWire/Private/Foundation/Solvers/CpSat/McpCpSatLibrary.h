// Copyright (c) 2025 EngineWire Contributors
// OR-Tools' CP-SAT C API, loaded once from the folder scripts/fetch-ortools.mjs fills (McpCpSatLibrary.cpp).
#pragma once

#include "CoreMinimal.h"

namespace McpCpSat {
using FSolveFn = void (*)(void *, const void *, int, const void *, int, void **, int *);
using FAtomicFn = void *(*)();
using FDestroyFn = void (*)(void *);
// The library's entry points, or why it did not load.
struct FLibrary {
  void *Handle = nullptr;
  FSolveFn Solve = nullptr;
  FAtomicFn NewBool = nullptr;
  FDestroyFn DestroyBool = nullptr;
  FString Why;
  bool bTried = false;
};

/** The library's file name on this platform. */
FString LibraryName();
/** Where Library() looks, in order: ENGINEWIRE_ORTOOLS, then the plugin's ThirdParty folder for this platform. */
TArray<FString> SearchFolders();
/** The library from the first of Folders whose copy loads and has the C API; a copy that does not is freed and the next
 *  folder tried. With none, Why names every folder and what it lacked. */
FLibrary LoadFrom(const TArray<FString> &Folders);
/** The library from SearchFolders(), loaded once. */
FLibrary &Library();
} // namespace McpCpSat
