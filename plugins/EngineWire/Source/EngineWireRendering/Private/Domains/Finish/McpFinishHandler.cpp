// McpFinishHandler.cpp: process_asset process=finish. Every plain slot of a static mesh gets an instance of the finish's material
// (McpFinish.h) that keeps the slot's colour, and the mesh the masks it reads.
#include "Domains/Finish/McpFinish.h"

#include "Domains/AssetWorkflow/Finish/McpMeshMasks.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetOutputs.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Safety/McpSafeOperationsAssetClassification.h"
#include "Safety/McpSafeOperationsAssetSave.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/StaticMesh.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"

namespace McpFinish
{
namespace
{
// The numbers a call may send, each with the parameter it sets and its middle among the surfaces the colours are fitted to; below 0
// there is none, and WriteLook has it from the surface.
struct FAmount
{
    const TCHAR* Field;
    const TCHAR* Parameter;
    double Default;
    double Most;
};
const FAmount Amounts[] = {
    {TEXT("wear"), TEXT("Wear"), 0.3, 1.0}, {TEXT("dirt"), TEXT("Dirt"), 0.5, 1.0}, {TEXT("grain"), TEXT("Grain"), 0.15, 1.0},
    {TEXT("vary"), TEXT("Vary"), 0.3, 1.0}, {TEXT("light"), TEXT("Light"), -1.0, 2.0}};
constexpr double DefaultGrainSize = 5.0; // cm

// What one call writes: every number into an instance it makes, those it was sent into one that is there, whose others may have been tuned
// by hand. Forty models share the material they came with, so an instance is written once.
struct FRun
{
    TMap<FName, float> All, Sent;
    TSet<FString> Written; // by path: a call goes on over many frames, and an instance may be unloaded between two
};

void Write(UMaterialInstanceConstant& Instance, const TMap<FName, float>& Numbers)
{
    for (const TPair<FName, float>& Number : Numbers)
    {
        Instance.SetScalarParameterValueEditorOnly(FMaterialParameterInfo(Number.Key), Number.Value);
    }
}

// The instance of Parent that stands in for Source: itself where it is one, else one beside it, or beside the mesh where Source is the
// engine's. Null with why, as where the call may not write what it would change.
UMaterialInstanceConstant* StandIn(UMaterialInterface& Source, const UStaticMesh& Mesh, UMaterial& Parent, const FRun& Run, FString& OutWhy)
{
    UObject* There = nullptr;
    FString Code;
    if (UMaterialInstanceConstant* Ours = Cast<UMaterialInstanceConstant>(&Source); Ours && Ours->GetMaterial() == &Parent)
    {
        return Run.Sent.Num() == 0 || McpCheckOwnOutputPath(Ours->GetOutermost()->GetName(), Ours->GetClass(), nullptr, There, OutWhy, Code) ? Ours : nullptr;
    }
    FLook Look;
    OutWhy = ReadLook(Source, Look);
    if (!OutWhy.IsEmpty())
    {
        return nullptr;
    }
    const FString From = Source.GetOutermost()->GetName();
    const FString Folder = FPackageName::GetLongPackagePath(McpSafeOperations::IsEngineContentPackage(From) ? Mesh.GetOutermost()->GetName() : From);
    FString Name = Source.GetName();
    Name.RemoveFromStart(TEXT("MI_"));
    Name.RemoveFromStart(TEXT("M_"));
    const FString Package = Folder / (TEXT("MI_") + Name + TEXT("_Finish"));
    if (!McpCheckOwnOutputPath(Package, UMaterialInstanceConstant::StaticClass(), &Source, There, OutWhy, Code))
    {
        return nullptr;
    }
    UMaterialInstanceConstant* Instance = Cast<UMaterialInstanceConstant>(There);
    if (Instance)
    {
        OutWhy = Instance->Parent == &Parent ? FString() : FString::Printf(TEXT("%s stands where its finish would go, and is something else"), *Package);
        return OutWhy.IsEmpty() ? Instance : nullptr;
    }
    UPackage* Made = McpCreatePackageForNewAsset(Package, OutWhy, Code);
    if (!Made)
    {
        return nullptr;
    }
    Instance = NewObject<UMaterialInstanceConstant>(Made, FName(*FPackageName::GetShortName(Package)), RF_Public | RF_Standalone | RF_Transactional);
    Instance->SetParentEditorOnly(&Parent);
    WriteLook(*Instance, Look);
    Write(*Instance, Run.All);
    Instance->BasePropertyOverrides.bOverride_TwoSided = Source.IsTwoSided(); // as most exporters send a model
    Instance->BasePropertyOverrides.TwoSided = Source.IsTwoSided();
    Instance->MarkPackageDirty();
    FAssetRegistryModule::AssetCreated(Instance);
    return Instance;
}

// Every slot of Mesh that can be given the finish, told in Row beside those left as they are.
FString Dress(UStaticMesh& Mesh, FJsonObject& Row, FString& OutCode, UMaterial& Parent, FRun& Run)
{
    TArray<FStaticMaterial> Slots = Mesh.GetStaticMaterials();
    TArray<TSharedPtr<FJsonValue>> Told;
    FString FirstWhy;
    int32 Given = 0;
    for (FStaticMaterial& Slot : Slots)
    {
        FString Why = TEXT("it has no material");
        UMaterialInstanceConstant* Instance = Slot.MaterialInterface ? StandIn(*Slot.MaterialInterface, Mesh, Parent, Run, Why) : nullptr;
        const bool bMade = Instance && !FPackageName::DoesPackageExist(Instance->GetOutermost()->GetName());
        if (Instance && (bMade || Run.Sent.Num() > 0) && !Run.Written.Contains(Instance->GetPathName()))
        {
            Write(*Instance, Run.Sent);
            Instance->PostEditChange();
            Run.Written.Add(Instance->GetPathName());
            if (!McpSafeOperations::McpSafeAssetSave(Instance))
            {
                OutCode = TEXT("SAVE_FAILED");
                return FString::Printf(TEXT("%s could not be saved."), *Instance->GetPathName());
            }
        }
        const TSharedRef<FJsonObject> One = MakeShared<FJsonObject>();
        One->SetStringField(TEXT("slot"), Slot.MaterialSlotName.ToString());
        if (Instance)
        {
            Slot.MaterialInterface = Instance;
            One->SetStringField(TEXT("material"), Instance->GetOutermost()->GetName());
            ++Given;
        }
        else
        {
            One->SetStringField(TEXT("left"), Why);
            FirstWhy = FirstWhy.IsEmpty() ? Why : FirstWhy;
        }
        Told.Add(MakeShared<FJsonValueObject>(One));
    }
    Row.SetArrayField(TEXT("slots"), Told);
    if (Given == 0)
    {
        OutCode = TEXT("NOTHING_TO_FINISH");
        return FString::Printf(TEXT("No material of %s can be given the finish: %s."), *Mesh.GetName(), *FirstWhy);
    }
    Mesh.SetStaticMaterials(Slots);
    return FString();
}
} // namespace

bool HandleFinishModel(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                       TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const TSharedRef<FRun> Run = MakeShared<FRun>();
    const auto Take = [&Run, &Payload](const TCHAR* Field, const TCHAR* Parameter, double Value)
    {
        Run->All.Add(Parameter, float(Value));
        if (Payload->HasField(Field))
        {
            Run->Sent.Add(Parameter, float(Value));
        }
    };
    for (const FAmount& Amount : Amounts)
    {
        if (Amount.Default >= 0.0 || Payload->HasField(Amount.Field))
        {
            Take(Amount.Field, Amount.Parameter, FMath::Clamp(GetJsonNumberField(Payload, Amount.Field, Amount.Default), 0.0, Amount.Most));
        }
    }
    Take(TEXT("grainSize"), TEXT("GrainScale"), 1.0 / FMath::Max(0.05, GetJsonNumberField(Payload, TEXT("grainSize"), DefaultGrainSize)));
    FString Why;
    UMaterial* Parent = SharedMaterial(Why);
    if (!Parent)
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, TEXT("FINISH_MATERIAL_FAILED"));
        return true;
    }
    const auto Each = [Run, Parent = TWeakObjectPtr<UMaterial>(Parent)](UStaticMesh& Mesh, FJsonObject& Row, FString& OutCode)
    {
        if (Parent.IsValid())
        {
            return Dress(Mesh, Row, OutCode, *Parent, *Run);
        }
        OutCode = TEXT("FINISH_MATERIAL_FAILED");
        return FString(TEXT("The finish's material was unloaded meanwhile: call again."));
    };
    return McpMeshMasks::BakeMeshes(Bridge, RequestId, Payload, Socket, TEXT("finish_model"), TEXT("The finish is on"), Each);
}
} // namespace McpFinish
