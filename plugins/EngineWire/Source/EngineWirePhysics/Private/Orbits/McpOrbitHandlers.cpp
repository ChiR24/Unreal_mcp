// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics compile_orbits. Every check that can fail comes first: the request (McpOrbitSpec.h), then the
// director (McpOrbitPlace.cpp): its name (actorName, default <centre>_Orbits), its Blueprint (blueprintPath, default
// one of its own) and what happens to an orbit director already placed under the name (reused, or replaced when it
// runs another Blueprint), all by McpPhysicsDirector::PlanDirector, and no body another orbit director already moves.
// Then the director Blueprint is written and saved (McpOrbitRecipe.cpp), and only then the level, as one undo step; a
// step that fails after the Blueprint was written takes the level step back and puts the Blueprint's recipe back
// (McpPhysicsDirector::FRecipeBefore), so a placed director keeps running what it ran. With keepPlayTest a Play test of
// where each body must be at three game times is kept. Last, the system read back is proved by the audit
// (McpOrbitAudit.h) off the game thread, within the request's budget, and the reply follows for the system the level
// still holds then (FindProved).

#include "McpPhysicsDirector.h"
#include "McpPhysicsFindings.h"
#include "Orbits/McpOrbitDirector.h"
#include "Orbits/McpOrbitRequest.h"
#include "Orbits/McpOrbitSpec.h"

#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "GameFramework/Actor.h"

namespace McpOrbit
{
namespace
{
/** Play facts (at windows, judged in the running game only): where each body must be at game times 1, 2 and 3 s,
 *  within ToleranceCm plus two frames of its motion (the Play test steps at 20 fps or faster, and a sample can land a
 *  frame either side of the director's tick). Every body, by its label quoted where it is no plain name. */
TArray<FString> PlayFacts(const FSystem& System, double ToleranceCm)
{
    TArray<FString> Out;
    const double Frame = 2.0 * System.TimeScale / 20.0;
    for (int32 Index = 0; Index < System.Bodies.Num(); ++Index)
    {
        const FString Name = McpPlayTests::AssertionName(System.Bodies[Index].Actor);
        for (const double Seconds : {1.0, 2.0, 3.0})
        {
            const double T = Seconds * System.TimeScale;
            const TV3<double> At = System.CentreAt + Positions(System, T)[Index];
            const double Drift = FMath::Max(Norm(Positions(System, T + Frame)[Index] - Positions(System, T)[Index]), Norm(Positions(System, T - Frame)[Index] - Positions(System, T)[Index]));
            const double Within = ToleranceCm + Drift;
            Out.Add(FString::Printf(TEXT("at %g: (abs(%s.location.x - %.3f) <= %.3f and abs(%s.location.y - %.3f) <= %.3f and abs(%s.location.z - %.3f) <= %.3f)"), Seconds, *Name, At.X,
                                    Within, *Name, At.Y, Within, *Name, At.Z, Within));
        }
    }
    return Out;
}

TArray<TSharedPtr<FJsonValue>> TransferRows(const FSpec& Spec)
{
    TArray<TSharedPtr<FJsonValue>> Out;
    for (const FTransfer& T : Spec.Transfers)
    {
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("craft"), T.Craft);
        Row->SetStringField(TEXT("from"), T.From);
        Row->SetStringField(TEXT("to"), T.To);
        Row->SetNumberField(TEXT("departSeconds"), T.DepartSeconds / Spec.System.TimeScale);
        Row->SetNumberField(TEXT("flightSeconds"), T.FlightSeconds / Spec.System.TimeScale);
        Row->SetNumberField(TEXT("deltaVCmS"), McpPhysicsFindings::Round(T.DeltaVCmS));
        Row->SetNumberField(TEXT("arrivalMissCm"), McpPhysicsFindings::Round(T.ArrivalMissCm));
        Row->SetNumberField(TEXT("lambertIterations"), T.Iterations);
        Out.Add(MakeShared<FJsonValueObject>(Row));
    }
    return Out;
}
} // namespace

