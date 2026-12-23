// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_EIGEN_HEADERS
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Domains/Audio/Modal/McpModalFem.h"
#include "Domains/Audio/Modal/McpModalGraph.h"
#include "Domains/Audio/Modal/McpModalMeasure.h"
#include "Domains/Audio/Modal/McpModalSynth.h"
#include "Domains/Audio/Modal/McpModalVoxels.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UMetaSoundSource;
class UStaticMesh;
class UWorld;

// The steps of compile_impact_sound and audit_impact_sound: the request read, the modes solved and the bank made, the
// sound judged, the reply.
namespace McpModalSteps
{
constexpr double RenderRate = 48000.0;

struct FInputs
{
    UStaticMesh* Mesh = nullptr; // read into Source, on the game thread; nothing after that reads it
    FVector Scale = FVector::OneVector;
    TSharedPtr<const McpModalVoxels::FSource, ESPMode::ThreadSafe> Source;
    FTransform ToWorld = FTransform::Identity; // the actor's component, for a strike point given in the world
    bool bInWorld = false; // strikeAt (and struckAt) in the world (an actor), else in the mesh's own space, unscaled
    FString SourceName;
    FString Owner; // the compile and the source its sound is of: the actor in its level, or the mesh
    McpModalFem::FMaterial Material;
    McpModalSynth::FStrike Strike;
    int32 Modes = 24;
    int32 Voxels = 3000;
    double MaxSeconds = 4.0;
    FString AssetPath;
};

struct FDerived
{
    McpModalVoxels::FShape Shape;
    McpModalFem::FResult Fem;
    McpModalSynth::FBank Bank;
    double FemSeconds = 0.0;
    double CoarseHz = 0.0;         // the first mode at the coarser voxels
    double CoarseEdgeCm = 0.0;
    double DiscretizationError = 1.0; // estimated relative error of the first mode (Richardson, second order); 1 until estimated
    FString Unrefined;             // why the voxels stopped getting finer with the error still over 2% (empty otherwise)
};

struct FJudged
{
    TArray<TSharedPtr<FJsonValue>> Rules;
    int32 Failed = 0;
    TArray<McpModalMeasure::FHeard> Heard;
    double PeakDb = 0.0;
};

/** The request read: the mesh, its material, the strike and the budget. */
bool ReadInputs(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FInputs& Out, FString& OutError, FString& OutCode);

// The mesh's modes and the bank they make. The first mode is solved again on coarser voxels and the pair's
// Richardson estimate (second order in the voxel edge) gives the solve's error; while it is over 2% the voxels get
// finer (the budget doubled, or one more voxel across a thinnest side the edge is snapped to; to 20000, while a solve
// takes under 15 s), each finer solve paired with the one before it. False (nothing written) when the bank cannot be
// made or calibrated on the engine's band pass. It reads In.Source and no object, so it runs on a worker.
bool Derive(const FInputs& In, FDerived& Out, FString& OutError);

#if MCP_HAS_MODAL_GRAPH
/** How long a bank is played: all it rings (its Seconds, the slowest mode 60 dB down) and 50 ms. */
double PlayedSeconds(const McpModalSynth::FBank& Bank);

/** What a render's modes are read from: its spectrum from the first 4 s of its ringing and 50 ms at most, its fit from
 *  past the bank's contact pulse, and what the fit leaves over to the end of the render. */
McpModalMeasure::FSpan MeasuredSpan(const McpModalSynth::FBank& Bank, const TArray<float>& Samples);

// The rules: solve (the modes satisfy K phi = lambda M phi to 1e-4), discretization (the first mode's estimated
// error under 2%, Richardson's estimate from two voxel sizes), modes (every resonator within 40 dB of the loudest is
// heard), pitch (each within 0.5% of its mode, about a twelfth of a semitone), decay (T60 within 10%), balance (levels
// re the loudest within 1.5 dB, for the modes within 40 dB of it), fit (the modes explain 99% of the sound's energy
// from past the strike to the end: nothing else rings), all read through MeasuredSpan; headroom (peak between -12 and
// -1 dBFS) over the whole render.
FJudged Judge(const FDerived& Derived, const TArray<float>& Samples);

// compile_impact_sound once the bank is derived and the asset may be written: the bank played on a probe with the
// asset's rates, corrected and played again (McpMetaSoundRender, from the core ticker), then written into the asset,
// saved, judged and answered in the request's brackets. A render that fails leaves the asset as it was.
void Compile(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& Action, const FInputs& In, FDerived&& Derived);

// audit_impact_sound: Sound played and judged against the derived modes, answered once it has played.
void Audit(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& Action, UMetaSoundSource& Sound, const FInputs& In, FDerived&& Derived);
#endif

/** The reply: what was solved and made, and the verdict when the sound was judged. */
TSharedPtr<FJsonObject> Report(const FInputs& In, const FDerived& Derived, const FJudged* Judged);
} // namespace McpModalSteps

#endif
