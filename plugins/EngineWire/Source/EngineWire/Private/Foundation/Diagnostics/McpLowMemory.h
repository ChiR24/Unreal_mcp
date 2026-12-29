// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "HAL/PlatformMemory.h"

// An editor that runs out of memory closes at once, with what is unsaved. A script of imports grew one to 47 GB, and
// nothing said so or stopped before the import that found 6 MB left.
namespace McpLowMemory
{
inline constexpr uint64 GB = 1024ull * 1024 * 1024;

// Measured on a game's 25 models of up to 2.5 million triangles: read again they gave back three gigabytes. A restart takes minutes and gives back all.
inline const TCHAR* WayOut()
{
    return TEXT("Save everything (control_editor save_all). Then asset process_asset with process reload and the folderPath of what this session imported gives about half of it back (it closes the saved level and opens it again, and clears the undo history); control_editor restart_editor gives back all.");
}

// What this editor holds: on Windows what it committed (its working set says nothing: 6 GB of 47 when that editor closed),
// elsewhere what of it is in memory, since what a program only reserved counts as virtual there.
inline uint64 EditorHolds(const FPlatformMemoryStats& Memory = FPlatformMemory::GetStats())
{
#if PLATFORM_WINDOWS
    return Memory.UsedVirtual;
#else
    return Memory.UsedPhysical;
#endif
}

// Why What (it takes much memory) is not started: hardly any is left. Empty otherwise.
inline FString Refusal(const FString& What, const FPlatformMemoryStats& Memory = FPlatformMemory::GetStats())
{
    // Windows ends a program at the memory it may commit. macOS grows its swap and Linux lends more than it has: there the
    // share of the machine it holds counts.
#if PLATFORM_WINDOWS
    const uint64 Free = Memory.AvailableVirtual;
    const bool bNearlyOut = Free < 2 * GB;
#else
    const uint64 Free = Memory.AvailablePhysical;
    const bool bNearlyOut = EditorHolds(Memory) >= Memory.TotalPhysical / 10 * 9;
#endif
    return !bNearlyOut ? FString() : FString::Printf(TEXT("%s was not started: %.1f GB of memory are left, the editor holds %.1f GB, and out of memory it closes at once, with what is unsaved. %s"),
        *What, double(Free) / GB, double(EditorHolds(Memory)) / GB, WayOut());
}

// What a caller is told while Free bytes are left and this editor holds Held of the machine's Physical memory. Empty while
// there is room, while most of what is gone is another program's (a restart gives that back to nobody), and until another
// gigabyte is gone since it was told last, with Told left.
inline FString Text(uint64 Free, uint64 Held, uint64 Physical, uint64& Told)
{
    if (Free >= 8 * GB)
    {
        Told = MAX_uint64;
    }
    if (Free >= 6 * GB || Held <= Physical / 2 || (Told != MAX_uint64 && Free + GB > Told))
    {
        return FString();
    }
    Told = Free;
    return FString::Printf(TEXT("The editor holds %.1f GB of memory and %.1f GB are left: out of memory it closes at once, with what is unsaved. %s"),
        double(Held) / GB, double(Free) / GB, WayOut());
}

// Text for this moment, on Windows (see Refusal); game thread.
inline FString Warning()
{
#if PLATFORM_WINDOWS
    static uint64 Told = MAX_uint64;
    if (IsInGameThread())
    {
        const FPlatformMemoryStats Memory = FPlatformMemory::GetStats();
        return Text(Memory.AvailableVirtual, Memory.UsedVirtual, Memory.TotalPhysical, Told);
    }
#endif
    return FString();
}
} // namespace McpLowMemory
