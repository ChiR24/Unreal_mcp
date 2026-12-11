// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics compile_flight and audit_flight. Compile reads the aircraft asked for (McpFlightSpec.h), makes
// its body one Chaos flies as the model assumes, trims it, tunes the damping and weathercock derivatives when asked
// until every mode meets MIL-F-8785C Level 1, writes the flight director Blueprint (McpFlightRecipe.cpp), places or
// finds the director, points it at the aircraft, pitches the aircraft to its trim attitude, and proves what the
// director now holds with the audit (McpFlightAudit.h). With keepPlayTest it keeps a Play test of steady level flight
// at three game times, so the running game is checked against the trim. The audit reads the aircraft back from the
// placed director and its body, so it judges what the game will run.

#include "Flight/McpFlightAudit.h"
#include "Flight/McpFlightDirector.h"
#include "Flight/McpFlightProof.h"
#include "Flight/McpFlightSpec.h"
#include "McpPhysicsDirector.h"

#include "Components/PrimitiveComponent.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Play/Tests/McpPlayTests.h"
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
constexpr const TCHAR* DefaultPath = TEXT("/Game/Flight/BP_FlightDirector");

void SetObject(AActor& Director, const TCHAR* Var, UObject* Value)
{
    if (const FObjectPropertyBase* Slot = CastField<FObjectPropertyBase>(Director.GetClass()->FindPropertyByName(Var)))
    {
        Slot->SetObjectPropertyValue_InContainer(&Director, Value);
    }
}

/** The audit of a placed director: the aircraft it flies, read back, at its trim speed. */
TSharedPtr<FJsonObject> AuditFlightDirector(const AActor& Director, const TSharedPtr<FJsonObject>& Payload, TCHAR Category, FTrim& OutTrim, FString& Why)
{
    FAircraft Aircraft;
    double Speed = 0.0;
    FAuditOptions Options;
    if (!ReadDirector(Director, Aircraft, Speed, Options.ProductRatio, Why))
    {
        return nullptr;
    }
    Options.Category = Category;
    Options.GustCms = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("gustCms"), 0.0));
    const TSharedPtr<FJsonObject> Out = AuditAircraft(Aircraft, GetJsonNumberField(Payload, TEXT("speedCms"), Speed), Options, OutTrim);
    Out->SetStringField(TEXT("director"), Director.GetActorLabel());
    return Out;
}

/** Play facts (at windows, judged in the running game only): steady level flight at game times 1, 2 and 3 s: the
 *  height held within ToleranceCm, the pitch within a tenth of a degree, and the distance flown along the heading
 *  within ToleranceCm plus two frames of flight (the Play test steps at 20 fps). */
TArray<FString> PlayFacts(const AActor& Aircraft, const FTrim& Trim, double ToleranceCm)
{
    TArray<FString> Out;
    const FString Name = McpPlayTests::AssertionName(Aircraft.GetActorLabel());
    const FVector Start = Aircraft.GetActorLocation();
    const FVector Heading = FRotator(0.0, Aircraft.GetActorRotation().Yaw, 0.0).Vector();
    const double Within = ToleranceCm + 2.0 * Trim.Speed / 20.0;
    for (const double Seconds : {1.0, 2.0, 3.0})
    {
        const FVector At = Start + Heading * (Trim.Speed * Seconds);
        Out.Add(FString::Printf(TEXT("at %g: (abs(%s.location.z - %.3f) <= %.3f and abs(%s.rotation.pitch - %.4f) <= 0.1 and abs(%s.location.x - %.3f) <= %.3f and abs(%s.location.y - %.3f) <= %.3f)"),
                                Seconds, *Name, Start.Z, ToleranceCm, *Name, FMath::RadiansToDegrees(Trim.Alpha), *Name, At.X, Within, *Name, At.Y, Within));
    }
    return Out;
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
    FString Why, Code;
    UBlueprint* Blueprint = World ? McpPhysicsDirector::ActorBlueprint(GetJsonStringField(Payload, TEXT("blueprintPath"), DefaultPath), false, TEXT("flight director"), Why, Code) : nullptr;
    const TCHAR Category = CategoryOf(Payload);
    if (!Blueprint || !Category)
    {
        Bridge.SendAutomationError(Socket, RequestId, !World ? TEXT("No editor world.") : !Blueprint ? Why : TEXT("category is A, B or C (MIL-F-8785C flight phases)."),
                                   !World ? TEXT("EDITOR_NOT_READY") : !Blueprint ? Code : TEXT("INVALID_ARGUMENT"));
        return true;
    }
    const FString Name = GetJsonStringField(Payload, TEXT("actorName"));
    AActor* Director = McpPhysicsDirector::Placed(*World, Blueprint->GeneratedClass, Name);
    FTrim Trimmed;
    const TSharedPtr<FJsonObject> Audit = Director ? AuditFlightDirector(*Director, Payload, Category, Trimmed, Why) : nullptr;
    if (!Audit)
    {
        Bridge.SendAutomationError(Socket, RequestId, Director ? Why : FString::Printf(TEXT("No placed %s%s in the level."), *Blueprint->GetName(), Name.IsEmpty() ? TEXT("") : *(TEXT(" named ") + Name)),
                                   Director ? TEXT("NOT_A_FLIGHT_DIRECTOR") : TEXT("ACTOR_NOT_FOUND"));
        return true;
    }
    McpHandlerUtils::MarkNoAssetsChanged(Audit);
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Flight audited: %s."), *GetJsonStringField(Audit, TEXT("verdict"))), Audit);
    return true;
}

