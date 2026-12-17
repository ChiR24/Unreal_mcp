// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics compile_orbits. Every check that can fail comes first: the request (McpOrbitSpec.h), the
// director's name (actorName, default <centre>_Orbits) and Blueprint (blueprintPath, default one of its own,
// McpPhysicsDirector::OwnBlueprintPath), which no other director may already use (Claim). Then the director Blueprint
// is written and saved (McpOrbitRecipe.cpp), and only then the level, as one undo step: the director placed or found,
// set to the class defaults just written and handed the bodies and the centre, each body set Movable where its orbit
// starts; what the director now holds is read back and must be the system asked for, else the level is put back. With
// keepPlayTest a Play test of where each body must be at three game times is kept. Last, the system read back is
// proved by the audit (McpOrbitAudit.h) off the game thread, within the request's budget, and the reply follows.

#include "McpPhysicsDirector.h"
#include "McpPhysicsFindings.h"
#include "Orbits/McpOrbitDirector.h"
#include "Orbits/McpOrbitRequest.h"
#include "Orbits/McpOrbitSpec.h"

#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Engine/Blueprint.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Actors/McpActorSpawnHelpers.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "GameFramework/Actor.h"
#include "Misc/PackageName.h"

namespace McpOrbit
{
namespace
{
void SetActors(AActor& Director, const TArray<AActor*>& Bodies, AActor* Centre)
{
    if (const FArrayProperty* Array = CastField<FArrayProperty>(Director.GetClass()->FindPropertyByName(Vars::Bodies)))
    {
        const FObjectPropertyBase* Inner = CastField<FObjectPropertyBase>(Array->Inner);
        FScriptArrayHelper Helper(Array, Array->ContainerPtrToValuePtr<void>(&Director));
        Helper.Resize(Bodies.Num());
        for (int32 Index = 0; Inner && Index < Bodies.Num(); ++Index)
        {
            Inner->SetObjectPropertyValue(Helper.GetRawPtr(Index), Bodies[Index]);
        }
    }
    if (const FObjectPropertyBase* Slot = CastField<FObjectPropertyBase>(Director.GetClass()->FindPropertyByName(Vars::Centre)))
    {
        Slot->SetObjectPropertyValue_InContainer(&Director, Centre);
    }
}

/** The system just written as the class defaults, over any value the placed director kept from before. */
void ResetToDefaults(AActor& Director)
{
    const UObject* Defaults = Director.GetClass()->GetDefaultObject();
    for (const TCHAR* Name : {Vars::CentreAt, Vars::TimeScale, Vars::CentreRadius, Vars::KeepOut, Vars::Radii, Vars::Clock, Vars::Parent, Vars::A, Vars::E,
                              Vars::B, Vars::N, Vars::M0, Vars::Px, Vars::Py, Vars::Pz, Vars::Qx, Vars::Qy, Vars::Qz})
    {
        if (const FProperty* Prop = Director.GetClass()->FindPropertyByName(Name))
        {
            Prop->CopyCompleteValue_InContainer(&Director, Defaults);
        }
    }
}

/** Whether Held, read back from the director, is the system Asked (to rounding). */
bool SameSystem(const FSystem& Held, const FSystem& Asked)
{
    const auto Near = [](double A, double B) { return FMath::Abs(A - B) <= 1e-12 * FMath::Max(1.0, FMath::Max(FMath::Abs(A), FMath::Abs(B))); };
    if (Held.Bodies.Num() != Asked.Bodies.Num() || !Near(Held.TimeScale, Asked.TimeScale))
    {
        return false;
    }
    for (int32 Index = 0; Index < Held.Bodies.Num(); ++Index)
    {
        const FBody& H = Held.Bodies[Index];
        const FBody& S = Asked.Bodies[Index];
        if (H.Parent != S.Parent || !Near(H.El.A, S.El.A) || !Near(H.El.E, S.El.E) || !Near(H.El.M0, S.El.M0) || !Near(H.N, S.N) || !Near(H.B, S.B))
        {
            return false;
        }
    }
    return true;
}

/** Whether Actor is the director this compile owns: the one named Name. */
bool IsNamed(const AActor& Actor, const FString& Name)
{
    return Actor.GetActorLabel().Equals(Name, ESearchCase::IgnoreCase) || Actor.GetName().Equals(Name, ESearchCase::IgnoreCase);
}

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

/** Name's director where the level may have one: the actor named Name is free to be it when there is none, or when it
 *  is an instance of the Blueprint at Path (this director, compiled again). */
bool NameIsFree(UWorld& World, const FString& Name, const FString& Path, FString& Why)
{
    const AActor* Named = FindActorByNameInWorldForMcp(&World, Name, true);
    const UBlueprint* Of = Named ? Cast<UBlueprint>(Named->GetClass()->ClassGeneratedBy) : nullptr;
    if (!Named || (Of && Of->GetOutermost()->GetName() == FPackageName::ObjectPathToPackageName(Path)))
    {
        return true;
    }
    Why = FString::Printf(TEXT("actorName '%s' is taken by an actor that is no director of %s: give the orbit director another actorName."), *Name, *Path);
    return false;
}
} // namespace

bool HandleCompileOrbits(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = OrbitWorld(Bridge, RequestId, Socket);
    FString Why, Code;
    FAuditOptions Options;
    FSpec Spec;
    if (!World)
    {
        return true;
    }
    if (!ReadProofOptions(Payload, Options, Why) || !ReadOrbitSpec(*World, Payload, Spec, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code.IsEmpty() ? TEXT("INVALID_ARGUMENT") : *Code);
        return true;
    }
    const McpPhysicsLatent::FDeadline Deadline(Options.BudgetMs / 1000.0);
    const FString Name = GetJsonStringField(Payload, TEXT("actorName"), Spec.System.Centre.IsEmpty() ? FString(TEXT("Orbits")) : Spec.System.Centre + TEXT("_Orbits"));
    const FString Path = GetJsonStringField(Payload, TEXT("blueprintPath"), McpPhysicsDirector::OwnBlueprintPath(*World, BlueprintRoot, Name));
    if (!NameIsFree(*World, Name, Path, Why))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, TEXT("NAME_TAKEN"));
        return true;
    }
    UBlueprint* Blueprint = McpPhysicsDirector::ActorBlueprint(Path, true, Role, Why, Code);
    if (!Blueprint || !McpPhysicsDirector::Claim(*Blueprint, *World, [&Name](const AActor& Actor) { return IsNamed(Actor, Name); }, Role, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return true;
    }
    // the Blueprint is written and saved before the level's undo step opens (a save inside it would break it)
    McpBlueprintBehaviour::FAuthorResult Written = McpBlueprintBehaviour::Author(Bridge, RequestId, Socket, Blueprint->GetPathName(), DirectorRecipe(Spec.System));
    const TSharedPtr<FJsonObject> Report = Written.Report;
    if (!Written.bApplied || !GetJsonBoolField(Report, TEXT("saved")))
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false,
                                      Written.bApplied ? FString::Printf(TEXT("The director Blueprint %s was written but could not be saved; the level was left unchanged."), *Blueprint->GetPathName())
                                                       : Written.Message,
                                      Report, Written.bApplied ? TEXT("SAVE_FAILED") : *Written.ErrorCode);
        return true;
    }
    for (const TCHAR* Field : {TEXT("results"), TEXT("nodeIds"), TEXT("stepCount"), TEXT("succeeded")})
    {
        Report->RemoveField(Field);
    }
    FSystem Held;
    AActor* Director = nullptr;
    {
        FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Orbits")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        Director = McpPhysicsDirector::Placed(*World, Blueprint->GeneratedClass, Name);
        const TV3<double>& C = Spec.System.CentreAt;
        Director = Director ? Director : SpawnActorInEditorWorld<AActor>(Blueprint->GeneratedClass, FVector(C.X, C.Y, C.Z), FRotator::ZeroRotator, Name);
        if (!Director)
        {
            Transaction.TakeBack();
            Bridge.SendAutomationResponse(Socket, RequestId, false, TEXT("The director Blueprint was written and saved, but the director could not be placed: the level was left unchanged."),
                                          Report, TEXT("SPAWN_FAILED"));
            return true;
        }
        Director->Modify();
        ResetToDefaults(*Director);
        SetActors(*Director, Spec.Actors, Spec.Centre);
        Director->MarkPackageDirty();
        const TArray<TV3<double>> Start = Positions(Spec.System, 0.0);
        for (int32 Index = 0; Index < Spec.Actors.Num(); ++Index)
        {
            AActor* Body = Spec.Actors[Index];
            Body->Modify();
            if (USceneComponent* Root = Body->GetRootComponent())
            {
                Root->Modify();
                Root->SetMobility(EComponentMobility::Movable);
            }
            const TV3<double> At = Spec.System.CentreAt + Start[Index];
            Body->SetActorLocation(FVector(At.X, At.Y, At.Z), false, nullptr, ETeleportType::TeleportPhysics);
        }
        if (!ReadDirector(*Director, Held, Why) || !SameSystem(Held, Spec.System))
        {
            // what was written does not read back as the system asked for: a fault of this action, never a verdict
            Transaction.TakeBack();
            Bridge.SendAutomationResponse(Socket, RequestId, false,
                                          FString::Printf(TEXT("The director Blueprint was written and saved, but the placed director does not read back as the system asked for (%s): the level was left unchanged."),
                                                          Why.IsEmpty() ? TEXT("other values") : *Why),
                                          Report, TEXT("READBACK_FAILED"));
            return true;
        }
        Transaction.DescribeInto(Report);
    }
    Options.Placed = PlacedOf(*Director);
    Report->SetStringField(TEXT("blueprintPath"), Blueprint->GetPathName());
    Report->SetStringField(TEXT("director"), Director->GetActorLabel());
    Report->SetArrayField(TEXT("transfers"), TransferRows(Spec));
    McpPlayTests::KeepCompiledInto(*Report, Payload, TEXT("animation_physics.compile_orbits"), PlayFacts(Held, FMath::Max(1.0, Options.ToleranceCm)), 3.5);
    const FString Done = FString::Printf(TEXT("Orbits compiled: %d bodies about %s in %s, %d transfer(s)"), Spec.Actors.Num(),
                                         Spec.System.Centre.IsEmpty() ? TEXT("a fixed centre") : *Spec.System.Centre, *Director->GetActorLabel(), Spec.Transfers.Num());
    const TWeakObjectPtr<AActor> Kept(Director);
    ProveOffThread(Bridge, RequestId, TEXT("animation_physics compile_orbits"), Held, Options, Deadline,
                   [Socket, RequestId, Report, Done, Kept](UEngineWireSubsystem& Self, const TSharedPtr<FJsonObject>& Proof) {
                       if (!Kept.IsValid())
                       {
                           Self.SendAutomationResponse(Socket, RequestId, false,
                                                       Done + TEXT(", but the director left the level while its proof ran (undone or deleted): compile again."), Report,
                                                       TEXT("ACTOR_NOT_FOUND"));
                           return;
                       }
                       Proof->SetStringField(TEXT("director"), Kept->GetActorLabel());
                       Report->SetStringField(TEXT("verdict"), GetJsonStringField(Proof, TEXT("verdict")));
                       Report->SetObjectField(TEXT("proof"), Proof);
                       Self.SendAutomationResponse(Socket, RequestId, true, Done + TEXT("; proof ") + ProofSentence(Proof) + TEXT(". Press Play to run them."), Report);
                   });
    return true;
}
} // namespace McpOrbit
