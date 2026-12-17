// Copyright (c) 2025 EngineWire Contributors
//
// compile_soil_sinkage's writes (McpSoilDirector.h), after its plan refused everything it could (McpSoilPlan.cpp): the
// soil's material first (kept when made before, else made and saved: nothing uses it yet), then the director
// Blueprint (written and saved; a later failure puts its recipe back, so a placed director runs what it ran), then the
// level's edits as one undo step (the last build of this prefix taken away, the cells, bedrock and passes placed, the
// bodies made to simulate, the director reused, or placed in place of one that runs another Blueprint, and given them),
// taken back on a failure; the reply says what was written.

#include "Soil/McpSoilDirector.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "McpPhysicsDirector.h"

namespace McpSoil
{
namespace
{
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

void CompileSoil(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const TSharedPtr<FJsonObject>& Payload, UWorld& World,
                 const FSoilPlan& Plan, const FSpec& Spec, const TArray<FSinkage>& Sink, const TSharedPtr<FJsonObject>& Report)
{
    FString Why, Code;
    // the material first: a new one is used by nothing yet, so a failure here leaves the level and its director as they were
    bool bMade = false;
    UMaterial* Material = SoilMaterial(Bridge, RequestId, Plan, Spec.Soil.Name, bMade, Why, Code);
    if (!Material)
    {
        Why.RemoveFromEnd(TEXT("."));
        Bridge.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("Making the soil's material %s failed: %s. The director Blueprint and the level were left as they were."), *Plan.MaterialPath, *Why), Report, Code);
        return;
    }
    Report->SetStringField(TEXT("material"), Material->GetPathName());
    const FString Kept = bMade ? FString::Printf(TEXT(" The soil's material %s was made and saved; it stays."), *Material->GetPathName()) : FString();
    UBlueprint* Blueprint = McpPhysicsDirector::ActorBlueprint(Plan.Director.Path, true, SoilDirectorRole, Why, Code);
    if (!Blueprint)
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, Why + TEXT(" The director Blueprint and the level were not written.") + Kept, Report, Code);
        return;
    }
    Report->SetStringField(TEXT("blueprintPath"), Blueprint->GetPathName());
    McpPhysicsDirector::FRecipeBefore Before(Blueprint);
    const McpBlueprintBehaviour::FAuthorResult Written =
        McpBlueprintBehaviour::Author(Bridge, RequestId, Socket, Blueprint->GetPathName(), DirectorRecipe(Spec, Sink), Before.Snapshot());
    if (!McpPhysicsDirector::AuthoredAndSaved(Written, *Blueprint, Why, Code))
    {
        // Author takes its own failure back in the open Blueprint, but a replaced recipe is only on disk: put back either way
        const FString Back = Before.PutBack();
        Bridge.SendAutomationResponse(Socket, RequestId, false, Why + TEXT(" The level was left as it was.") + Back + Kept, Written.bApplied ? Report : Written.Report, Code);
        return;
    }
    FBuilt Built;
    AActor* Director = nullptr;
    {
        FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Soil Sinkage")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        if (BuildSoil(World, Spec, Plan, *Material, Built, Why, Code))
        {
            // reused when it runs this Blueprint (found again by name: the compile replaced placed instances), else
            // placed, the director of this label that runs another Blueprint taken away first
            Director = McpPhysicsDirector::PlaceDirector(World, Plan.Director, Blueprint->GeneratedClass, FTransform(FVector(Spec.Min.X, Spec.Min.Y, Spec.Top + 300.0)));
            Why = Director ? Why : FString(TEXT("the director could not be placed in the level")), Code = Director ? Code : FString(TEXT("SPAWN_FAILED"));
        }
        if (Director)
        {
            Director->Modify();
            Director->Tags.AddUnique(FName(Tag));
            TArray<UObject*> Bodies;
            for (const FBody& B : Spec.Bodies) Bodies.Add(B.Actor->GetRootComponent());
            SetSoilObjects(*Director, Vars::Bodies, Bodies);
            SetSoilObjects(*Director, Vars::Cells, {Built.Ism});
            SetSoilObjects(*Director, Vars::Ground, {Spec.Ground});
            McpPhysicsDirector::StampLevelBuild(*Director, Vars::Build);
            Director->MarkPackageDirty();
            Transaction.DescribeInto(Report);
        }
        else
        {
            Transaction.TakeBack();
        }
    }
    if (!Director)
    {
        // the level's edits taken back, the Blueprint is put back too, so a placed director runs what it ran
        const FString Path = Blueprint->GetPathName(); // read first: putting it back may read the Blueprint back from disk
        const FString Back = Before.PutBack();
        Bridge.SendAutomationResponse(Socket, RequestId, false,
                                      FString::Printf(TEXT("The soil director Blueprint %s was written, but %s; the level and its bodies were left as they were.%s%s"), *Path, *Why,
                                                      Back.IsEmpty() ? TEXT(" The Blueprint was made by this compile; nothing placed runs it.") : *Back, *Kept),
                                      Report, Code);
        return;
    }
    const FString Label = Director->GetActorLabel();
    Report->SetStringField(TEXT("director"), Label);
    Report->SetStringField(TEXT("cellsActor"), Built.Cells->GetActorLabel());
    Report->SetStringField(TEXT("bedrock"), Built.Bedrock->GetActorLabel());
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
