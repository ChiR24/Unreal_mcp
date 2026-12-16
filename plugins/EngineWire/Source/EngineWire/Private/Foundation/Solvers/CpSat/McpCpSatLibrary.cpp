// Copyright (c) 2025 EngineWire Contributors
// The CP-SAT library's loading (McpCpSatLibrary.h): ENGINEWIRE_ORTOOLS, else the plugin's own ThirdParty folder.
#include "Foundation/Solvers/CpSat/McpCpSatLibrary.h"

#include "HAL/PlatformProcess.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

namespace McpCpSat {
FString LibraryName() {
#if PLATFORM_WINDOWS
  return TEXT("ortools.dll");
#elif PLATFORM_MAC
  return TEXT("libortools.9.dylib");
#else
  return TEXT("libortools.so.9");
#endif
}

namespace {
// The folder scripts/fetch-ortools.mjs fills for this platform.
const TCHAR *PlatformFolder() {
#if PLATFORM_WINDOWS
  return TEXT("Win64-x64");
#elif PLATFORM_MAC && PLATFORM_CPU_ARM_FAMILY
  return TEXT("Mac-arm64");
#elif PLATFORM_MAC
  return TEXT("Mac-x64");
#elif PLATFORM_CPU_ARM_FAMILY
  return TEXT("Linux-arm64");
#else
  return TEXT("Linux-x64");
#endif
}

// A copy that is no library (a download cut short, a text file in its place) must fail to load, not ask. Unless the
// editor runs -unattended, the engine's GetDllHandle leaves Windows free to show its "Bad Image" dialog for one, and
// the loading thread then waits for a click: the game thread, in an editor nobody may be watching. So Windows loads
// it here with that dialog off. The library's own dependencies are found beside it (PushDllDirectory, and the
// altered search path).
void *LoadQuietly(const FString &Path) {
#if PLATFORM_WINDOWS
  FString Native = Path;
  FPaths::MakePlatformFilename(Native);
  DWORD Before = 0;
  const BOOL bSet = ::SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, &Before);
  void *Handle = ::LoadLibraryExW(*Native, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
  if (bSet) {
    ::SetThreadErrorMode(Before, nullptr);
  }
  return Handle;
#else
  return FPlatformProcess::GetDllHandle(*Path);
#endif
}
} // namespace

TArray<FString> SearchFolders() {
  TArray<FString> Dirs;
  const FString Env = FPlatformMisc::GetEnvironmentVariable(TEXT("ENGINEWIRE_ORTOOLS"));
  if (!Env.IsEmpty()) {
    Dirs.Add(Env);
  }
  if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("EngineWire"))) {
    Dirs.Add(FPaths::Combine(Plugin->GetBaseDir(), TEXT("Source"), TEXT("ThirdParty"), TEXT("ortools"), PlatformFolder()));
  }
  return Dirs;
}

FLibrary LoadFrom(const TArray<FString> &Folders) {
  FLibrary Lib;
  // A folder holds the library itself, or the wheel's layout the fetch script keeps (ortools/.libs). One whose copy
  // does not load or lacks the C API is passed over for the next, and named in Why if none serves.
  TArray<FString> Looked;
  for (const FString &Root : Folders) {
    FString Dir = FPaths::ConvertRelativePathToFull(Root);
    if (!FPaths::FileExists(FPaths::Combine(Dir, LibraryName()))) {
      Dir = FPaths::Combine(Dir, TEXT("ortools"), TEXT(".libs"));
    }
    const FString Path = FPaths::Combine(Dir, LibraryName());
    if (!FPaths::FileExists(Path)) {
      Looked.Add(FString::Printf(TEXT("%s (none there)"), *Dir));
      continue;
    }
    // Its own dependencies sit beside it (the wheel's RPATH is $ORIGIN; on Windows the folder is searched).
    FPlatformProcess::PushDllDirectory(*Dir);
    void *Handle = LoadQuietly(Path);
    FPlatformProcess::PopDllDirectory(*Dir);
    if (!Handle) {
      Looked.Add(FString::Printf(TEXT("%s (did not load)"), *Path));
      continue;
    }
    Lib.Solve = reinterpret_cast<FSolveFn>(FPlatformProcess::GetDllExport(Handle, TEXT("SolveCpInterruptible")));
    Lib.NewBool = reinterpret_cast<FAtomicFn>(FPlatformProcess::GetDllExport(Handle, TEXT("SolveCpNewAtomicBool")));
    Lib.DestroyBool = reinterpret_cast<FDestroyFn>(FPlatformProcess::GetDllExport(Handle, TEXT("SolveCpDestroyAtomicBool")));
    if (Lib.Solve && Lib.NewBool && Lib.DestroyBool) {
      Lib.Handle = Handle;
      return Lib;
    }
    FPlatformProcess::FreeDllHandle(Handle);
    Lib.Solve = nullptr;
    Lib.NewBool = nullptr;
    Lib.DestroyBool = nullptr;
    Looked.Add(FString::Printf(TEXT("%s (no CP-SAT C API: SolveCpInterruptible)"), *Path));
  }
  Lib.Why = FString::Printf(TEXT("OR-Tools (%s) could not be loaded: run node scripts/fetch-ortools.mjs, or set ENGINEWIRE_ORTOOLS to its folder (looked in %s)"),
                            *LibraryName(), *FString::Join(Looked, TEXT(", ")));
  return Lib;
}

FLibrary &Library() {
  static FLibrary Lib;
  static FCriticalSection Lock;
  FScopeLock Guard(&Lock);
  if (!Lib.bTried) {
    Lib = LoadFrom(SearchFolders());
    Lib.bTried = true;
  }
  return Lib;
}
} // namespace McpCpSat