bool HandleCompileOrbits(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = OrbitWorld(Bridge, RequestId, Socket, true);
    FString Why, Code;
    FAuditOptions Options;
    FSpec Spec;
    McpPhysicsDirector::FDirectorPlan Plan;
    if (!World)
    {
        return true;
    }
    if (!ReadProofOptions(Payload, Options, Why))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    const McpPhysicsLatent::FDeadline Deadline(Options.BudgetMs / 1000.0);
    if (!ReadOrbitSpec(*World, Payload, Spec, Why, Code) || !PlanOrbitDirector(*World, Payload, Spec, Plan, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return true;
    }
    UBlueprint* Blueprint = McpPhysicsDirector::ActorBlueprint(Plan.Path, true, Role, Why, Code);
    if (!Blueprint)
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return true;
    }
    // the Blueprint is written and saved before the level's undo step opens (a save inside it would break it)
    McpPhysicsDirector::FRecipeBefore Before(Blueprint);
    McpBlueprintBehaviour::FAuthorResult Written = McpBlueprintBehaviour::Author(Bridge, RequestId, Socket, Blueprint->GetPathName(), DirectorRecipe(Spec.System), Before.Snapshot());
    const TSharedPtr<FJsonObject> Report = Written.Report;
    if (!McpPhysicsDirector::AuthoredAndSaved(Written, *Blueprint, Why, Code))
    {
        // Author takes its own failure back in the open Blueprint, but a replaced recipe is only on disk: put back either way
        const FString Back = Before.PutBack();
        Bridge.SendAutomationResponse(Socket, RequestId, false, Why + Back + TEXT(" The level was left as it was."), Report, Code);
        return true;
    }
    for (const TCHAR* Field : {TEXT("results"), TEXT("nodeIds"), TEXT("stepCount"), TEXT("succeeded")})
    {
        Report->RemoveField(Field);
    }
    FSystem Held;
    AActor* Director = PlaceSystem(*World, Plan, Blueprint->GeneratedClass, Spec, Held, Report, Why, Code);
    if (!Director)
    {
        const FString Path = Blueprint->GetPathName(); // read first: putting it back may read the Blueprint back from disk
        const FString Back = Before.PutBack();
        Bridge.SendAutomationResponse(Socket, RequestId, false,
                                      FString::Printf(TEXT("The director Blueprint %s was written and saved, but %s: the level was left as it was.%s"), *Path, *Why, *Back),
                                      Report, Code);
        return true;
    }
    FProved Proved;
    Proved.World = World;
    Proved.Director = Director->GetPathName();
    Proved.System = Held;
    Proved.Placed = Options.Placed = PlacedOf(*Director);
    Report->SetStringField(TEXT("blueprintPath"), Blueprint->GetPathName());
    Report->SetStringField(TEXT("director"), Director->GetActorLabel());
    Report->SetBoolField(TEXT("replaced"), Plan.bReplace);
    Report->SetArrayField(TEXT("transfers"), TransferRows(Spec));
    McpPlayTests::KeepCompiledInto(*Report, Payload, TEXT("animation_physics.compile_orbits"), PlayFacts(Held, FMath::Max(1.0, Options.ToleranceCm)), 3.5);
    const FString Done = FString::Printf(TEXT("Orbits compiled: %d bodies about %s in %s%s, %d transfer(s)"), Spec.Actors.Num(),
                                         Spec.System.Centre.IsEmpty() ? TEXT("a fixed centre") : *Spec.System.Centre, *Director->GetActorLabel(),
                                         Plan.bReplace ? TEXT(" (it replaced the director of that name, which ran another Blueprint)") : TEXT(""), Spec.Transfers.Num());
    ProveOffThread(Bridge, RequestId, TEXT("animation_physics compile_orbits"), Held, Options, Deadline,
                   [Socket, RequestId, Report, Done, Proved](UEngineWireSubsystem& Self, const TSharedPtr<FJsonObject>& Proof) {
                       FString Lost, LostCode;
                       const AActor* Again = FindProved(Proved, Lost, LostCode);
                       if (!Again)
                       {
                           Self.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("%s, but %s: compile again."), *Done, *Lost), Report, LostCode);
                           return;
                       }
                       Proof->SetStringField(TEXT("director"), Again->GetActorLabel());
                       Report->SetStringField(TEXT("verdict"), GetJsonStringField(Proof, TEXT("verdict")));
                       Report->SetObjectField(TEXT("proof"), Proof);
                       Self.SendAutomationResponse(Socket, RequestId, true, Done + TEXT("; proof ") + ProofSentence(Proof) + TEXT(". Press Play to run them."), Report);
                   });
    return true;
}
} // namespace McpOrbit
