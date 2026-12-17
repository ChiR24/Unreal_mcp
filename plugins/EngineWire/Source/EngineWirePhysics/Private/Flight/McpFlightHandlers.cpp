// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics compile_flight and audit_flight. Compile reads the aircraft asked for (McpFlightSpec.h), settles
// which director and Blueprint it writes before writing anything (each aircraft gets its own: McpFlightDirectors.cpp),
// makes its body one Chaos flies as the model assumes, trims it, tunes the damping and weathercock derivatives when
// asked until every mode meets MIL-F-8785C Level 1, writes the flight director Blueprint (McpFlightRecipe.cpp), places
// the director (McpPhysicsDirector::PlaceDirector: reused, or replacing one that runs another Blueprint), points it at
// the aircraft, pitches the aircraft to its trim attitude, all in one undo step taken back on failure (the Blueprint's
// recipe put back with it), and proves what the director now holds with the audit (McpFlightAudit.h), off the game
// thread. With keepPlayTest it keeps a Play test of steady level flight at three game times, so the running game is
// checked against the trim. The audit reads the aircraft back from the placed director and the body of its aircraft,
// so it judges what the game will run. The body is read from the aircraft whenever it is needed, never kept: an undo
// reruns a Blueprint aircraft's construction script, which makes its root anew.

#include "Flight/McpFlightAudit.h"
#include "Flight/McpFlightDirector.h"
#include "Flight/McpFlightProof.h"
#include "Flight/McpFlightSpec.h"
#include "McpPhysicsDirector.h"

#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "GameFramework/Actor.h"

namespace McpFlight
{
namespace
{
void SetObject(AActor& Director, const TCHAR* Var, UObject* Value)
{
    if (const FObjectPropertyBase* Slot = CastField<FObjectPropertyBase>(Director.GetClass()->FindPropertyByName(Var)))
    {
        Slot->SetObjectPropertyValue_InContainer(&Director, Value);
    }
}

TCHAR CategoryOf(const TSharedPtr<FJsonObject>& Payload)
{
    const FString Text = GetJsonStringField(Payload, TEXT("category"), TEXT("B")).ToUpper();
    return Text.Len() == 1 && FString(TEXT("ABC")).Contains(Text) ? Text[0] : TCHAR(0);
}

/** The level step, inside the compile's transaction once the director Blueprint compiled to Class: the director placed
 *  (reused or replacing, McpPhysicsDirector::PlaceDirector) and pointed at the aircraft, the aircraft's body prepared
 *  again and the aircraft pitched to the trim attitude. False with Why (what went wrong, to follow "but ") and Code;
 *  the caller then takes the transaction back. */
bool PlaceFlight(UWorld& World, const McpPhysicsDirector::FDirectorPlan& Plan, UClass* Class, FSpec& Spec, const FTrim& Trimmed, AActor*& OutDirector, AActor*& OutAircraft,
                 FString& Why, FString& Code)
{
    // found again by name when the Blueprint compile reinstanced it
    AActor* Aircraft = Spec.Aircraft.Get() ? Spec.Aircraft.Get() : FindActorByNameInWorldForMcp(&World, Spec.AircraftLabel, true);
    AActor* Director = Aircraft ? McpPhysicsDirector::PlaceDirector(World, Plan, Class, FTransform(Aircraft->GetActorLocation())) : nullptr;
    FString Unprepared;
    if (!Director || !PrepareBody(*Aircraft, Spec, Unprepared))
    {
        Why = !Aircraft ? FString::Printf(TEXT("the aircraft %s left the level while it compiled."), *Spec.AircraftLabel)
              : !Director ? FString(TEXT("it could not be placed in the level."))
                          : FString::Printf(TEXT("the body could not be prepared again: %s"), *Unprepared);
        Code = !Aircraft ? TEXT("ACTOR_NOT_FOUND") : !Director ? TEXT("SPAWN_FAILED") : TEXT("NO_PHYSICS_BODY");
        return false;
    }
    Director->Modify();
    SetObject(*Director, Vars::Aircraft, Aircraft);
    // the director reads its body from the aircraft when Play begins: a body held here would go stale the first time a
    // Blueprint aircraft's construction script reruns (moved in the editor, the level reopened)
    SetObject(*Director, Vars::Body, nullptr);
    McpPhysicsDirector::StampLevelBuild(*Director, Vars::Build);
    Director->MarkPackageDirty();
    // the trim attitude: wings level, the nose up by the trim angle of attack (the flight path is level)
    Aircraft->Modify();
    Aircraft->SetActorRotation(FRotator(FMath::RadiansToDegrees(Trimmed.Alpha), Aircraft->GetActorRotation().Yaw, 0.0), ETeleportType::TeleportPhysics);
    OutDirector = Director, OutAircraft = Aircraft;
    return true;
}
} // namespace

bool HandleAuditFlight(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    const TCHAR Category = CategoryOf(Payload);
    if (!World || !Category)
    {
        Bridge.SendAutomationError(Socket, RequestId, !World ? TEXT("No editor world.") : TEXT("category is A, B or C (MIL-F-8785C flight phases)."), !World ? TEXT("EDITOR_NOT_READY") : TEXT("INVALID_ARGUMENT"));
        return true;
    }
    FString Why, Code;
    AActor* Director = AuditedDirector(*World, Payload, Why, Code);
    FAuditInput Input;
    // a director whose level holds another build does nothing in Play: there is no flight to prove
    if (Director && !McpPhysicsDirector::LevelHoldsBuild(*Director, Vars::Build, Why))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, TEXT("BUILD_MISMATCH"));
        return true;
    }
    if (!Director || !ReadAudit(*Director, Payload, Category, Input, Why))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Director ? FString(TEXT("NOT_A_FLIGHT_DIRECTOR")) : Code);
        return true;
    }
    // ReadAudit read the body of the aircraft the director flies, so it flies one
    const FFlightAgain Again(*Director, *FlownBy(*Director));
    AuditLatent(Bridge, RequestId, TEXT("animation_physics audit_flight"), Input, [Socket, RequestId, Again](UEngineWireSubsystem& Self, FAuditRun& Run) {
        AActor* Aircraft = nullptr;
        const AActor* Found = Again.Find(Aircraft);
        if (!Found)
        {
            Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s or the aircraft it flies left the level before the audit finished: audit again."), *Again.DirectorLabel),
                                     TEXT("ACTOR_NOT_FOUND"));
            return;
        }
        Run.Report->SetStringField(TEXT("director"), Found->GetActorLabel());
        McpHandlerUtils::MarkNoAssetsChanged(Run.Report);
        Self.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Flight audited: %s."), *GetJsonStringField(Run.Report, TEXT("verdict"))), Run.Report);
    });
    return true;
}

