// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "HAL/PlatformMemory.h"

// An editor that runs out of memory closes at once, with what is unsaved. A script of imports grew one to 47 GB, and
// nothing said so or stopped before the import that found 6 MB left.
namespace McpLowMemory
{
inline constexpr uint64 GB = 1024ull * 1024 * 1024;

// Package was saved, by whomever. Of a static mesh in it the editor keeps the source until the asset is read from its file again.
void NoteSaved(const UPackage& Package);
void NoteKept(const UObject& Mesh, int64 Bytes);

// What to do about it: the folder whose models hold the most is named, of those the caller may see. Whoever is told is often not
// who made them, and a session that did not know the folder was told seven times a day and did nothing.
FString WayOut();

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

// What a program could still take without the machine turning to its disk: what is free of its memory, and on Windows no more than it
// still lets programs commit.
inline uint64 Left(const FPlatformMemoryStats& Memory = FPlatformMemory::GetStats())
{
#if PLATFORM_WINDOWS
    return FMath::Min<uint64>(Memory.AvailablePhysical, Memory.AvailableVirtual);
#else
    return Memory.AvailablePhysical;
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
        *What, double(Free) / GB, double(EditorHolds(Memory)) / GB, *WayOut());
}

// How many levels and assets are unsaved, 0 while a game runs, which lets nothing be saved.
int32 Unsaved();

// What a caller is told while Free bytes are left and this editor holds Held of the machine's Physical memory. Empty while
// there is room, and until another gigabyte is gone since it was told last, with Told left. Where most of what is gone is another
// program's, a restart gives nothing back: with hardly any left the caller is told to save, if anything (NotSaved) is to be saved.
inline FString Text(uint64 Free, uint64 Held, uint64 Physical, uint64& Told, TFunctionRef<int32()> NotSaved = [] { return Unsaved(); })
{
    if (Free >= 8 * GB)
    {
        Told = MAX_uint64;
    }
    const bool bOthers = Held <= Physical / 2;
    if (Free >= (bOthers ? 3 : 6) * GB || (Told != MAX_uint64 && Free + GB > Told))
    {
        return FString();
    }
    const int32 Losing = bOthers ? NotSaved() : 0;
    if (bOthers && Losing == 0)
    {
        return FString();
    }
    Told = Free;
    return bOthers ? FString::Printf(TEXT("%.1f GB of memory are left on this machine; other programs hold most of it. With none left this editor closes at once, and %d unsaved level(s) and asset(s) are lost. Save now: control_editor save_all."), double(Free) / GB, Losing)
                   : FString::Printf(TEXT("The editor holds %.1f GB of memory and %.1f GB are left: out of memory it closes at once, with what is unsaved. %s"),
        double(Held) / GB, double(Free) / GB, *WayOut());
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
