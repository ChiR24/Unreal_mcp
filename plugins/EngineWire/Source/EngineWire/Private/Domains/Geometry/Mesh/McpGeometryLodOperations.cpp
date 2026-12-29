#include "Domains/Geometry/McpGeometryHandlers.h"

#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsLods.h"
#include "Safety/McpSafeOperationsAssetClassification.h"
#include "ScopedTransaction.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT

namespace
{
// LOD settings target a static mesh asset; the caller names the level actor that
// uses it (targetActor / actorName). Replies with the error and returns null otherwise.
UStaticMesh* ResolveLodMesh(UEngineWireSubsystem* Self, const FString& RequestId,
                            const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (World && !ActorName.IsEmpty())
    {
        for (TActorIterator<AActor> It(World); It; ++It)
        {
            // A path-restricted caller finds only actors in a level inside its prefixes.
            if ((It->GetActorLabel() != ActorName && It->GetName() != ActorName) ||
                !McpCapabilityPrincipal::ActiveRequestPermitsObject(*It)) continue;
            const UStaticMeshComponent* Component = It->FindComponentByClass<UStaticMeshComponent>();
            UStaticMesh* Mesh = Component ? Component->GetStaticMesh() : nullptr;
            if (!Mesh) continue;
            // The mesh asset is changed and saved, and the gate never saw its path: it has to be inside the prefixes too.
            if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Mesh))
            {
                Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s draws %s, which is outside the caller's allowed paths; nothing was changed."), *ActorName, *Mesh->GetPathName()), TEXT("PATH_NOT_PERMITTED"));
                return nullptr;
            }
            // Engine meshes are shared by every project on this engine and by the editor itself (the basic shapes):
            // a change here was saved into the engine's own content.
            if (McpSafeOperations::IsEngineContentPackage(Mesh->GetOutermost()->GetName()))
            {
                Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s draws the engine mesh %s, which is not changed: duplicate it into /Game, assign the copy, and set the LODs of the copy"), *ActorName, *Mesh->GetPathName()), TEXT("ENGINE_CONTENT"));
                return nullptr;
            }
            return Mesh;
        }
    }
    Self->SendAutomationError(Socket, RequestId, TEXT("targetActor/actorName did not resolve to a StaticMeshComponent with a static mesh asset (LOD settings apply to static mesh assets, not dynamic meshes)"), TEXT("INVALID_ARGUMENT"));
    return nullptr;
}
}

