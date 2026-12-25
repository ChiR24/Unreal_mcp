#include "Domains/Geometry/McpGeometryHandlers.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT

#include "Domains/ControlActor/Placement/McpPartPlacement.h"
#include "Components/DynamicMeshComponent.h"
#include MCP_MATERIAL_DOMAIN_HEADER
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "PackageTools.h"

namespace McpGeometryHandlers
{
// outputPath names the converted asset. A folder
// (trailing '/' or an existing content folder) gets DefaultName appended; anything else
// is the full asset path. Everything passes the project path sanitizer first.
bool ResolveConversionAssetPath(const TSharedPtr<FJsonObject>& Payload, const FString& DefaultName,
                                FString& OutAssetPath, FString& OutError, FString& OutCode)
{
    const FString OutRequested = GetJsonStringField(Payload, TEXT("outputPath"));
    if (OutRequested.IsEmpty())
    {
        OutAssetPath = TEXT("/Game/GeneratedMeshes/") + DefaultName;
    }
    else
    {
        const bool bExplicitFolder = OutRequested.EndsWith(TEXT("/"));
        FString Sanitized = SanitizeProjectRelativePath(OutRequested);
        if (Sanitized.IsEmpty())
        {
            OutError = McpPathRefusalMessage(TEXT("outputPath"), OutRequested);
            OutCode = TEXT("INVALID_PATH");
            return false;
        }
        Sanitized = FPackageName::ObjectPathToPackageName(Sanitized);
        Sanitized.RemoveFromEnd(TEXT("/"));
        if (bExplicitFolder || UEditorAssetLibrary::DoesDirectoryExist(Sanitized))
        {
            Sanitized += TEXT("/") + DefaultName;
        }
        OutAssetPath = Sanitized;
    }
    // As the engine's creator names it: a space or another character a package name cannot hold went in as written,
    // the asset came out under the sanitized name, and the load back of the written one failed.
    OutAssetPath = UPackageTools::SanitizePackageName(OutAssetPath);
    // The engine's creator makes the mesh with NewObject at the path: a static mesh there is replaced in place (every
    // user follows), but an asset of another class there is a fatal error.
    if (McpAssetExists(OutAssetPath) && !Cast<UStaticMesh>(McpLoadAsset(OutAssetPath)))
    {
        OutError = FString::Printf(TEXT("%s already holds an asset that is not a static mesh; give another outputPath. Nothing was created."),
                                   *OutAssetPath);
        OutCode = TEXT("ASSET_EXISTS");
        return false;
    }
    return true;
}

bool HandleConvertToStaticMesh(UEngineWireSubsystem* Self, const FString& RequestId,
                                      const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, bool bNanite)
{
    // convert_to_nanite is the same bake with Nanite enabled.
    FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
    const TOptional<FMcpGeometryTarget> Target = ResolveGeometryTarget(Self, RequestId, ActorName, Socket);
    if (!Target) return true;
    FString AssetPath;
    FString PathError;
    FString PathCode;
    // Named after the actor found, not the name as sent (an object path put that path inside the default one).
    const FString Label = Target->Actor->GetActorLabel();
    if (!ResolveConversionAssetPath(Payload, bNanite ? Label + TEXT("_Nanite") : Label, AssetPath, PathError, PathCode))
    {
        Self->SendAutomationError(Socket, RequestId, PathError, PathCode);
        return true;
    }
    const bool bReplacing = McpAssetExists(AssetPath);
    const FString CollisionMode = GetJsonStringField(Payload, TEXT("collision"), TEXT("box")).ToLower();
    if (CollisionMode != TEXT("box") && CollisionMode != TEXT("complex") && CollisionMode != TEXT("none"))
    {
        Self->SendAutomationError(Socket, RequestId,
            FString::Printf(TEXT("Unknown collision '%s'; use box, complex or none."), *CollisionMode), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    // The materials are checked before anything is created, so a bad path leaves no half-made asset behind.
    const int32 SlotCount = ConversionSlotCount(Target->Mesh);
    TArray<UMaterialInterface*> Materials;
    FString MaterialError;
    if (!LoadConversionMaterials(Payload, SlotCount, Materials, MaterialError))
    {
        Self->SendAutomationError(Socket, RequestId, MaterialError, TEXT("INVALID_MATERIALS"));
        return true;
    }
    // With no `materials`, the asset takes what the actor shows in each slot: baked with empty slots, a figure painted
    // with set_material came out grey wherever the mesh was placed.
    for (int32 Slot = 0; !Payload->HasField(TEXT("materials")) && Target->Component && Slot < SlotCount; ++Slot)
    {
        UMaterialInterface* Shown = Target->Component->GetMaterial(Slot);
        Materials.Add(Shown && Shown != UMaterial::GetDefaultMaterial(MD_Surface) ? Shown : nullptr);
    }

    FGeometryScriptCreateNewStaticMeshAssetOptions CreateOptions;
    CreateOptions.bEnableRecomputeNormals = LacksNormals(Target->Mesh);
    CreateOptions.bEnableRecomputeTangents = true;
    CreateOptions.bEnableNanite = bNanite;
#if MCP_HAS_GEOMETRY_SCRIPT_NEW_MESH_NANITE_SETTINGS
    // From 5.1 the new mesh takes these settings whole when Nanite is asked for, and their
    // bEnabled defaults to false, so bEnableNanite alone baked every "Nanite" mesh without it.
    CreateOptions.NaniteSettings.bEnabled = bNanite;
#endif

    FMcpGeometryScriptOutcome Outcome = EGeometryScriptOutcomePins::Failure;
    UStaticMesh* CreatedMesh = UGeometryScriptLibrary_CreateNewAssetFunctions::CreateNewStaticMeshAssetFromMesh(
        Target->Mesh,
        AssetPath,
        CreateOptions,
        Outcome,
        nullptr
    );

    if (Outcome != EGeometryScriptOutcomePins::Success || !CreatedMesh)
    {
        Self->SendAutomationError(Socket, RequestId, TEXT("Failed to create StaticMesh asset"), TEXT("ASSET_CREATION_FAILED"));
        return true;
    }

    // The asset comes out with one material slot more than the mesh's highest material id (all empty but the first)
    // and no collision body; fill the slots and give it a body, then save again, because the first write predates both
    // and without a second save the materials and the collision were gone on the next editor load.
    TArray<TSharedPtr<FJsonValue>> SlotsJson;
    {
        ApplyConversionMaterials(CreatedMesh, Materials, SlotCount);
        ApplyConversionCollision(CreatedMesh, CollisionMode);
        if (!McpSafeAssetSave(CreatedMesh))
        {
            Self->SendAutomationError(Socket, RequestId, FString::Printf(
                TEXT("%s was created, but its materials and collision body could not be saved to disk."), *AssetPath), TEXT("SAVE_FAILED"));
            return true;
        }
        const TArray<FStaticMaterial>& Slots = CreatedMesh->GetStaticMaterials();
        for (int32 Slot = 0; Slot < Slots.Num(); ++Slot)
        {
            TSharedPtr<FJsonObject> SlotJson = MakeShared<FJsonObject>();
            SlotJson->SetNumberField(TEXT("slot"), Slot);
            SlotJson->SetStringField(TEXT("name"), Slots[Slot].MaterialSlotName.ToString());
            // An empty material is the engine's default material.
            SlotJson->SetStringField(TEXT("material"), Slots[Slot].MaterialInterface ? Slots[Slot].MaterialInterface->GetPathName() : FString());
            SlotsJson.Add(MakeShared<FJsonValueObject>(SlotJson));
        }
    }

    // Read back from the mesh: the reply used to echo the request.
    const bool bNaniteOn = MCP_STATIC_MESH_NANITE_ENABLED(CreatedMesh);
    if (bNanite && !bNaniteOn)
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(
            TEXT("%s was created, but Nanite is not enabled on it."), *AssetPath), TEXT("NANITE_NOT_ENABLED"));
        return true;
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("actorName"), ActorName);
    Result->SetStringField(TEXT("assetPath"), AssetPath);
    Result->SetBoolField(TEXT("replaced"), bReplacing);
    Result->SetBoolField(TEXT("naniteEnabled"), bNaniteOn);
    Result->SetStringField(TEXT("collision"), CollisionMode);
    Result->SetArrayField(TEXT("slots"), SlotsJson);
    // A mesh replaced in place reshapes every Blueprint part that draws it: say which parts it left sunk.
    McpPartPlacement::AppendMeshUserWarnings(CreatedMesh, Result);
    Self->SendAutomationResponse(Socket, RequestId, true, TEXT("StaticMesh created from DynamicMesh"), Result);
    return true;
}

} // namespace McpGeometryHandlers

#endif // MCP_HAS_FULL_GEOMETRY_SCRIPT
