// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Dom/JsonObject.h"
#include "Foundation/Datalog/McpDatalog.h"

class AActor;
class FMcpBridgeWebSocket;
class ULevelSequence;
class UEngineWireSubsystem;
class UWorld;

// manage_sequence audit_sequence (T003, T029): a Level Sequence read for what will not play as authored, and its cuts
// for continuity. bindings: possessables that find nothing in the open level, spawnables with no template, camera cuts
// to a binding the sequence lacks or to something that is no camera, frames of the playback range no camera cut
// covers, sub-sequences that are missing or play themselves again; empty bindings, empty tracks and sections wholly
// outside the playback range as notes. continuity: at each cut between two cameras, round the main subject, a jump cut
// (under 30 degrees apart with the shot size within a quarter), the line of action between two subjects crossed, and
// the main subject's screen direction reversed. render: a render of it read back, each cut drawn from its own camera.
namespace McpSeqAudit
{
struct FFinding
{
    FString Check;
    FString Kind;
    FString Subject;
    FString Detail;
    bool bDefect = true;
};

// One cut as the continuity rules see it: the cameras either side, their horizontal field of view in degrees, the
// subjects where they stand at the cut and the main one's velocity there (cm/s).
struct FCutView
{
    FTransform From;
    FTransform To;
    double FromFov = 90.0;
    double ToFov = 90.0;
    FVector Main = FVector::ZeroVector;
    TOptional<FVector> Second;
    FVector MainVelocity = FVector::ZeroVector;
};

struct FCutJudgement
{
    double AngleDegrees = 0.0;  // between the two cameras round the main subject
    double SizeRatio = 1.0;     // how much larger the subject is in the second shot
    bool bJump = false;
    bool bCrossed = false;
    bool bDirectionFlipped = false;
};

// render: the mean LDR-FLIP a cut's rendered frame may be from a capture through its own camera (antialiasing, motion
// blur and the render's own warm-up differ from a capture's).
constexpr double DefaultRenderFlipThreshold = 0.2;
constexpr double MinRenderFlipThreshold = 0.001; // the least renderFlipThreshold taken, as the record says

// Speeds under this (cm/s) have no screen direction.
constexpr double MinDirectionSpeed = 10.0;

// McpSeqAuditCut.cpp: the cut's geometry measured (the judgments left false), and added to Facts as cut I.
FCutJudgement MeasureCut(const FCutView& Cut, int32 I, McpDatalog::FFactSet& Facts);

// The cut measured and judged by rule set sequence (engine E5); the judgments false, with OutError, when it does not
// load.
FCutJudgement JudgeCut(const FCutView& Cut, FString* OutError = nullptr);
// Many cuts judged in one run of the rule set, in order (each as JudgeCut would).
TArray<FCutJudgement> JudgeCuts(const TArray<FCutView>& Cuts, FString* OutError = nullptr);

// What the readers found, as facts for rule set sequence (Resources/Rules/sequence.dl), with what the findings name.
struct FRead
{
    McpDatalog::FFactSet Facts;
    TMap<const UObject*, int32> Sequences;
    TArray<FString> Names;
    TMap<FIntVector, FString> Labels;          // (q, kind, index): a binding, cut or sub-section's name
    TMap<FIntVector4, FString> Tracks;         // (q, b, t, -1): a track's name; (q, b, t, s): its section's frames
    TArray<FString> Playback;                  // per sequence: its playback range's frames
    TArray<FMcpInt64Point> PlaybackBounds;        // per sequence: its range as [lo, hi)
    TArray<FMcpInt64Point> PlaybackRaw;           // per sequence: its range's bound values as written
    TMap<FMcpInt64Point, int64> CutLowerRaw;      // (q, lo as [lo, hi)): the bound value as written
    TMap<FMcpInt64Point, int64> CutUpperRaw;
    struct FCut
    {
        FString Subject, From, To, Main, Second;
        int32 Frame = 0;
        FCutJudgement Measured;
    };
    TArray<FCut> Cuts;
    int32 CutsInSubSequences = 0;              // cuts to or from a camera bound inside a nested sequence: not judged
};

// McpSeqAuditBindings.cpp: the sequence and every one it nests.
void ReadBindings(ULevelSequence& Sequence, UWorld* World, FRead& Read);

// McpSeqAuditContinuity.cpp: Subjects empty takes the first two bound actors that are not cameras.
void ReadContinuity(ULevelSequence& Sequence, UWorld* World, const TArray<AActor*>& Subjects, FRead& Read);

// McpSeqAuditReadback.cpp: framesDir ({project_dir} or relative to the project, and inside it) resolved and checked to
// exist. McpSeqAuditRender.cpp: a render of the sequence read back; three rendered frames of each cut drawn again from
// every camera of the cut track, the transform tracks posed there, and compared by LDR-FLIP: at the cut's median frame its
// own camera must be the closest and within Threshold. One row per cut; a finding per cut that fails.
bool ResolveFramesDir(const FString& Given, FString& OutDir, FString& OutError);
void ReadRender(ULevelSequence& Sequence, UWorld* World, const FString& FramesDir, double Threshold, TArray<FFinding>& OutFindings,
                TArray<TSharedPtr<FJsonValue>>& OutRows);

// McpSeqAuditJudge.cpp: the findings, judged by rule set sequence, and one row per cut judged; none, with OutError, when
// it does not load.
TArray<FFinding> Judge(const FRead& Read, TArray<TSharedPtr<FJsonValue>>& OutCuts, FString* OutError = nullptr);

bool Handle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
            TSharedPtr<FMcpBridgeWebSocket> Socket, TFunctionRef<AActor*(const FString&)> FindActor);
} // namespace McpSeqAudit