namespace McpGeometryHandlers
{
bool HandleGenerateLODsGeometry(UEngineWireSubsystem* Self, const FString& RequestId,
                                       const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    // The record declares only the actor form: the dynamic mesh is baked to a static
    // mesh asset, which then gets progressive LODs.
    const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
    const int32 LODCount = FMath::Clamp(GetJsonIntField(Payload, TEXT("lodCount"), 4), 1, 50);
    // A static mesh actor's LODs go on the mesh asset it draws (with set_lod_settings' guards): it was refused as no
    // actor, so the LODs set_lod_settings then edits never existed.
    if (!ActorName.IsEmpty() && !FindActorOfClassForMcp<ADynamicMeshActor>(McpHandlerUtils::GetEditorWorld(), ActorName))
    {
        UStaticMesh* Drawn = ResolveLodMesh(Self, RequestId, Payload, Socket);
        if (!Drawn) return true;
        if (const int32 Own = McpHandlerUtils::FirstLodWithOwnGeometry(*Drawn); Own != INDEX_NONE)
        {
            Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s has an LOD %d with geometry of its own (imported or modelled, not generated), and generating LODs would replace it. Nothing was changed; to replace it, call manage_asset generate_lods on %s with replaceImportedLods true."),
                *ActorName, Own, *Drawn->GetPathName()), TEXT("LODS_NOT_GENERATED"));
            return true;
        }
        {
            // One undo step: the asset is shared by every actor that draws it.
            const FScopedTransaction Transaction(NSLOCTEXT("EngineWire", "GenerateLodsOnMesh", "Generate LODs"));
            McpHandlerUtils::ApplyProgressiveLods(Drawn, LODCount); // builds and saves the asset
        }
        TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
        Result->SetStringField(TEXT("assetPath"), Drawn->GetPathName());
        Result->SetBoolField(TEXT("saved"), !Drawn->GetOutermost()->IsDirty());
        Result->SetNumberField(TEXT("lodCount"), Drawn->GetNumSourceModels());
        Result->SetNumberField(TEXT("triangles"), Drawn->GetNumTriangles(0));
        McpHandlerUtils::AddVerification(Result, Drawn);
        Self->SendAutomationResponse(Socket, RequestId, true, TEXT("LODs generated on the static mesh the actor draws"), Result);
        return true;
    }
    const TOptional<FMcpGeometryTarget> Target = ResolveGeometryTarget(Self, RequestId, ActorName, Socket);
    if (!Target) return true;

    // The bake used to land in a hard-coded /Game/MCPTest folder the caller could
    // not change; it follows convert_to_static_mesh now (outputPath, else
    // /Game/GeneratedMeshes).
    FString TargetPath;
    FString PathError;
    FString PathCode;
    if (!ResolveConversionAssetPath(Payload, Target->Actor->GetActorLabel() + TEXT("_LOD"), TargetPath, PathError, PathCode))
    {
        Self->SendAutomationError(Socket, RequestId, PathError, PathCode);
        return true;
    }
    const bool bReplacing = McpAssetExists(TargetPath);
    FGeometryScriptCreateNewStaticMeshAssetOptions AssetOptions;
    AssetOptions.bEnableRecomputeNormals = LacksNormals(Target->Mesh);
    AssetOptions.bEnableRecomputeTangents = true;
    AssetOptions.bEnableNanite = false;
    FMcpGeometryScriptOutcome Outcome = EGeometryScriptOutcomePins::Failure;
    UStaticMesh* StaticMesh = UGeometryScriptLibrary_CreateNewAssetFunctions::CreateNewStaticMeshAssetFromMesh(
        Target->Mesh, TargetPath, AssetOptions, Outcome, nullptr);
    if (Outcome != EGeometryScriptOutcomePins::Success || !StaticMesh)
    {
        Self->SendAutomationError(Socket, RequestId, TEXT("Failed to convert DynamicMesh to StaticMesh"), TEXT("CONVERSION_FAILED"));
        return true;
    }
    McpHandlerUtils::ApplyProgressiveLods(StaticMesh, LODCount);

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("assetPath"), TargetPath);
    Result->SetBoolField(TEXT("replaced"), bReplacing);
    Result->SetNumberField(TEXT("lodCount"), LODCount);
    Result->SetNumberField(TEXT("triangles"), StaticMesh->GetNumTriangles(0));

    McpHandlerUtils::AddVerification(Result, StaticMesh);

    Self->SendAutomationResponse(Socket, RequestId, true, TEXT("LODs generated for geometry"), Result);
    return true;
}

