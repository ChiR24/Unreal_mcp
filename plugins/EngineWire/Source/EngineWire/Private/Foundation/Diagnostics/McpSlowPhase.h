// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "EngineWireLog.h"

// A part of a call that holds the editor longer than two seconds is named in the log with its time. A write of Blueprint
// code that took a minute on a busy machine, where others took one second, left nothing to tell where.
struct FMcpSlowPhase
{
    /** Over: how many seconds are slow for this step. One a call takes many times a minute is told of sooner. */
    explicit FMcpSlowPhase(FString InWhat, double InOver = 2.0) : What(MoveTemp(InWhat)), Over(InOver), From(FPlatformTime::Seconds()) {}
    ~FMcpSlowPhase()
    {
        const double Took = FPlatformTime::Seconds() - From;
        if (Took > Over)
        {
            UE_LOG(LogEngineWireSubsystem, Display, TEXT("Slow: %s took %.2f s"), *What, Took);
        }
    }
    FMcpSlowPhase(const FMcpSlowPhase&) = delete;
    FMcpSlowPhase& operator=(const FMcpSlowPhase&) = delete;

private:
    FString What;
    double Over;
    double From;
};
