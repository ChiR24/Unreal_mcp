// Copyright (c) 2025 EngineWire Contributors
//
// compile_soil_sinkage's writes (McpSoilDirector.h). The plan, before any write: the director's label, its own
// Blueprint (one per level and director unless the call names one), the soil's material, each inside the caller's
// paths; room for the Blueprint, and the claim (a class that already serves another director is never rewritten, since
// every instance reads the soil from its graph and defaults); a ground with a mesh at its root for the bodies to pass.
// Then the assets (the director Blueprint, the soil's material, each saved), then the level's edits as one undo step
// (the last build of this prefix taken away, the cells, bedrock and passes placed, the bodies made to simulate, the
// director placed and given them), taken back on a failure; the reply says what was written.

#include "Soil/McpSoilDirector.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Actors/McpActorSpawnHelpers.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "McpPhysicsDirector.h"
#include "Misc/PackageName.h"

namespace McpSoil
{
namespace
{
const TCHAR* const SoilRole = TEXT("soil director");

void SetSoilObjects(AActor& Director, const TCHAR* Name, const TArray<UObject*>& Items)
{
    if (const FArrayProperty* Array = CastField<FArrayProperty>(Director.GetClass()->FindPropertyByName(Name)))
    {
        const FObjectPropertyBase* Inner = CastField<FObjectPropertyBase>(Array->Inner);
        FScriptArrayHelper Helper(Array, Array->ContainerPtrToValuePtr<void>(&Director));
        Helper.Resize(Items.Num());
        for (int32 Index = 0; Inner && Index < Items.Num(); ++Index)
        {
            Inner->SetObjectPropertyValue(Helper.GetRawPtr(Index), Items[Index]);
        }
    }
    else if (const FObjectPropertyBase* Slot = CastField<FObjectPropertyBase>(Director.GetClass()->FindPropertyByName(Name)))
    {
        Slot->SetObjectPropertyValue_InContainer(&Director, Items.Num() > 0 ? Items[0] : nullptr);
    }
}

FString SoilWithin(const FString& Var, double Lo, double Hi) { return FString::Printf(TEXT("(%s >= %.4f and %s <= %.4f)"), *Var, Lo, *Var, Hi); }

/** The Play test: at the hold, each body at rest inside its proven sinkage, and the rut under its centre (it keeps the
 *  deepest the body went) between that, less a wheel's curve over the half cell its centre may sit off, and the
 *  deepest bound. */
TArray<FString> SoilFacts(const FSpec& Spec, const TArray<FSinkage>& Sink, const FString& Label, double Hold)
{
    TArray<FString> Facts;
    const FString Named = McpPlayTests::AssertionName(Label);
    for (int32 K = 0; K < Spec.Bodies.Num(); ++K)
    {
        const FBody& B = Spec.Bodies[K];
        const double Off = 0.5 * UE_SQRT_2 * Spec.CellCm;
        const double Sag = B.Shape == EShape::Wheel ? B.RadiusCm - FMath::Sqrt(FMath::Max(0.0, B.RadiusCm * B.RadiusCm - Off * Off)) : 0.0;
        Facts.Add(FString::Printf(TEXT("at %g: "), Hold) + SoilWithin(FString::Printf(TEXT("%s.%s%d"), *Named, Vars::SinkPrefix, K), Sink[K].Z.Lo - SettleCm, Sink[K].Z.Hi + SettleCm));
        Facts.Add(FString::Printf(TEXT("at %g: "), Hold) + SoilWithin(FString::Printf(TEXT("%s.%s%d"), *Named, Vars::RutPrefix, K), Sink[K].Z.Lo - Sag - SettleCm, Sink[K].DeepestCm + SettleCm));
    }
    return Facts;
}
} // namespace

bool PlanSoil(UWorld& World, const TSharedPtr<FJsonObject>& Payload, const FSpec& Spec, FSoilPlan& Out, FString& Why, FString& Code)
{
    Out.Prefix = GetJsonStringField(Payload, TEXT("actorName"));
    Out.Prefix = Out.Prefix.IsEmpty() ? FString(TEXT("Soil")) : Out.Prefix;
    Out.Name = Out.Prefix + TEXT("_Director");
    Out.BlueprintPath = GetJsonStringField(Payload, TEXT("blueprintPath"));
    Out.BlueprintPath = Out.BlueprintPath.IsEmpty() ? McpPhysicsDirector::OwnBlueprintPath(World, TEXT("/Game/Soil"), Out.Name) : Out.BlueprintPath;
    Out.Folder = GetJsonStringField(Payload, TEXT("soilFolder"), TEXT("/Game/Soil/") + FPackageName::GetShortName(World.GetOutermost()->GetName()));
    Out.MaterialPath = Out.Folder / SoilMaterialName(Spec.Soil.Name);
    if (!Cast<UPrimitiveComponent>(Spec.Ground->GetRootComponent()))
    {
        // each body's pass joins it to the ground's root: the collision the soil stands in for
        Why = FString::Printf(TEXT("ground: '%s' has no mesh at its root for the bodies to pass through (the soil holds them up instead); nothing was written."),
                              *Spec.Ground->GetActorLabel());
        Code = TEXT("INVALID_ARGUMENT");
        return false;
    }
    for (const FString& Package : {FPackageName::ObjectPathToPackageName(Out.BlueprintPath), Out.MaterialPath})
    {
        if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(Package))
        {
            Why = FString::Printf(TEXT("%s lies outside the paths this caller may write; nothing was written."), *Package), Code = TEXT("PATH_NOT_PERMITTED");
            return false;
        }
    }
    if (!McpPhysicsDirector::CanHoldActorBlueprint(Out.BlueprintPath, SoilRole, Why, Code))
    {
        return false;
    }
    FString NoWhy, NoCode;
    const UBlueprint* Found = McpPhysicsDirector::ActorBlueprint(Out.BlueprintPath, false, SoilRole, NoWhy, NoCode);
    const FString& Name = Out.Name;
    return !Found || McpPhysicsDirector::Claim(*Found, World, [&Name](const AActor& Each) { return Each.GetActorLabel() == Name || Each.GetName() == Name; }, SoilRole, Why, Code);
}