bool HandleSetLODSettings(UEngineWireSubsystem* Self, const FString& RequestId,
                                 const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    int32 LODIndex = GetJsonIntField(Payload, TEXT("lodIndex"), 1);
    double TrianglePercent = GetJsonNumberField(Payload, TEXT("trianglePercent"), 100.0 - GetJsonNumberField(Payload, TEXT("reductionPercent"), 50.0));
    // Only what is sent changes: a call for the normals alone also cut the LOD to half its triangles.
    const bool bPercentSent = Payload->HasField(TEXT("trianglePercent")) || Payload->HasField(TEXT("reductionPercent"));
    const bool bNormalsSent = Payload->HasField(TEXT("recomputeNormals"));
    const bool bTangentsSent = Payload->HasField(TEXT("recomputeTangents"));
    if (!bPercentSent && !bNormalsSent && !bTangentsSent)
    {
        Self->SendAutomationError(Socket, RequestId, TEXT("Nothing to set: send trianglePercent, reductionPercent, recomputeNormals or recomputeTangents."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    if (!FMath::IsFinite(TrianglePercent) || TrianglePercent <= 0.0 || TrianglePercent > 100.0)
    {
        Self->SendAutomationError(Socket, RequestId, TEXT("trianglePercent must be above 0 and at most 100 (reductionPercent at least 0 and below 100)"), TEXT("INVALID_ARGUMENT"));
        return true;
    }

    UStaticMesh* StaticMesh = ResolveLodMesh(Self, RequestId, Payload, Socket);
    if (!StaticMesh) return true;
    const FString SafePath = StaticMesh->GetPathName();

    if (LODIndex < 0 || LODIndex >= StaticMesh->GetNumSourceModels())
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Invalid LOD index: %d (mesh has %d LODs)"), LODIndex, StaticMesh->GetNumSourceModels()), TEXT("INVALID_LOD_INDEX"));
        return true;
    }

    StaticMesh->Modify();

    FStaticMeshSourceModel& SourceModel = StaticMesh->GetSourceModel(LODIndex);

    if (bPercentSent)
    {
        SourceModel.ReductionSettings.PercentTriangles = TrianglePercent / 100.0f;
        SourceModel.ReductionSettings.PercentVertices = TrianglePercent / 100.0f;
    }
    if (bNormalsSent) { SourceModel.BuildSettings.bRecomputeNormals = GetJsonBoolField(Payload, TEXT("recomputeNormals"), false); }
    if (bTangentsSent) { SourceModel.BuildSettings.bRecomputeTangents = GetJsonBoolField(Payload, TEXT("recomputeTangents"), false); }
    TrianglePercent = SourceModel.ReductionSettings.PercentTriangles * 100.0f; // in float: a kept 40 reads back as 40

    StaticMesh->PostEditChange(); // which builds it: a Build before it was a second one
    const bool bSaved = McpSafeAssetSave(StaticMesh);

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("assetPath"), SafePath);
    Result->SetBoolField(TEXT("saved"), bSaved);
    Result->SetNumberField(TEXT("lodIndex"), LODIndex);
    Result->SetNumberField(TEXT("trianglePercent"), TrianglePercent);

    McpHandlerUtils::AddVerification(Result, StaticMesh);

    Self->SendAutomationResponse(Socket, RequestId, true, TEXT("LOD settings updated"), Result);
    return true;
}

bool HandleSetLODScreenSizes(UEngineWireSubsystem* Self, const FString& RequestId,
                                    const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    // Screen sizes, one per LOD, as an array
    TArray<float> ScreenSizes;
    const TArray<TSharedPtr<FJsonValue>>* SizeArray = nullptr;
    if (Payload->TryGetArrayField(TEXT("screenSizes"), SizeArray))
    {
        for (const auto& Val : *SizeArray)
        {
            if (Val.IsValid() && Val->Type == EJson::Number)
            {
                ScreenSizes.Add(static_cast<float>(Val->AsNumber()));
            }
        }
    }

    if (ScreenSizes.Num() == 0)
    {
        Self->SendAutomationError(Socket, RequestId, TEXT("screenSizes array required"), TEXT("INVALID_ARGUMENT"));
        return true;
    }

    UStaticMesh* StaticMesh = ResolveLodMesh(Self, RequestId, Payload, Socket);
    if (!StaticMesh) return true;
    const FString SafePath = StaticMesh->GetPathName();

    StaticMesh->Modify();

    // FStaticMeshSourceModel::ScreenSize is the field that decides when a LOD
    // takes over. Writing the requested screen sizes into
    // ReductionSettings.PercentTriangles instead left every screen size
    // untouched AND silently re-reduced each LOD's triangle budget to the
    // screen-size number, while the reply still said "LOD screen sizes
    // updated". Auto-compute has to go off too, or the next build recomputes
    // the screen sizes straight back over the caller's values.
    int32 NumLODs = StaticMesh->GetNumSourceModels();
#if MCP_HAS_STATIC_MESH_AUTO_LOD_SCREEN_SIZE
    StaticMesh->SetAutoComputeLODScreenSize(false);
#else
    StaticMesh->bAutoComputeLODScreenSize = false;
#endif

    const int32 ScreenSizesApplied = FMath::Min(ScreenSizes.Num(), NumLODs);
    for (int32 i = 0; i < ScreenSizesApplied; i++)
    {
        StaticMesh->GetSourceModel(i).ScreenSize = ScreenSizes[i];
    }

    StaticMesh->PostEditChange();
    const bool bSaved = McpSafeAssetSave(StaticMesh);

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("assetPath"), SafePath);
    Result->SetBoolField(TEXT("saved"), bSaved);
    Result->SetNumberField(TEXT("lodCount"), NumLODs);
    Result->SetNumberField(TEXT("screenSizesSet"), ScreenSizesApplied);

    McpHandlerUtils::AddVerification(Result, StaticMesh);

    Self->SendAutomationResponse(Socket, RequestId, true, TEXT("LOD screen sizes updated"), Result);
    return true;
}

} // namespace McpGeometryHandlers

#endif // MCP_HAS_FULL_GEOMETRY_SCRIPT
