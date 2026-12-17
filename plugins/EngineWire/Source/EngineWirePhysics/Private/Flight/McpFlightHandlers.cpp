// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics compile_flight and audit_flight. Compile reads the aircraft asked for (McpFlightSpec.h), settles
// which director and Blueprint it writes before writing anything (each aircraft gets its own: McpFlightDirectors.cpp),
// makes its body one Chaos flies as the model assumes, trims it, tunes the damping and weathercock derivatives when
// asked until every mode meets MIL-F-8785C Level 1, writes the flight director Blueprint (McpFlightRecipe.cpp), places
// or finds the director, points it at the aircraft, pitches the aircraft to its trim attitude, all in one undo step
// taken back on failure, and proves what the director now holds with the audit (McpFlightAudit.h), off the game thread.
// With keepPlayTest it keeps a Play test of steady level flight at three game times, so the running game is checked
// against the trim. The audit reads the aircraft back from the placed director and its body, so it judges what the
// game will run.

#include "Flight/McpFlightAudit.h"
#include "Flight/McpFlightDirector.h"
#include "Flight/McpFlightProof.h"
#include "Flight/McpFlightSpec.h"
#include "McpPhysicsDirector.h"

#include "Components/PrimitiveComponent.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Engine/Blueprint.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Actors/McpActorSpawnHelpers.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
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
    const AActor* Director = AuditedDirector(*World, Payload, Why, Code);
    FAuditInput Input;
    if (!Director || !ReadAudit(*Director, Payload, Category, Input, Why))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Director ? FString(TEXT("NOT_A_FLIGHT_DIRECTOR")) : Code);
        return true;
    }
    const FString Label = Director->GetActorLabel();
    AuditLatent(Bridge, RequestId, TEXT("animation_physics audit_flight"), Input, [Socket, RequestId, Label](UEngineWireSubsystem& Self, FAuditRun& Run) {
        Run.Report->SetStringField(TEXT("director"), Label);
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
    FPlacement Place;
    if (!ReadFlightSpec(*World, Payload, Spec, Why, Code) || !PlaceDirector(*World, Payload, Spec, Place, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return true;
    }
    // the trim needs the mass and inertia Chaos gives the prepared body: the body is prepared and trimmed in a trial
    // that is taken back, so a refusal up to the director's Blueprint (written and saved, as orbits does) leaves the
    // body as it was, and the level's one undo step prepares it again below
    bool bPrepared = false;
    FTrim Trimmed;
    {
        FMcpScopedEditorTransaction Trial(FText::FromString(TEXT("Compile Flight Trim")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        bPrepared = PrepareBody(Spec, Why);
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
    UBlueprint* Blueprint = McpPhysicsDirector::ActorBlueprint(Place.Path, true, TEXT("flight director"), Why, Code);
    if (!Blueprint)
    {
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s Nothing was written: the body was left as it was."), *Why), Code);
        return true;
    }
    McpBlueprintBehaviour::FAuthorResult Written = McpBlueprintBehaviour::Author(Bridge, RequestId, Socket, Blueprint->GetPathName(), DirectorRecipe(Spec.Model, Trimmed));
    if (!McpPhysicsDirector::AuthoredAndSaved(Written, *Blueprint, Why, Code))
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("%s The level was left as it was."), *Why), Written.Report, Code);
        return true;
    }
    const TSharedPtr<FJsonObject> Report = Written.Report;
    for (const TCHAR* Field : {TEXT("results"), TEXT("nodeIds"), TEXT("stepCount"), TEXT("succeeded")})
    {
        Report->RemoveField(Field);
    }
    Report->SetStringField(TEXT("blueprintPath"), Blueprint->GetPathName());
    FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Flight")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
    // found again by name: the compile above replaced the placed instances of the Blueprint, Place.Director among them
    AActor* Director = Place.Director ? McpPhysicsDirector::Placed(*World, Blueprint->GeneratedClass, Place.Name) : nullptr;
    Director = Director ? Director : SpawnActorInEditorWorld<AActor>(Blueprint->GeneratedClass, Spec.Aircraft->GetActorLocation(), FRotator::ZeroRotator, Place.Name);
    const bool bPlaced = Director && PrepareBody(Spec, Why);
    if (!bPlaced)
    {
        Transaction.TakeBack();
        Bridge.SendAutomationResponse(Socket, RequestId, false,
                                      Director ? FString::Printf(TEXT("The director Blueprint %s was written, but the body could not be prepared again: %s The level was left as it was."), *Blueprint->GetPathName(), *Why)
                                               : FString::Printf(TEXT("The director Blueprint %s was written, but it could not be placed in the level. The level was left as it was."), *Blueprint->GetPathName()),
                                      Report, Director ? TEXT("NO_PHYSICS_BODY") : TEXT("SPAWN_FAILED"));
        return true;
    }
    Director->Modify();
    SetObject(*Director, Vars::Aircraft, Spec.Aircraft);
    SetObject(*Director, Vars::Body, Spec.Body);
    Director->MarkPackageDirty();
    // the trim attitude: wings level, the nose up by the trim angle of attack (the flight path is level)
    Spec.Aircraft->Modify();
    Spec.Aircraft->SetActorRotation(FRotator(FMath::RadiansToDegrees(Trimmed.Alpha), Spec.Aircraft->GetActorRotation().Yaw, 0.0), ETeleportType::TeleportPhysics);
    FAuditInput Input;
    if (!ReadAudit(*Director, Payload, Spec.Category, Input, Why))
    {
        // what was written does not read back as the aircraft asked for: a fault of this action, never a verdict
        Transaction.TakeBack();
        Bridge.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("The director Blueprint %s was written, but the placed director does not read back: %s The level was left as it was."), *Blueprint->GetPathName(), *Why),
                                      Report, TEXT("READBACK_FAILED"));
        return true;
    }
    Report->SetStringField(TEXT("director"), Director->GetActorLabel());
    Report->SetArrayField(TEXT("tuned"), Changed);
    Transaction.DescribeInto(Report);
    const TArray<FString> Facts = PlayFacts(*Spec.Aircraft, Trim(Input.Aircraft, Input.Speed), FMath::Max(1.0, GetJsonNumberField(Payload, TEXT("toleranceCm"), 10.0)));
    const TWeakObjectPtr<AActor> Aircraft(Spec.Aircraft), Placed(Director);
    AuditLatent(Bridge, RequestId, TEXT("animation_physics compile_flight"), Input, [Socket, RequestId, Payload, Report, Facts, Aircraft, Placed](UEngineWireSubsystem& Self, FAuditRun& Run) {
        if (!Aircraft.IsValid() || !Placed.IsValid())
        {
            Self.SendAutomationResponse(Socket, RequestId, false, TEXT("The flight director was written and placed, but the aircraft or its director left the level before the proof finished: compile again."), Report, TEXT("ACTOR_NOT_FOUND"));
            return;
        }
        const FString Verdict = GetJsonStringField(Run.Report, TEXT("verdict"));
        Run.Report->SetStringField(TEXT("director"), Placed->GetActorLabel());
        Report->SetStringField(TEXT("verdict"), Verdict);
        Report->SetObjectField(TEXT("proof"), Run.Report);
        McpPlayTests::KeepCompiledInto(*Report, Payload, TEXT("animation_physics.compile_flight"), Facts, 3.5);
        Self.SendAutomationResponse(Socket, RequestId, true,
                                    FString::Printf(TEXT("Flight compiled: %s trimmed at %.0f cm/s (%.2f degrees angle of attack, throttle %.2f) by %s; proof %s. Press Play to fly it."), *Aircraft->GetActorLabel(),
                                                    Run.Trimmed.Speed, FMath::RadiansToDegrees(Run.Trimmed.Alpha), Run.Trimmed.Throttle, *Placed->GetActorLabel(), *Verdict),
                                    Report);
    });
    return true;
}
} // namespace McpFlight
