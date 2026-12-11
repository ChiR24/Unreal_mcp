// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics audit_soil_sinkage and compile_soil_sinkage (McpSoil.h). The audit reads the call
// (McpSoilSpec.cpp), proves each body's sinkage over the soil box (McpSoilProof.cpp) and reports, writing nothing. The
// compile refuses a proof at fault, a body that may sink without bound and one too stiff to settle under a per-frame
// force; then it lays the heightfield and bedrock (McpSoilBuild.cpp), writes and places the director
// (McpSoilRecipe.cpp) and keeps a Play test: each body comes to rest inside its proven sinkage, and the rut under it
// is as deep.

#include "Soil/McpSoilDirector.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Actors/McpActorSpawnHelpers.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "GameFramework/Actor.h"
#include "McpPhysicsDirector.h"
#include "Misc/PackageName.h"

namespace McpSoil
{
namespace
{
constexpr const TCHAR* DefaultPath = TEXT("/Game/Soil/BP_SoilDirector");

TSharedPtr<FJsonObject> ReadAndProve(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const TSharedPtr<FJsonObject>& Payload,
                                     UWorld*& World, FSpec& Spec, TArray<FSinkage>& Sink)
{
    World = McpHandlerUtils::GetEditorWorld();
    if (!World || McpHandlerUtils::IsPlaySessionRunning())
    {
        Bridge.SendAutomationError(Socket, RequestId, World ? TEXT("Stop Play first: the soil is read from the editor level.") : TEXT("No editor world."), World ? TEXT("PIE_ACTIVE") : TEXT("EDITOR_NOT_READY"));
        return nullptr;
    }
    FString Why, Code;
    if (!ReadSpec(*World, Payload, Spec, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return nullptr;
    }
    for (const FBody& B : Spec.Bodies)
    {
        Sink.Add(Prove(Spec, B));
    }
    return Report(Spec, Sink);
}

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
} // namespace

bool HandleAuditSoil(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = nullptr;
    FSpec Spec;
    TArray<FSinkage> Sink;
    const TSharedPtr<FJsonObject> Out = ReadAndProve(Bridge, RequestId, Socket, Payload, World, Spec, Sink);
    if (Out)
    {
        McpHandlerUtils::MarkNoAssetsChanged(Out);
        Bridge.SendAutomationResponse(Socket, RequestId, true,
                                      FString::Printf(TEXT("Sinkage %s for %d bodies on %s (nothing written)."), *GetJsonStringField(Out, TEXT("verdict")), Spec.Bodies.Num(), *Spec.Soil.Name), Out);
    }
    return true;
}

bool HandleCompileSoil(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = nullptr;
    FSpec Spec;
    TArray<FSinkage> Sink;
    const TSharedPtr<FJsonObject> Report = ReadAndProve(Bridge, RequestId, Socket, Payload, World, Spec, Sink);
    if (!Report)
    {
        return true;
    }
    const FString Verdict = GetJsonStringField(Report, TEXT("verdict"));
    if (Verdict != TEXT("proven") || !Report->GetBoolField(TEXT("settlesInGame")))
    {
        const bool bFault = Verdict == TEXT("fault"), bUnbounded = Verdict == TEXT("unbounded");
        Bridge.SendAutomationResponse(Socket, RequestId, false,
                                      bFault ? TEXT("A sampled soil sank a body outside the proven interval; nothing was written.")
                                      : bUnbounded ? TEXT("A body may sink past its axle or through the soil's depth (see bodies[].why); nothing was written.")
                                                   : TEXT("A body would ring instead of settling under a per-frame soil force (settleRateRadS too high): give it more mass or a softer soil; nothing was written."),
                                      Report, bFault ? TEXT("PROOF_FAULT") : bUnbounded ? TEXT("SOIL_UNBOUNDED") : TEXT("SOIL_TOO_STIFF"));
        return true;
    }
    const FString Prefix = GetJsonStringField(Payload, TEXT("actorName"), TEXT("Soil"));
    const FString Folder = GetJsonStringField(Payload, TEXT("soilFolder"), TEXT("/Game/Soil/") + FPackageName::GetShortName(World->GetOutermost()->GetName()));
    FString Why, Code;
    FBuilt Built;
    if (!BuildSoil(Bridge, RequestId, *World, Spec, Prefix, Folder, Built, Why, Code))
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("The sinkage was proven, but the soil was not laid: %s"), *Why), Report, Code);
        return true;
    }
    UBlueprint* Blueprint = McpPhysicsDirector::ActorBlueprint(GetJsonStringField(Payload, TEXT("blueprintPath"), DefaultPath), true, TEXT("soil director"), Why, Code);
    if (!Blueprint)
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return true;
    }
    McpBlueprintBehaviour::FAuthorResult Written = McpBlueprintBehaviour::Author(Bridge, RequestId, Socket, Blueprint->GetPathName(), DirectorRecipe(Spec, Sink));
    if (!Written.bApplied)
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, Written.Message, Written.Report, Written.ErrorCode);
        return true;
    }
    const FString Name = Prefix + TEXT("_Director");
    AActor* Director = McpPhysicsDirector::Placed(*World, Blueprint->GeneratedClass, Name);
    Director = Director ? Director : SpawnActorInEditorWorld<AActor>(Blueprint->GeneratedClass, FVector(Spec.Min.X, Spec.Min.Y, Spec.Top + 300.0), FRotator::ZeroRotator, Name);
    if (!Director)
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, TEXT("The soil director Blueprint was written, but it could not be placed in the level."), Report, TEXT("SPAWN_FAILED"));
        return true;
    }
    Director->Modify();
    Director->Tags.AddUnique(FName(Tag));
    TArray<UObject*> Bodies;
    for (const FBody& B : Spec.Bodies) Bodies.Add(B.Actor->GetRootComponent());
    SetSoilObjects(*Director, Vars::Bodies, Bodies);
    SetSoilObjects(*Director, Vars::Cells, {Built.Ism});
    SetSoilObjects(*Director, Vars::Ground, {Spec.Ground});
    Director->MarkPackageDirty();
    Report->SetStringField(TEXT("blueprintPath"), Blueprint->GetPathName());
    Report->SetStringField(TEXT("director"), Director->GetActorLabel());
    Report->SetStringField(TEXT("cellsActor"), Built.Cells->GetActorLabel());
    Report->SetStringField(TEXT("bedrock"), Built.Bedrock->GetActorLabel());
    Report->SetStringField(TEXT("material"), Built.Material);
    // the Play test: each body at rest inside its proven sinkage, and the rut under its centre (it keeps the deepest the
    // body went) between that, less a wheel's curve over the half cell its centre may sit off, and the deepest bound
    const double Hold = FMath::Clamp(GetJsonNumberField(Payload, TEXT("playTestHoldSeconds"), 6.0), 2.0, 60.0);
    const FString Label = Director->GetActorLabel();
    TArray<FString> Facts;
    const FString Named = McpPlayTests::AssertionName(Label);
    for (int32 K = 0; K < Spec.Bodies.Num(); ++K)
    {
        const FBody& B = Spec.Bodies[K];
        const double Off = 0.5 * UE_SQRT_2 * Spec.CellCm;
        const double Sag = B.Shape == EShape::Wheel ? B.RadiusCm - FMath::Sqrt(FMath::Max(0.0, B.RadiusCm * B.RadiusCm - Off * Off)) : 0.0;
        Facts.Add(FString::Printf(TEXT("at %g: "), Hold) + SoilWithin(FString::Printf(TEXT("%s.%s%d"), *Named, Vars::SinkPrefix, K), Sink[K].Z.Lo - 0.05, Sink[K].Z.Hi + 0.05));
        Facts.Add(FString::Printf(TEXT("at %g: "), Hold) + SoilWithin(FString::Printf(TEXT("%s.%s%d"), *Named, Vars::RutPrefix, K), Sink[K].Z.Lo - Sag - 0.05, Sink[K].DeepestCm + 0.05));
    }
    McpPlayTests::KeepCompiledInto(*Report, Payload, TEXT("animation_physics.compile_soil_sinkage"), Facts, Hold);
    Bridge.SendAutomationResponse(Socket, RequestId, true,
                                  FString::Printf(TEXT("Soil compiled: %d bodies on %s over %d x %d cells, driven by %s. Press Play to let them sink."), Spec.Bodies.Num(), *Spec.Soil.Name,
                                                  Spec.Nx, Spec.Ny, *Label),
                                  Report);
    return true;
}
} // namespace McpSoil