bool HandleCompileFlight(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World || McpHandlerUtils::IsPlaySessionRunning())
    {
        Bridge.SendAutomationError(Socket, RequestId, World ? TEXT("Stop Play first: the aircraft is compiled in the editor level.") : TEXT("No editor world."), World ? TEXT("PIE_ACTIVE") : TEXT("EDITOR_NOT_READY"));
        return true;
    }
    FString Why, Code;
    FSpec Spec;
    McpPhysicsDirector::FDirectorPlan Plan;
    if (!ReadFlightSpec(*World, Payload, Spec, Why, Code) || !PlanFlightDirector(*World, Payload, Spec, Plan, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return true;
    }
    // the trim needs the mass and inertia Chaos gives the prepared body: the body is prepared and trimmed in a trial
    // that is taken back, so a refusal up to the director's Blueprint (written and saved, as orbits does) leaves the
    // body as it was, and the level's one undo step prepares it again below. Taking the trial back reruns a Blueprint
    // aircraft's construction script, which makes its root anew, so PrepareBody reads the body from the aircraft each time.
    bool bPrepared = false;
    FTrim Trimmed;
    {
        FMcpScopedEditorTransaction Trial(FText::FromString(TEXT("Compile Flight Trim")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        bPrepared = PrepareBody(*Spec.Aircraft.Get(), Spec, Why); // read just now by ReadFlightSpec
        Trimmed = bPrepared ? Trim(Spec.Model, Spec.Speed) : FTrim();
        Trial.TakeBack();
    }
    if (!bPrepared || !Trimmed.bTrimmed)
    {
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s The body was left as it was."), bPrepared ? *Trimmed.Why : *Why), bPrepared ? TEXT("NO_TRIM") : TEXT("NO_PHYSICS_BODY"));
        return true;
    }
    TArray<TSharedPtr<FJsonValue>> Changed;
    if (Spec.bTune)
    {
        const FTuning Tuned = TuneModes(Spec.Model, Spec.Speed, LimitsFor(Spec.Category), {Cmq, Clp, Cnr, Cnb, Clb});
        for (const FString& Each : Tuned.Changed)
        {
            Changed.Add(MakeShared<FJsonValueString>(Each));
        }
        Trimmed = Trim(Spec.Model, Spec.Speed);
    }
    UBlueprint* Blueprint = McpPhysicsDirector::ActorBlueprint(Plan.Path, true, TEXT("flight director"), Why, Code);
    if (!Blueprint)
    {
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s Nothing was written: the body was left as it was."), *Why), Code);
        return true;
    }
    // what the Blueprint held before, put back when a later step fails: a placed director keeps flying what it flew
    McpPhysicsDirector::FRecipeBefore Before(Blueprint);
    McpBlueprintBehaviour::FAuthorResult Written =
        McpBlueprintBehaviour::Author(Bridge, RequestId, Socket, Blueprint->GetPathName(), DirectorRecipe(Spec.Model, Trimmed), Before.Snapshot());
    if (!McpPhysicsDirector::AuthoredAndSaved(Written, *Blueprint, Why, Code))
    {
        // Author takes its own failure back in the open Blueprint, but a replaced recipe is only on disk: put back either way
        const FString Back = Before.PutBack();
        Bridge.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("%s The level was left as it was.%s"), *Why, *Back), Written.Report, Code);
        return true;
    }
    const TSharedPtr<FJsonObject> Report = Written.Report;
    for (const TCHAR* Field : {TEXT("results"), TEXT("nodeIds"), TEXT("stepCount"), TEXT("succeeded")})
    {
        Report->RemoveField(Field);
    }
    Report->SetStringField(TEXT("blueprintPath"), Blueprint->GetPathName());
    FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Flight")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
    AActor* Director = nullptr;
    AActor* Aircraft = nullptr;
    FAuditInput Input;
    const bool bPlaced = PlaceFlight(*World, Plan, Blueprint->GeneratedClass, Spec, Trimmed, Director, Aircraft, Why, Code);
    // what was written must read back as the aircraft asked for: a fault of this action, never a verdict
    FString Unread;
    if (!bPlaced || !ReadAudit(*Director, Payload, Spec.Category, Input, Unread))
    {
        Transaction.TakeBack();
        const FString Path = Blueprint->GetPathName(); // read first: putting it back may read the Blueprint back from disk
        const FString Back = Before.PutBack();
        const FString What = bPlaced ? FString::Printf(TEXT("the placed director does not read back: %s"), *Unread) : Why;
        Bridge.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("The director Blueprint %s was written, but %s The level was left as it was.%s"), *Path, *What, *Back),
                                      Report, bPlaced ? FString(TEXT("READBACK_FAILED")) : Code);
        return true;
    }
    Report->SetStringField(TEXT("director"), Director->GetActorLabel());
    Report->SetArrayField(TEXT("tuned"), Changed);
    Transaction.DescribeInto(Report);
    const TArray<FString> Facts = PlayFacts(*Aircraft, Trim(Input.Aircraft, Input.Speed), FMath::Max(1.0, GetJsonNumberField(Payload, TEXT("toleranceCm"), 10.0)));
    const FFlightAgain Again(*Director, *Aircraft);
    AuditLatent(Bridge, RequestId, TEXT("animation_physics compile_flight"), Input, [Socket, RequestId, Payload, Report, Facts, Again](UEngineWireSubsystem& Self, FAuditRun& Run) {
        // found again by name: a Blueprint compile while the proof ran reinstances the placed director
        AActor* Flown = nullptr;
        const AActor* Flier = Again.Find(Flown);
        if (!Flier)
        {
            Self.SendAutomationResponse(Socket, RequestId, false, TEXT("The flight director was written and placed, but the aircraft or its director left the level before the proof finished: compile again."), Report, TEXT("ACTOR_NOT_FOUND"));
            return;
        }
        const FString Verdict = GetJsonStringField(Run.Report, TEXT("verdict"));
        Run.Report->SetStringField(TEXT("director"), Flier->GetActorLabel());
        Report->SetStringField(TEXT("verdict"), Verdict);
        Report->SetObjectField(TEXT("proof"), Run.Report);
        McpPlayTests::KeepCompiledInto(*Report, Payload, TEXT("animation_physics.compile_flight"), Facts, 3.5);
        Self.SendAutomationResponse(Socket, RequestId, true,
                                    FString::Printf(TEXT("Flight compiled: %s trimmed at %.0f cm/s (%.2f degrees angle of attack, throttle %.2f) by %s; proof %s. Press Play to fly it."), *Flown->GetActorLabel(),
                                                    Run.Trimmed.Speed, FMath::RadiansToDegrees(Run.Trimmed.Alpha), Run.Trimmed.Throttle, *Flier->GetActorLabel(), *Verdict),
                                    Report);
    });
    return true;
}
} // namespace McpFlight
