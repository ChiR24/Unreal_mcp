// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

namespace McpLook
{
// Holds the world's clock while a look is drawn. A scene capture takes its time from the world (UWorld::GetTime, read on
// the game thread as each view family is built): material Time drives moving clouds, panners and flicker, and the delta
// drives how fast eye adaptation and temporal history converge. The editor's clock runs on between captures and its
// delta varies frame to frame, so the same view drew differently each time. Held at one instant with one step, every
// capture (in this session or a later one) draws the scene at the same moment; the clock is given back afterwards.
struct FHeldWorldTime
{
    static constexpr double Instant = 0.0;
    static constexpr float Step = 1.0f / 30.0f;

    explicit FHeldWorldTime(UWorld& InWorld)
        : World(InWorld), Time(InWorld.TimeSeconds), RealTime(InWorld.RealTimeSeconds), Delta(InWorld.DeltaTimeSeconds),
          RealDelta(InWorld.DeltaRealTimeSeconds)
    {
        World.TimeSeconds = Instant;
        World.RealTimeSeconds = Instant;
        World.DeltaTimeSeconds = Step;
        World.DeltaRealTimeSeconds = Step;
    }
    ~FHeldWorldTime()
    {
        World.TimeSeconds = Time;
        World.RealTimeSeconds = RealTime;
        World.DeltaTimeSeconds = Delta;
        World.DeltaRealTimeSeconds = RealDelta;
    }
    FHeldWorldTime(const FHeldWorldTime&) = delete;
    FHeldWorldTime& operator=(const FHeldWorldTime&) = delete;

private:
    UWorld& World;
    decltype(UWorld::TimeSeconds) Time;
    decltype(UWorld::RealTimeSeconds) RealTime;
    decltype(UWorld::DeltaTimeSeconds) Delta;
    decltype(UWorld::DeltaRealTimeSeconds) RealDelta;
};

// Console variables a look's frames are drawn under, given back afterwards (set by code, so a later scalability change of
// these no longer applies until the editor restarts).
// - r.SceneRenderTargetResizeMethodForceOverride 1 and r.SceneRenderTargetResizeMethod 0 (the requested size): in the
//   editor the scene textures only ever grow (FSceneTextureExtentState), so a capture smaller than the largest view
//   drawn so far drew into a corner of them. Its post-processing then read texels around its frame that no pass of
//   it wrote: whatever an earlier pass left in that transient memory. The bloom chain read them into the frame, so
//   an LDR frame came back with a colour channel crushed (bit for bit the same wrong frame whenever the same memory
//   was reused) and a few non-finite pixels on its right edge. At the requested size, with a frame in whole steps of
//   the texture size (SizeFor), the scene textures are the frame and nothing outside it exists to be read.
//   The engine takes the size as the largest asked for over its last SceneTextureHistoryFrames frames, so the capture
//   draws that many frames before the frames it keeps.
// - r.SkyLight.RealTimeReflectionCapture.TimeSlice 0: the engine captures a real-time sky light a few cube faces a
//   frame, and a look's own frame of the sky (CaptureSkyLight, McpLookSky.cpp) is the only one it gets in its engine
//   frame, so the whole sky is captured and convolved in that frame.
constexpr int32 SceneTextureHistoryFrames = 3;

struct FCaptureConsoleVariables
{
    FCaptureConsoleVariables()
    {
        Hold(TEXT("r.SceneRenderTargetResizeMethodForceOverride"), 1);
        Hold(TEXT("r.SceneRenderTargetResizeMethod"), 0);
        Hold(TEXT("r.SkyLight.RealTimeReflectionCapture.TimeSlice"), 0);
    }
    ~FCaptureConsoleVariables()
    {
        // Put back with the priority it had (it was left at code priority, so a later scalability or ini change at a
        // lower one no longer applied).
        for (const FHeld& Held : Previous)
        {
            Held.Variable->Set(Held.Value, ECVF_SetByCode);
            Held.Variable->SetFlags(EConsoleVariableFlags((uint32(Held.Variable->GetFlags()) & ~uint32(ECVF_SetByMask)) | Held.Priority));
        }
    }
    FCaptureConsoleVariables(const FCaptureConsoleVariables&) = delete;
    FCaptureConsoleVariables& operator=(const FCaptureConsoleVariables&) = delete;

private:
    void Hold(const TCHAR* Name, int32 Value)
    {
        // A variable this engine version lacks is left alone, and so is one the user set from the console or command
        // line (above code): theirs wins, as the engine would have it.
        IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
        if (Variable && uint32(Variable->GetFlags() & ECVF_SetByMask) <= uint32(ECVF_SetByCode))
        {
            Previous.Add({Variable, Variable->GetInt(), uint32(Variable->GetFlags() & ECVF_SetByMask)});
            Variable->Set(Value, ECVF_SetByCode);
        }
    }
    struct FHeld
    {
        IConsoleVariable* Variable = nullptr;
        int32 Value = 0;
        uint32 Priority = 0;
    };
    TArray<FHeld, TInlineAllocator<3>> Previous;
};
} // namespace McpLook
