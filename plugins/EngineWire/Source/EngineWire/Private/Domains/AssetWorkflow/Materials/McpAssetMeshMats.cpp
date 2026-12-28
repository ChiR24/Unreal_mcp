// Copyright (c) 2025 EngineWire Contributors
//
// process_asset process=mesh_materials. A mesh imported with every slot on the grid material shows it in every
// placement, and a component override fixes one placement at a time. This writes the materials into the mesh asset
// itself. Every entry is checked first and the valid ones are applied in ONE rebuild of the mesh; the reply names what
// each slot holds afterwards and each entry it refused, so a typo in one slot never reads as success.

#include "Domains/AssetWorkflow/Materials/McpAssetMeshMats.h"
#include "Domains/AssetWorkflow/Optimization/McpAssetNanite.h"
#include "Domains/AssetWorkflow/Optimization/McpMeshEditStep.h"
#include "Safety/McpSafeOperationsAssetClassification.h"
#include "Domains/AssetWorkflow/Materials/McpAssetMeshMatSlots.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"

#include "PhysicsEngine/BodySetup.h"
#include "SkeletalMeshTypes.h"
#include "StaticMeshCompiler.h"
#include "UObject/UnrealType.h"

namespace McpMeshMaterials
{
namespace
{
// One edit of the mesh, as the details panel makes it: the render data is rebuilt once, however many slots changed.
void ApplyToStaticMesh(UStaticMesh* Mesh, const TArray<FAssignment>& Assignments)
{
    FProperty* Property = UStaticMesh::StaticClass()->FindPropertyByName(UStaticMesh::GetStaticMaterialsName());
    Mesh->Modify();
    Mesh->PreEditChange(Property);
    for (const FAssignment& Assignment : Assignments)
    {
        FStaticMaterial& Slot = Mesh->GetStaticMaterials()[Assignment.Index];
        Slot.MaterialInterface = Assignment.Material;
        if (Slot.MaterialSlotName == NAME_None) Slot.MaterialSlotName = Assignment.Material->GetFName();
    }
    FPropertyChangedEvent Changed(Property);
    Mesh->PostEditChangeProperty(Changed);
    // The build can run on a worker: finish it before the package is saved.
    TArray<UStaticMesh*> Building;
    Building.Add(Mesh);
    FStaticMeshCompilingManager::Get().FinishCompilation(Building);
    if (UBodySetup* BodySetup = Mesh->GetBodySetup()) BodySetup->CreatePhysicsMeshes();
}

void ApplyToSkeletalMesh(USkeletalMesh* Mesh, const TArray<FAssignment>& Assignments)
{
    // Rebuilds the render data and re-registers the components when the scope ends.
    FScopedSkeletalMeshPostEditChange ScopedPostEditChange(Mesh);
    Mesh->Modify();
    for (const FAssignment& Assignment : Assignments)
    {
        Mesh->GetMaterials()[Assignment.Index].MaterialInterface = Assignment.Material;
    }
}
} // namespace

static McpMaterialUsage::FEnsured UsagesFor(const FMeshSlots& Slots, const TArray<FAssignment>& Assignments)
{
    // A slot one of the mesh's morph targets moves needs the morph target usage too: with that morph playing, the engine
    // draws the default material where it is missing.
    const TSet<int32> Morphed = McpMaterialUsage::MorphSlots(Slots.Skeletal);
    const FMeshNaniteSettings* const Nanite = McpAssetNanite::SettingsOf(Slots.Static ? static_cast<UObject*>(Slots.Static) : Slots.Skeletal);
    TArray<UMaterialInterface*> Given, GivenMorphed, ByNanite;
    for (const FAssignment& Assignment : Assignments)
    {
        Given.Add(Assignment.Material);
        if (Morphed.Contains(Assignment.Index)) GivenMorphed.Add(Assignment.Material);
        const EBlendMode Blend = Assignment.Material->GetBlendMode();
        if (Nanite && Nanite->bEnabled && (Blend == BLEND_Opaque || Blend == BLEND_Masked)) ByNanite.Add(Assignment.Material);
    }
    McpMaterialUsage::FEnsured Usage;
    const auto Need = [&Usage](const TArray<UMaterialInterface*>& Materials, EMaterialUsage Flag)
    {
        const McpMaterialUsage::FEnsured Now = McpMaterialUsage::Ensure(Materials, Flag);
        for (UMaterialInterface* Owner : Now.Set) Usage.Set.AddUnique(Owner);
        Usage.Missing.Append(Now.Missing);
        if (Materials.Num() > 0) Usage.Usage += (Usage.Usage.IsEmpty() ? TEXT("") : TEXT(", ")) + Now.Usage;
    };
    if (Slots.Skeletal)
    {
        Need(Given, MATUSAGE_SkeletalMesh);
        Need(GivenMorphed, MATUSAGE_MorphTargets);
    }
    Need(ByNanite, MATUSAGE_Nanite);
    return Usage;
}

McpMaterialUsage::FEnsured GiveUsages(UObject* Mesh)
{
    FMeshSlots Slots;
    Slots.Static = Cast<UStaticMesh>(Mesh);
    Slots.Skeletal = Cast<USkeletalMesh>(Mesh);
    TArray<FAssignment> Held;
    for (int32 Index = 0; (Slots.Static || Slots.Skeletal) && Index < Slots.Num(); ++Index)
    {
        if (UMaterialInterface* const Material = Slots.Material(Index)) Held.Add({Index, Material});
    }
    return Held.Num() > 0 ? UsagesFor(Slots, Held) : McpMaterialUsage::FEnsured();
}

// The usages go to the materials before the edit: the editor gives each instance a missing one by itself as it draws the mesh again,
// and saves none.
McpMaterialUsage::FEnsured ApplyAssignments(const FMeshSlots& Slots, const TArray<FAssignment>& Assignments)
{
    const McpMaterialUsage::FEnsured Usage = UsagesFor(Slots, Assignments);
    if (Slots.Static) ApplyToStaticMesh(Slots.Static, Assignments);
    else ApplyToSkeletalMesh(Slots.Skeletal, Assignments);
    return Usage;
}

void ReportUsage(const FMeshSlots& Slots, const McpMaterialUsage::FEnsured& Usage, bool bSave, FJsonObject& Out)
{
    const FString Kind = Slots.Static ? TEXT("naniteUsage") : TEXT("skeletalUsage");
    TArray<FString> Set, Missing = Usage.Missing;
    for (UMaterialInterface* Owner : Usage.Set)
    {
        if (bSave && !McpMaterialUsage::SaveOwner(Owner))
        {
            Missing.Add(FString::Printf(TEXT("%s (%s): set in memory only, its asset could not be saved"), *Owner->GetPathName(), *Usage.Usage));
            continue;
        }
        Set.Add(Owner->GetPathName());
    }
    if (Set.Num() > 0) Out.SetArrayField(Kind + TEXT("Set"), McpHandlerUtils::ToJsonStringArray(Set));
    if (Missing.Num() > 0) Out.SetArrayField(Kind + TEXT("Missing"), McpHandlerUtils::ToJsonStringArray(Missing));
}

void WarnUndrawn(const FMeshSlots& Slots, const TSharedPtr<FJsonObject>& Resp)
{
    UObject* Mesh = Slots.Static ? static_cast<UObject*>(Slots.Static) : Slots.Skeletal;
    const FMeshNaniteSettings* Nanite = McpAssetNanite::SettingsOf(Mesh);
    const FString Slot = Nanite && Nanite->bEnabled ? McpAssetNanite::Undrawn(Mesh) : FString();
    if (!Slot.IsEmpty())
    {
        McpHandlerUtils::AppendWarning(Resp, Slot + TEXT(" Turn Nanite off for this mesh (asset.nanite_rebuild_mesh, enabled false), or give the slot an opaque or masked material."));
    }
}

bool HandleSetMeshMaterials(UEngineWireSubsystem* Bridge, const FString& RequestId,
                            const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    auto Fail = [&](const FString& Message, const TCHAR* Code)
    {
        Bridge->SendAutomationError(Socket, RequestId, Message, Code);
        return true;
    };

    FString AssetPath;
    Payload->TryGetStringField(TEXT("assetPath"), AssetPath);
    const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
    static const TArray<TSharedPtr<FJsonValue>> None;
    const bool bStructure = Payload->HasField(TEXT("addSlots")) || Payload->HasField(TEXT("lodSections"));
    if (!Payload->TryGetArrayField(TEXT("materials"), Entries) || Entries == nullptr || Entries->Num() == 0)
    {
        if (!bStructure) return Fail(TEXT("materials, addSlots or lodSections required: materials [{slot, materialPath}, ...]"), TEXT("INVALID_ARGUMENT"));
        Entries = &None;
    }
    bool bSave = true;
    Payload->TryGetBoolField(TEXT("save"), bSave);
    const TArray<TSharedPtr<FJsonValue>>* Paths = nullptr;
    if (AssetPath.IsEmpty() && Payload->TryGetArrayField(TEXT("assetPaths"), Paths) && Paths && Paths->Num() > 0)
    {
        if (bStructure) return Fail(TEXT("addSlots and lodSections change one mesh: send assetPath"), TEXT("INVALID_ARGUMENT"));
        return SetOnManyMeshes(Bridge, RequestId, Socket, *Paths, *Entries, bSave);
    }
    if (AssetPath.IsEmpty()) return Fail(TEXT("assetPath or assetPaths required"), TEXT("INVALID_ARGUMENT"));
    const FString SafePath = SanitizeProjectRelativePath(AssetPath);
    if (SafePath.IsEmpty()) return Fail(McpPathRefusalMessage(TEXT("assetPath"), AssetPath), TEXT("SECURITY_VIOLATION"));

    UObject* Asset = McpLoadAsset(SafePath);
    FMeshSlots Slots;
    Slots.Static = Cast<UStaticMesh>(Asset);
    Slots.Skeletal = Cast<USkeletalMesh>(Asset);
    if (!Asset) return Fail(FString::Printf(TEXT("No mesh asset at %s"), *AssetPath), TEXT("ASSET_NOT_FOUND"));
    if (!Slots.Static && !Slots.Skeletal)
    {
        return Fail(FString::Printf(TEXT("%s is a %s, not a static or skeletal mesh"), *AssetPath, *Asset->GetClass()->GetName()),
                    TEXT("TYPE_MISMATCH"));
    }
    // Engine meshes are shared by the editor itself and by every project on this engine.
    if (McpSafeOperations::IsEngineContentPackage(Asset->GetOutermost()->GetName()))
    {
        return Fail(TEXT("Engine content is not changed: duplicate the mesh into /Game and set the copy's materials."), TEXT("ENGINE_CONTENT"));
    }

    // New slots and LOD sections first, so materials can name a new slot; then every material entry before it changes.
    TArray<FAssignment> Assignments;
    TArray<TSharedPtr<FJsonValue>> Refused;
    TArray<FString> RefusalLines;
    const int32 SlotsBefore = Slots.Num();
    const FMcpMeshHandOver Step(Asset, TEXT("set materials"));
    const bool bStructureChanged = ApplySlotStructure(Slots, Payload, Refused, RefusalLines);
    for (int32 Position = 0; Position < Entries->Num(); ++Position)
    {
        const TSharedPtr<FJsonObject>* EntryPtr = nullptr;
        const TSharedPtr<FJsonValue>& Raw = (*Entries)[Position];
        TSharedPtr<FJsonValue> SlotValue;
        FString MaterialText;
        FString Reason;
        FString Code;
        int32 Index = INDEX_NONE;
        UMaterialInterface* Material = nullptr;
        if (!Raw.IsValid() || !Raw->TryGetObject(EntryPtr) || EntryPtr == nullptr || !EntryPtr->IsValid())
        {
            Reason = TEXT("an entry must be an object {slot, materialPath}");
            Code = TEXT("INVALID_ENTRY");
        }
        else
        {
            SlotValue = (*EntryPtr)->TryGetField(TEXT("slot"));
            (*EntryPtr)->TryGetStringField(TEXT("materialPath"), MaterialText);
            if (ResolveSlot(Slots, SlotValue, Index, Reason, Code)) Material = LoadMaterial(MaterialText, Reason, Code);
        }
        if (Material)
        {
            FAssignment Assignment;
            Assignment.Index = Index;
            Assignment.Material = Material;
            Assignments.Add(Assignment);
            continue;
        }
        TSharedPtr<FJsonObject> Entry = McpHandlerUtils::CreateResultObject();
        Entry->SetStringField(TEXT("list"), TEXT("materials"));
        Entry->SetNumberField(TEXT("index"), Position);
        if (SlotValue.IsValid()) Entry->SetField(TEXT("slot"), SlotValue);
        Entry->SetStringField(TEXT("materialPath"), MaterialText);
        Entry->SetStringField(TEXT("code"), Code);
        Entry->SetStringField(TEXT("reason"), Reason);
        Refused.Add(MakeShared<FJsonValueObject>(Entry));
        RefusalLines.Add(FString::Printf(TEXT("entry %d: %s"), Position, *Reason));
    }

    TArray<UMaterialInterface*> Before;
    for (int32 Index = 0; Index < Slots.Num(); ++Index) Before.Add(Index < SlotsBefore ? Slots.Material(Index) : nullptr);
    bool bAnyChange = false;
    for (const FAssignment& Assignment : Assignments)
    {
        bAnyChange = bAnyChange || Before[Assignment.Index] != Assignment.Material;
    }
    McpMaterialUsage::FEnsured Usage;
    if (bAnyChange)
    {
        Usage = ApplyAssignments(Slots, Assignments);
        Asset->MarkPackageDirty();
    }
    TSet<int32> Changed;
    for (int32 Index = 0; Index < Slots.Num(); ++Index)
    {
        if (Slots.Material(Index) != Before[Index]) Changed.Add(Index);
    }
    // A save request also writes an earlier unsaved change; a clean package is skipped.
    const FString SaveSkippedReason = bSave ? FString() : FString(TEXT("save was false"));
    const bool bSaved = SaveSkippedReason.IsEmpty() && SaveLoadedAssetThrottled(Asset);

    TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
    Resp->SetStringField(TEXT("assetPath"), SafePath);
    Resp->SetStringField(TEXT("assetType"), Slots.Static ? TEXT("StaticMesh") : TEXT("SkeletalMesh"));
    Resp->SetArrayField(TEXT("materialSlots"), Slots.Table(Changed));
    if (Slots.Static && bStructure) Resp->SetArrayField(TEXT("lodSections"), LodSectionTable(*Slots.Static));
    Resp->SetBoolField(TEXT("structureChanged"), bStructureChanged);
    Resp->SetNumberField(TEXT("applied"), Assignments.Num());
    Resp->SetNumberField(TEXT("changed"), Changed.Num());
    Resp->SetArrayField(TEXT("refused"), Refused);
    Resp->SetBoolField(TEXT("saved"), bSaved);
    if (!SaveSkippedReason.IsEmpty()) Resp->SetStringField(TEXT("saveSkippedReason"), SaveSkippedReason);
    ReportUsage(Slots, Usage, SaveSkippedReason.IsEmpty(), *Resp);
    WarnUndrawn(Slots, Resp);
    McpHandlerUtils::AddVerification(Resp, Asset);

    if (Refused.Num() > 0)
    {
        Bridge->SendAutomationResponse(Socket, RequestId, false,
                                       FString::Printf(TEXT("Set %d of %d material slot(s) on %s; refused %s"), Assignments.Num(),
                                                       Entries->Num(), *SafePath, *JoinCapped(RefusalLines, TEXT(" (see refused)"))),
                                       Resp, Assignments.Num() > 0 || bStructureChanged ? TEXT("MATERIAL_SLOTS_PARTIAL") : TEXT("MATERIAL_SLOTS_REFUSED"));
        return true;
    }
    if (SaveSkippedReason.IsEmpty() && !bSaved)
    {
        Bridge->SendAutomationResponse(Socket, RequestId, false,
                                       FString::Printf(TEXT("Materials were set on %s but the mesh could not be saved"), *SafePath),
                                       Resp, TEXT("SAVE_FAILED"));
        return true;
    }
    Bridge->SendAutomationResponse(Socket, RequestId, true,
                                   bStructureChanged ? FString::Printf(TEXT("Changed the slots or LOD sections of %s (%d slot material(s) set)"), *SafePath, Changed.Num())
                                   : Changed.Num() > 0 ? FString::Printf(TEXT("Set %d material slot(s) on %s"), Changed.Num(), *SafePath)
                                                     : FString::Printf(TEXT("Every requested slot of %s already held its material"), *SafePath),
                                   Resp);
    return true;
}
} // namespace McpMeshMaterials
