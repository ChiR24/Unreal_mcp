// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Domains/Audio/Acoustics/McpAcousticReverb.h"
#include "Domains/Audio/Acoustics/McpAcousticRooms.h"
#include "Domains/Audio/Acoustics/McpAcousticTrace.h"

class UWorld;
class AActor;

// compile_acoustics and audit_acoustics share this: a region of the level read as rooms (McpAcousticRooms), each
// room traced in octave bands (McpAcousticTrace), its response turned into the engine's reverb by measurement
// (McpAcousticReverb), and its sound insulation to the outside from its openings and the mass law of its walls
// (TL = 20 log10(m f) - 47 dB, field incidence): level difference D = 10 log10(A / (S_open + sum tau S)), A from the
// room's own decay (Sabine, 0.161 V / T30), fitted to the Audio Volume's exterior volume and one-pole low-pass.
namespace McpAcousticAnalysis
{
struct FOptions
{
    FVector Centre = FVector::ZeroVector;
    FVector Size = FVector::ZeroVector;   // in the grid's frame
    TOptional<double> YawDeg;             // unset: the walls' own direction
    double CellCm = 0.0;                  // 0: from the region's size
    double MergeRatio = 0.6;
    double MinRoomM3 = 4.0;
    double OpenSkip = 0.5;                // rooms whose rays escape this much (mid bands) are outdoors: no reverb
    McpAcousticTrace::FSettings Trace;
    TArray<TPair<FString, McpAcoustic::FSurface>> Overrides; // a word in a material, physical material, mesh or label
    FString Prefix = TEXT("Acoustics");
    bool bFitPlate = true;                // fit the plate reverb (compile and audit acoustics); a convolution bake does not
};

/** How many of a room's cells its coverage is judged on: every one of a smaller room. */
constexpr int32 RoomSamples = 400;

struct FRoomResult
{
    int32 Index = 0;
    FVector Source = FVector::ZeroVector;
    TArray<FVector> Receivers;
    double VolumeM3 = 0.0, SurfaceM2 = 0.0, MeanFreePathM = 0.0, OpenShare = 0.0;
    McpAcousticTrace::FParameters Iso;    // averaged over the receivers
    int32 Images = 0;
    bool bOutdoors = false, bDecayRead = false; // bDecayRead: the mid bands' T30 measured, not estimated
    bool bFitted = false;                 // the plate reverb was fitted to it (Reverb, Heard)
    McpAcousticReverb::FTarget Target;
    McpAcousticReverb::FParams Reverb;
    McpAcousticReverb::FHeard Heard;
    TArray<FString> Notes;
    McpAcoustic::FBands LevelDifferenceDb;
    double OpenAreaM2 = 0.0, WallAreaM2 = 0.0;
    double ExteriorVolume = 1.0, ExteriorLpfHz = 20000.0;
    TArray<FBox> Boxes;                   // grid frame
    double Covered = 0.0;
    TArray<FVector> Samples;              // up to RoomSamples of its cells' centres, drawn evenly, for coverage
    TArray<McpAcousticTrace::FResponse> Responses; // the traced response at each receiver
};

struct FResult
{
    McpAcousticRooms::FGrid Grid;
    McpAcousticRooms::FSegmentation Segmentation;
    TArray<McpAcoustic::FSurface> Surfaces;
    TArray<FRoomResult> Rooms;
    double Seconds = 0.0;
};

/** Reads the shared inputs; false with an INVALID_ARGUMENT message. */
bool ReadOptions(const TSharedPtr<FJsonObject>& Payload, FOptions& Out, FString& OutError);

/** The level's rooms inside the region, each traced and its plate reverb fitted (compile places it; audit judges against it). */
bool Analyze(UWorld* World, const FOptions& Options, FResult& Out, FString& OutError, FString& OutCode);

/** The surfaces a scan traces with: the built-in ones, then each of Options' overrides in an entry of its own, so a
 *  custom surface named like a built-in one (wood, glass) keeps its own absorption, scattering and density. */
TArray<McpAcoustic::FSurface> ScanSurfaces(const FOptions& Options);

/** The entry of Surfaces (ScanSurfaces) that a component whose words (component, label, mesh, materials, physical
 *  materials) are Words reads as: the first override whose word they hold, else the built-in surface they name. */
int32 SurfaceIndex(const FString& Words, const FOptions& Options, const TArray<McpAcoustic::FSurface>& Surfaces);

/** Builds the grid and its surfaces and the trace for the world (McpAcousticScan.cpp). */
bool Scan(UWorld* World, const FOptions& Options, FResult& Out, McpAcousticTrace::FTrace& OutTrace, FString& OutError, FString& OutCode);

/** Which of a room's Cells (in its own order) its coverage is judged on: all of them up to RoomSamples, else one drawn
 *  at random from each of RoomSamples equal runs, the same for the same Seed. */
TArray<int32> CoverageDraw(int32 Cells, int32 Seed);

/** The room's sound insulation (McpAcousticInsulation.cpp). */
void Insulate(const FResult& Result, const McpAcousticTrace::FTrace& Trace, FRoomResult& Room);

/** The Audio Volume's exterior volume and one-pole low-pass for Room's LevelDifferenceDb: the cutoff fitted to the
 *  slope over 125 Hz, the volume to what the low-pass leaves of the 125 Hz difference (a note when that needs more
 *  than the engine's 1.0, which is then kept). */
void FitExterior(FRoomResult& Room);

/** A room as JSON. */
TSharedPtr<FJsonObject> RoomJson(const FRoomResult& Room, const FResult& Result);

/** A world-space box of a room's grid-frame box: centre, size and yaw. */
void BoxInWorld(const FResult& Result, const FBox& Box, FVector& OutCentre, FVector& OutSize, double& OutYaw);
} // namespace McpAcousticAnalysis
