// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Sound/SoundWave.h"
#include "UObject/UnrealType.h"

// A wave's rate, known without loading its audio, so a length cap refuses before the PCM is read.
namespace McpAudioWaveRate
{
/** The rate the wave was imported at: the engine's GetImportedSampleRate where it has one; before it the same
 *  ImportedSampleRate property, read by reflection (it is protected in C++), then the cooked SampleRate. 0 when the
 *  wave carries neither. */
inline double Imported(const USoundWave& Wave)
{
#if MCP_HAS_SOUNDWAVE_IMPORTED_SAMPLE_RATE_GETTER
    return double(Wave.GetImportedSampleRate());
#else
    static const FIntProperty* const ImportedRate = FindFProperty<FIntProperty>(USoundWave::StaticClass(), TEXT("ImportedSampleRate"));
    static const FIntProperty* const CookedRate = FindFProperty<FIntProperty>(USoundWave::StaticClass(), TEXT("SampleRate"));
    for (const FIntProperty* Property : {ImportedRate, CookedRate})
    {
        const int32 Rate = Property ? Property->GetPropertyValue_InContainer(&Wave) : 0;
        if (Rate > 0)
        {
            return double(Rate);
        }
    }
    return 0.0;
#endif
}
}