void CompileSoil(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const TSharedPtr<FJsonObject>& Payload, UWorld& World,
                 const FSoilPlan& Plan, const FSpec& Spec, const TArray<FSinkage>& Sink, const TSharedPtr<FJsonObject>& Report)
{
    FString Why, Code;
    UBlueprint* Blueprint = McpPhysicsDirector::ActorBlueprint(Plan.BlueprintPath, true, SoilRole, Why, Code);
    if (!Blueprint)
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, Why + TEXT(" Nothing was written."), Report, Code);
        return;
    }
    const McpBlueprintBehaviour::FAuthorResult Written = McpBlueprintBehaviour::Author(Bridge, RequestId, Socket, Blueprint->GetPathName(), DirectorRecipe(Spec, Sink));
    if (!Written.bApplied)
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, Written.Message, Written.Report, Written.ErrorCode);
        return;
    }
    Report->SetStringField(TEXT("blueprintPath"), Blueprint->GetPathName());
    if (!GetJsonBoolField(Written.Report, TEXT("saved")))
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false,
                                      FString::Printf(TEXT("The soil director Blueprint %s was written but could not be saved (it stays changed in the editor, unsaved); the level was left as it was."),
                                                      *Blueprint->GetPathName()),
                                      Report, TEXT("SAVE_FAILED"));
        return;
    }
    UMaterial* Material = SoilMaterial(Bridge, RequestId, Plan, Spec.Soil.Name, Why, Code);
    if (!Material)
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false,
                                      FString::Printf(TEXT("The soil director Blueprint %s was written, but the soil's material was not: %s. The level was left as it was."), *Blueprint->GetPathName(), *Why),
                                      Report, Code);
        return;
    }
    FBuilt Built;
    AActor* Director = nullptr;
    {
        FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Soil Sinkage")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        if (BuildSoil(World, Spec, Plan, *Material, Built, Why, Code))
        {
            Director = McpPhysicsDirector::Placed(World, Blueprint->GeneratedClass, Plan.Name);
            Director = Director ? Director : SpawnActorInEditorWorld<AActor>(Blueprint->GeneratedClass, FVector(Spec.Min.X, Spec.Min.Y, Spec.Top + 300.0), FRotator::ZeroRotator, Plan.Name);
            Why = Director ? Why : FString(TEXT("the director could not be placed in the level")), Code = Director ? Code : FString(TEXT("SPAWN_FAILED"));
        }
        if (!Director)
        {
            Transaction.TakeBack();
            Bridge.SendAutomationResponse(Socket, RequestId, false,
                                          FString::Printf(TEXT("The soil director Blueprint %s and the material %s were written, but %s; the level and its bodies were left as they were."),
                                                          *Blueprint->GetPathName(), *Material->GetPathName(), *Why),
                                          Report, Code);
            return;
        }
        Director->Modify();
        Director->Tags.AddUnique(FName(Tag));
        TArray<UObject*> Bodies;
        for (const FBody& B : Spec.Bodies) Bodies.Add(B.Actor->GetRootComponent());
        SetSoilObjects(*Director, Vars::Bodies, Bodies);
        SetSoilObjects(*Director, Vars::Cells, {Built.Ism});
        SetSoilObjects(*Director, Vars::Ground, {Spec.Ground});
        Director->MarkPackageDirty();
        Transaction.DescribeInto(Report);
    }
    const FString Label = Director->GetActorLabel();
    Report->SetStringField(TEXT("director"), Label);
    Report->SetStringField(TEXT("cellsActor"), Built.Cells->GetActorLabel());
    Report->SetStringField(TEXT("bedrock"), Built.Bedrock->GetActorLabel());
    Report->SetStringField(TEXT("material"), Material->GetPathName());
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    for (int32 K = 0; Report->TryGetArrayField(TEXT("bodies"), Rows) && K < Rows->Num() && K < Built.Before.Num(); ++K)
    {
        (*Rows)[K]->AsObject()->SetObjectField(TEXT("before"), Built.Before[K]);
    }
    // held until the slowest sampled soil of every body has settled (McpSoilProof.cpp), unless the call says how long
    double Slowest = 0.0;
    for (const FSinkage& S : Sink) Slowest = FMath::Max(Slowest, S.SettleSeconds);
    const double Hold = Payload->HasField(TEXT("playTestHoldSeconds")) ? FMath::Clamp(GetJsonNumberField(Payload, TEXT("playTestHoldSeconds"), 6.0), 2.0, MaxHoldSeconds) : HoldFor(Slowest);
    McpPlayTests::KeepCompiledInto(*Report, Payload, TEXT("animation_physics.compile_soil_sinkage"), SoilFacts(Spec, Sink, Label, Hold), Hold);
    Bridge.SendAutomationResponse(Socket, RequestId, true,
                                  FString::Printf(TEXT("Soil compiled: %d bodies on %s over %d x %d cells, driven by %s. Press Play to let them sink."), Spec.Bodies.Num(), *Spec.Soil.Name,
                                                  Spec.Nx, Spec.Ny, *Label),
                                  Report);
}
} // namespace McpSoil
