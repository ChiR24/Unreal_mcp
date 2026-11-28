// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics compile_orbits and audit_orbits. Compile reads the system asked for (McpOrbitSpec.h), writes the
// orbit director Blueprint (McpOrbitRecipe.cpp; made when blueprintPath names none yet), places or finds the director,
// hands it the bodies and the centre, sets each body Movable and where its orbit starts, and proves what the director
// now holds with the audit (McpOrbitAudit.h). With keepPlayTest it keeps a Play test of where each body must be at
// three game times, so the running game is checked against the model. The audit reads the system back from the placed
// director, so it judges what the game will run.

#include "McpPhysicsFindings.h"
#include "Orbits/McpOrbitAudit.h"
#include "Orbits/McpOrbitDirector.h"
#include "Orbits/McpOrbitSpec.h"

#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Actors/McpActorSpawnHelpers.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "GameFramework/Actor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Misc/PackageName.h"

namespace McpOrbit
{
namespace
{
constexpr const TCHAR* DefaultPath = TEXT("/Game/Orbits/BP_OrbitDirector");

/** The director Blueprint at Path, made (an Actor Blueprint) when nothing is there yet. */
UBlueprint* DirectorBlueprint(const FString& Path, bool bMake, FString& Why, FString& Code)
{
    FString Normalized, Error;
    if (UBlueprint* Found = LoadBlueprintAsset(Path, Normalized, Error))
    {
        if (!FBlueprintEditorUtils::IsActorBased(Found))
        {
            Why = FString::Printf(TEXT("%s is not an Actor Blueprint: the orbit director is an actor placed in the level."), *Path);
            Code = TEXT("NOT_AN_ACTOR_BLUEPRINT");
            return nullptr;
        }
        return Found;
    }
    if (!bMake)
    {
        Why = Error.IsEmpty() ? FString::Printf(TEXT("No Blueprint at %s."), *Path) : Error;
        Code = TEXT("BLUEPRINT_NOT_FOUND");
        return nullptr;
    }
    const FString PackagePath = FPackageName::ObjectPathToPackageName(Path);
    UPackage* Package = McpCreatePackageForNewAsset(PackagePath, Why, Code);
    UBlueprint* Made = Package ? McpNewBlueprint(Package, *FPackageName::GetShortName(PackagePath), AActor::StaticClass()) : nullptr;
    if (!Made)
    {
        Why = Why.IsEmpty() ? FString::Printf(TEXT("Could not make an Actor Blueprint at %s."), *PackagePath) : Why;
        Code = Code.IsEmpty() ? TEXT("CREATE_FAILED") : Code;
        return nullptr;
    }
    FAssetRegistryModule::AssetCreated(Made);
    Made->MarkPackageDirty();
    return Made;
}

/** The placed director: the actor named, else the first of the class. */
AActor* PlacedDirector(UWorld& World, UClass* Class, const FString& Name)
{
    if (!Name.IsEmpty())
    {
        AActor* Named = FindActorByNameInWorldForMcp(&World, Name, true);
        return Named && Named->IsA(Class) ? Named : nullptr;
    }
    TActorIterator<AActor> It(&World, Class);
    return It ? *It : nullptr;
}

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

/** The audit of a placed director, the actors' level locations included. */
TSharedPtr<FJsonObject> AuditDirector(const AActor& Director, const TSharedPtr<FJsonObject>& Payload, FSystem& System, FString& Why)
{
    if (!ReadDirector(Director, System, Why))
    {
        return nullptr;
    }
    FAuditOptions Options;
    Options.SpanSeconds = GetJsonNumberField(Payload, TEXT("spanSeconds"), 0.0) * System.TimeScale;
    Options.PositionErrorCm = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("insertionErrorCm"), 0.0));
    Options.VelocityErrorFraction = FMath::Clamp(GetJsonNumberField(Payload, TEXT("velocityErrorFraction"), 0.0), 0.0, 0.5);
    Options.MaxDepth = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("maxDepth"), 12.0)), 0, 20);
    Options.ToleranceCm = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("toleranceCm"), 1.0));
    const McpRecipeSteps::FVars V(*Director.GetClass(), &Director);
    for (UObject* Each : V.Objects(Vars::Bodies))
    {
        const AActor* Actor = Cast<AActor>(Each);
        Options.Placed.Add(Actor ? TOptional<TV3<double>>(TV3<double>{Actor->GetActorLocation().X, Actor->GetActorLocation().Y, Actor->GetActorLocation().Z}) : TOptional<TV3<double>>());
    }
    const TSharedPtr<FJsonObject> Out = AuditSystem(System, Options);
    Out->SetStringField(TEXT("director"), Director.GetActorLabel());
    return Out;
}

/** Play facts (at windows, judged in the running game only): where each body must be at game times 1, 2 and 3 s,
 *  within ToleranceCm plus two frames of its motion (the Play test steps at 20 fps, and a sample can land a frame
 *  either side of the director's tick). */
