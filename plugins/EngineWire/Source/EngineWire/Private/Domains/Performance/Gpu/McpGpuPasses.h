// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformTime.h"
#include "Misc/OutputDevice.h"

class FJsonObject;
class IConsoleVariable;

struct FMcpGpuPass
{
    FString Name;
    double Ms = 0.0;      // the passes inside it included
    double Percent = 0.0; // of the frame
    int32 Depth = 0;
};

// What each pass of one frame costs the graphics card, for run_benchmark: the engine's own ProfileGPU, which writes it into the log
// and nowhere else, read back from there. Asked for as this is made. Game thread, but for the lines, which the thread that submits logs.
class FMcpGpuPasses : public FOutputDevice
{
public:
    FMcpGpuPasses();
    virtual ~FMcpGpuPasses() override;

    // Asked once a frame: the whole of it is there, or five seconds have brought none.
    bool IsDone();
    // gpuPasses: the costliest, 40 at most, in the order the frame runs them; a warning when there are none.
    void DescribeInto(const TSharedRef<FJsonObject>& Reply) const;
    // The passes in the engine's plain lines, as every version from 5.0 on writes them.
    static TArray<FMcpGpuPass> Read(const TArray<FString>& Lines);

    virtual bool CanBeUsedOnAnyThread() const override { return true; }
    virtual bool CanBeUsedOnMultipleThreads() const override { return true; }
    virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override;

private:
    mutable FCriticalSection Guard;
    TArray<FString> Lines;
    int32 Seen = 0;
    int32 Quiet = 0; // frames since a line came
    const double Asked = FPlatformTime::Seconds();
    TArray<TPair<IConsoleVariable*, FString>> Before; // how the engine was set to show it
};
