// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class USoundWave;

// measure_loudness and normalize_loudness's report (McpAudioLoudness.cpp): each Sound Wave as measured, judged by rule
// set loudness (Resources/Rules/loudness.dl) against the true peak ceiling, clipping and the loudness target.
namespace McpAudioAuthoring
{
/** One Sound Wave as measured from its own samples (McpLoudness). */
struct FLoudnessRow
{
    USoundWave* Wave = nullptr;
    TOptional<double> Lufs;
    double PeakDb = -120.0;
    double TruePeakDb = -120.0;
    TOptional<double> RangeLu;
    int32 ClippedRuns = 0;
};

/** What the rows are judged against. */
struct FLoudnessLimits
{
    double MaxTruePeakDb = -1.0; // EBU R128's ceiling
    double ToleranceLu = 1.0;
    double TargetLufs = 0.0;
    bool bTarget = false;        // measure_loudness given targetLufs
    bool bNormalize = false;     // the rows' Volumes were just set; each is saved when bSave
    bool bSave = true;
};

/** 20 log10 of Linear, -120 at silence. */
double LoudnessDb(double Linear);

/** Each row's numbers and fails, the count failing and the verdict, into Response; false with OutError when the rule
 *  set did not load. */
bool ReportLoudness(const TArray<FLoudnessRow>& Rows, const FLoudnessLimits& Limits, const TSharedPtr<FJsonObject>& Response, FString& OutError);
} // namespace McpAudioAuthoring