TArray<FString> PlayFacts(const FSystem& System, double ToleranceCm, TArray<FString>& Skipped)
{
    TArray<FString> Out;
    const double Frame = 2.0 * System.TimeScale / 20.0;
    for (int32 Index = 0; Index < System.Bodies.Num() && Index < 8; ++Index)
    {
        const FString& Name = System.Bodies[Index].Actor;
        if (Name.Contains(TEXT(" ")) || Name.Contains(TEXT(".")))
        {
            Skipped.Add(Name);
            continue;
        }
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
} // namespace

bool HandleAuditOrbits(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    FString Why, Code;
    UBlueprint* Blueprint = World ? DirectorBlueprint(GetJsonStringField(Payload, TEXT("blueprintPath"), DefaultPath), false, Why, Code) : nullptr;
    if (!Blueprint)
    {
        Bridge.SendAutomationError(Socket, RequestId, World ? Why : TEXT("No editor world."), World ? Code : TEXT("EDITOR_NOT_READY"));
        return true;
    }
    const FString Name = GetJsonStringField(Payload, TEXT("actorName"));
    AActor* Director = PlacedDirector(*World, Blueprint->GeneratedClass, Name);
    FSystem System;
    const TSharedPtr<FJsonObject> Audit = Director ? AuditDirector(*Director, Payload, System, Why) : nullptr;
    if (!Audit)
    {
        Bridge.SendAutomationError(Socket, RequestId, Director ? Why : FString::Printf(TEXT("No placed %s%s in the level."), *Blueprint->GetName(), Name.IsEmpty() ? TEXT("") : *(TEXT(" named ") + Name)),
                                   Director ? TEXT("NOT_AN_ORBIT_DIRECTOR") : TEXT("ACTOR_NOT_FOUND"));
        return true;
    }
    McpHandlerUtils::MarkNoAssetsChanged(Audit);
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Orbits audited: %s (%d bodies)."), *GetJsonStringField(Audit, TEXT("verdict")), System.Bodies.Num()), Audit);
    return true;
}

bool HandleCompileOrbits(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    FString Why, Code;
    FSpec Spec;
    if (!World || !ReadOrbitSpec(*World, Payload, Spec, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, World ? Why : TEXT("No editor world."), World ? Code : TEXT("EDITOR_NOT_READY"));
        return true;
    }
    UBlueprint* Blueprint = DirectorBlueprint(GetJsonStringField(Payload, TEXT("blueprintPath"), DefaultPath), true, Why, Code);
    if (!Blueprint)
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return true;
    }
    McpBlueprintBehaviour::FAuthorResult Written = McpBlueprintBehaviour::Author(Bridge, RequestId, Socket, Blueprint->GetPathName(), DirectorRecipe(Spec.System));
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
    const FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Orbits")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
    const FString Name = GetJsonStringField(Payload, TEXT("actorName"));
    AActor* Director = PlacedDirector(*World, Blueprint->GeneratedClass, Name);
    if (!Director)
    {
        const TV3<double>& C = Spec.System.CentreAt;
        Director = SpawnActorInEditorWorld<AActor>(Blueprint->GeneratedClass, FVector(C.X, C.Y, C.Z), FRotator::ZeroRotator, Name.IsEmpty() ? Blueprint->GetName() : Name);
    }
    if (!Director)
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, TEXT("The director Blueprint was written, but it could not be placed in the level."), Report, TEXT("SPAWN_FAILED"));
        return true;
    }
    Director->Modify();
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
    TArray<TSharedPtr<FJsonValue>> Transfers;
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
        Transfers.Add(MakeShared<FJsonValueObject>(Row));
    }
    Report->SetStringField(TEXT("blueprintPath"), Blueprint->GetPathName());
    Report->SetStringField(TEXT("director"), Director->GetActorLabel());
    Report->SetArrayField(TEXT("transfers"), Transfers);
    Transaction.DescribeInto(Report);
    FSystem Held;
    const TSharedPtr<FJsonObject> Proof = AuditDirector(*Director, Payload, Held, Why);
    if (!Proof)
    {
        // what was written does not read back as the system asked for: a fault of this action, never a verdict
        Bridge.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("The orbits were written, but the director does not read back: %s"), *Why), Report, TEXT("READBACK_FAILED"));
        return true;
    }
    const FString Verdict = GetJsonStringField(Proof, TEXT("verdict"));
    Report->SetStringField(TEXT("verdict"), Verdict);
    Report->SetObjectField(TEXT("proof"), Proof);
    TArray<FString> Skipped;
    McpPlayTests::KeepCompiledInto(*Report, Payload, TEXT("animation_physics.compile_orbits"), PlayFacts(Held, FMath::Max(1.0, GetJsonNumberField(Payload, TEXT("toleranceCm"), 1.0)), Skipped), 3.5);
    Bridge.SendAutomationResponse(Socket, RequestId, true,
                                  FString::Printf(TEXT("Orbits compiled: %d bodies about %s in %s, %d transfer(s); proof %s. Press Play to run them."), Spec.Actors.Num(),
                                                  Spec.System.Centre.IsEmpty() ? TEXT("a fixed centre") : *Spec.System.Centre, *Director->GetActorLabel(), Spec.Transfers.Num(), *Verdict),
                                  Report);
    return true;
}
} // namespace McpOrbit