bool HandleCompileFlight(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    FString Why, Code;
    FSpec Spec;
    if (!World || !ReadFlightSpec(*World, Payload, Spec, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, World ? Why : TEXT("No editor world."), World ? Code : TEXT("EDITOR_NOT_READY"));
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
    UBlueprint* Blueprint = McpPhysicsDirector::ActorBlueprint(GetJsonStringField(Payload, TEXT("blueprintPath"), DefaultPath), true, TEXT("flight director"), Why, Code);
    if (!Blueprint)
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return true;
    }
    McpBlueprintBehaviour::FAuthorResult Written = McpBlueprintBehaviour::Author(Bridge, RequestId, Socket, Blueprint->GetPathName(), DirectorRecipe(Spec.Model, Trimmed));
    if (!Written.bApplied)
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, Written.Message, Written.Report, Written.ErrorCode);
        return true;
    }
    const TSharedPtr<FJsonObject> Report = Written.Report;
    for (const TCHAR* Field : {TEXT("results"), TEXT("nodeIds"), TEXT("stepCount"), TEXT("succeeded")})
    {
        Report->RemoveField(Field);
    }
    FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Flight")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
    const FString Name = GetJsonStringField(Payload, TEXT("actorName"));
    AActor* Director = McpPhysicsDirector::Placed(*World, Blueprint->GeneratedClass, Name);
    if (!Director)
    {
        Director = SpawnActorInEditorWorld<AActor>(Blueprint->GeneratedClass, Spec.Aircraft->GetActorLocation(), FRotator::ZeroRotator, Name.IsEmpty() ? Blueprint->GetName() : Name);
    }
    const bool bPlaced = Director && PrepareBody(Spec, Why);
    if (!bPlaced)
    {
        Transaction.TakeBack();
        Bridge.SendAutomationResponse(Socket, RequestId, false,
                                      Director ? FString::Printf(TEXT("The director Blueprint was written, but the body could not be prepared again: %s The level was left as it was."), *Why)
                                               : FString(TEXT("The director Blueprint was written, but it could not be placed in the level.")),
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
    Report->SetStringField(TEXT("blueprintPath"), Blueprint->GetPathName());
    Report->SetStringField(TEXT("director"), Director->GetActorLabel());
    Report->SetArrayField(TEXT("tuned"), Changed);
    Transaction.DescribeInto(Report);
    FTrim Held;
    const TSharedPtr<FJsonObject> Proof = AuditFlightDirector(*Director, Payload, Spec.Category, Held, Why);
    if (!Proof)
    {
        // what was written does not read back as the aircraft asked for: a fault of this action, never a verdict
        Bridge.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("The flight director was written, but it does not read back: %s"), *Why), Report, TEXT("READBACK_FAILED"));
        return true;
    }
    const FString Verdict = GetJsonStringField(Proof, TEXT("verdict"));
    Report->SetStringField(TEXT("verdict"), Verdict);
    Report->SetObjectField(TEXT("proof"), Proof);
    McpPlayTests::KeepCompiledInto(*Report, Payload, TEXT("animation_physics.compile_flight"), PlayFacts(*Spec.Aircraft, Held, FMath::Max(1.0, GetJsonNumberField(Payload, TEXT("toleranceCm"), 10.0))), 3.5);
    Bridge.SendAutomationResponse(Socket, RequestId, true,
                                  FString::Printf(TEXT("Flight compiled: %s trimmed at %.0f cm/s (%.2f degrees angle of attack, throttle %.2f) by %s; proof %s. Press Play to fly it."),
                                                  *Spec.Aircraft->GetActorLabel(), Held.Speed, FMath::RadiansToDegrees(Held.Alpha), Held.Throttle, *Director->GetActorLabel(), *Verdict),
                                  Report);
    return true;
}
} // namespace McpFlight
