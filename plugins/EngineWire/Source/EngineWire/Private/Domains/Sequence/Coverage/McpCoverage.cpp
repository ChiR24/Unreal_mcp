// Copyright (c) 2025 EngineWire Contributors
//
// manage_sequence compile_coverage (McpCoverage.h): setups placed and judged against every beat, the continuity of every
// possible cut judged by the sequence rule set, the set cover solved by CP-SAT, the cameras and cuts written as one undo
// step and proved (the beats read and the plan described in McpCoverageRequest.cpp).
#include "Domains/Sequence/Coverage/McpCoverage.h"

#include "Algo/BinarySearch.h"
#include "Domains/Sequence/Cinematics/McpSeqCine.h"
#include "Domains/Sequence/Coverage/McpCoverageScene.h"
#include "Domains/Sequence/Coverage/McpCoverageWrite.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpResponses.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "GameFramework/Actor.h"
#include "LevelSequence.h"
#include "MovieScene.h"

namespace McpCoverage
{
namespace
{
constexpr int64 MaxCutViews = 50000; // the cuts between the setups of consecutive beats one call judges
} // namespace

bool Handle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
            TSharedPtr<FMcpBridgeWebSocket> Socket, TFunctionRef<AActor*(const FString&)> Find)
{
    using namespace CoverageHandler;
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World || McpHandlerUtils::IsPlaySessionRunning())
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("Needs the editor world with Play In Editor stopped."), TEXT("NO_WORLD"));
        return true;
    }
    ULevelSequence* Sequence = McpSequenceCinematics::LoadSequenceOrSend(Bridge, Socket, RequestId, Payload);
    if (!Sequence)
    {
        return true;
    }
    TArray<AActor*> Subjects;
    TArray<FString> Missing;
    const TArray<FString> Names = McpHandlerUtils::GetStringArrayField(Payload, TEXT("subjects"));
    for (const FString& Name : Names)
    {
        AActor* Actor = Find(Name);
        Actor ? (void)Subjects.AddUnique(Actor) : (void)Missing.Add(Name);
    }
    if (Missing.Num() > 0)
    {
        TSharedPtr<FJsonObject> Details = McpHandlerUtils::CreateResultObject();
        Details->SetArrayField(TEXT("missing"), McpHandlerUtils::ToJsonStringArray(Missing));
        SendStandardErrorResponse(&Bridge, Socket, RequestId, TEXT("ACTOR_NOT_FOUND"),
                                  FString::Printf(TEXT("No actor is named %s; nothing changed."), *FString::Join(Missing, TEXT(", "))), Details);
        return true;
    }
    TArray<FBeat> Beats;
    FString Error = Subjects.Num() < 1 || Subjects.Num() > MaxSubjects || Subjects.Num() != Names.Num()
                        ? FString::Printf(TEXT("subjects names 1 to %d different actors, the main one first."), MaxSubjects)
                        : ReadBeats(Payload, *Sequence, Subjects, Find, Beats);
    FString Prefix = TEXT("Coverage");
    Payload->TryGetStringField(TEXT("cameraPrefix"), Prefix);
    FCoverModel Model;
    Payload->TryGetNumberField(TEXT("setupCost"), Model.SetupCost);
    Error = Error.IsEmpty() && (Model.SetupCost < 0 || Model.SetupCost > 100) ? TEXT("setupCost: 0 to 100.") : Error;
    if (!Error.IsEmpty())
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    bool bDryRun = false;
    Payload->TryGetBoolField(TEXT("dryRun"), bDryRun);
    if (!bDryRun && !CoverageReplace::MaySpawnCamera(*World))
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("The cameras would be spawned into the editor's current level, which is outside the paths this "
                                                           "caller may change: make a level inside them current. Nothing changed."), TEXT("PATH_NOT_PERMITTED"));
        return true;
    }
    FScene Scene;
    BuildScene(*World, *Sequence, Subjects, Scene);
    const TArray<FSetup> Setups = MakeSetups(Scene, Beats);
    Model.Beats = Beats.Num();
    Model.Setups = Setups.Num();
    TArray<TArray<int32>> ByBeat;
    ByBeat.SetNum(Beats.Num());
    for (int32 B = 0; B < Beats.Num(); ++B)
    {
        for (int32 K = 0; K < Setups.Num(); ++K)
        {
            FCover Cover;
            if (CoverOf(Scene, Setups[K], B, Beats[B], Cover))
            {
                Cover.Setup = K;
                Model.Covers.Add(Cover);
                ByBeat[B].Add(K);
            }
        }
    }
    // Every cut the edit could make, judged in one run of the continuity rules. A cut between the same two setups with
    // the subjects where an earlier one had them is that cut again, judged once: a scene that holds still between beats
    // has no more cuts to judge than its setups make pairs. They are counted before any is held: setups that cover many
    // beats each would otherwise make a product of them past what one call can hold.
    int64 CutViews = 0;
    for (int32 B = 0; B + 1 < Beats.Num(); ++B)
    {
        CutViews += int64(ByBeat[B].Num()) * ByBeat[B + 1].Num();
        for (const int32 K : ByBeat[B]) // each beat's setups ascending: a setup kept on is no cut
        {
            CutViews -= Algo::BinarySearch(ByBeat[B + 1], K) != INDEX_NONE ? 1 : 0;
        }
    }
    if (CutViews > MaxCutViews)
    {
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The setups cover consecutive beats in %lld possible cuts, over the %lld one call judges: "
                                                                           "use fewer beats or subjects. Nothing changed."), CutViews, MaxCutViews), TEXT("COVERAGE_TOO_LARGE"));
        return true;
    }
    TArray<McpSeqAudit::FCutView> Views;
    TMap<FString, int32> Seen;
    TArray<TPair<FIntVector, int32>> Keys; // (beat, from, to) and its view
    for (int32 B = 0; B + 1 < Beats.Num(); ++B)
    {
        for (const int32 K : ByBeat[B])
        {
            for (const int32 L : ByBeat[B + 1])
            {
                if (K == L)
                {
                    continue;
                }
                const McpSeqAudit::FCutView View = CutView(Scene, Setups[K].Camera, Setups[K].HorizontalFov(), Setups[L].Camera, Setups[L].HorizontalFov(), Beats[B + 1].Start);
                const FVector Second = View.Second.Get(FVector::ZeroVector); // set alike in every view: the scene's second subject
                const FString Id = FString::Printf(TEXT("%d>%d|%.17g,%.17g,%.17g|%.17g,%.17g,%.17g|%.17g,%.17g,%.17g"), K, L, View.Main.X, View.Main.Y, View.Main.Z,
                                                   Second.X, Second.Y, Second.Z, View.MainVelocity.X, View.MainVelocity.Y, View.MainVelocity.Z);
                int32 Index = Views.Num();
                if (const int32* Known = Seen.Find(Id))
                {
                    Index = *Known;
                }
                else
                {
                    Seen.Add(Id, Index);
                    Views.Add(View);
                }
                Keys.Add({FIntVector(B, K, L), Index});
            }
        }
    }
    FString RuleError;
    const TArray<McpSeqAudit::FCutJudgement> Judged = McpSeqAudit::JudgeCuts(Views, &RuleError);
    if (!RuleError.IsEmpty())
    {
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The continuity rules did not load: %s"), *RuleError), TEXT("RULES_UNAVAILABLE"));
        return true;
    }
    TSet<FIntVector> Forbidden;
    for (const TPair<FIntVector, int32>& Key : Keys)
    {
        const McpSeqAudit::FCutJudgement& J = Judged[Key.Value];
        if (J.bJump || J.bCrossed || J.bDirectionFlipped)
        {
            Forbidden.Add(Key.Key);
        }
    }
    Model.CutAllowed = [&Forbidden](int32 B, int32 From, int32 To) { return !Forbidden.Contains(FIntVector(B, From, To)); };
    FCoverPlan Plan;
    FString Code;
    if (!SolveCover(Model, Plan, Code, Error))
    {
        TSharedPtr<FJsonObject> Details = McpHandlerUtils::CreateResultObject();
        TArray<TSharedPtr<FJsonValue>> Uncovered;
        for (const int32 B : Plan.Uncovered)
        {
            Uncovered.Add(MakeShared<FJsonValueNumber>(B));
        }
        Details->SetArrayField(TEXT("uncoveredBeats"), Uncovered);
        Details->SetNumberField(TEXT("setupsConsidered"), Setups.Num());
        SendStandardErrorResponse(&Bridge, Socket, RequestId, Code, FString::Printf(TEXT("No coverage: %s; nothing changed."), *Error), Details);
        return true;
    }
    const TArray<FRun> Runs = RunsOf(Beats, Plan);
    TMap<int32, AActor*> Cameras;
    const FFrameRate Display = Sequence->GetMovieScene()->GetDisplayRate();
    TSharedPtr<FJsonObject> Written = McpHandlerUtils::CreateResultObject();
    if (!bDryRun && !WriteCoverage(*Sequence, Setups, Runs, Plan, Prefix, Cameras, Written, Code, Error))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, Code);
        return true;
    }
    const TSharedPtr<FJsonObject> Result = DescribePlan(Scene, Beats, Setups, Runs, Plan, Cameras, Display);
    Result->Values.Append(Written->Values); // the undo block, and the cameras of an earlier run this one replaced
    Result->SetStringField(TEXT("sequencePath"), Sequence->GetOutermost()->GetName());
    Result->SetBoolField(TEXT("dryRun"), bDryRun);
    const bool bPass = Prove(Scene, Beats, Setups, Runs, bDryRun ? nullptr : &Cameras, Display, Result);
    Bridge.SendAutomationResponse(Socket, RequestId, true,
                                  FString::Printf(TEXT("%s %d beat(s) with %d setup(s) of %d placed, %d cut(s); proof %s."), bDryRun ? TEXT("Would cover") : TEXT("Covered"),
                                                  Beats.Num(), Plan.Used.Num(), Setups.Num(), FMath::Max(Runs.Num() - 1, 0), bPass ? TEXT("pass") : TEXT("fail")),
                                  Result);
    return true;
}
} // namespace McpCoverage
