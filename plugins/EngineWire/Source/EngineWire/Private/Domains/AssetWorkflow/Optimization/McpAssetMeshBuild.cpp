// Copyright (c) 2025 EngineWire Contributors
//
// process_asset process=mesh_build. A static mesh ASSET's build settings for one LOD (FMeshBuildSettings: distance field
// resolution, normals and tangents, lightmap UVs, build scale) and its own distance field switch, set by the settings'
// property names as the static mesh editor shows them, then the mesh rebuilt and saved. Every value is checked before any
// is written, so a bad one leaves the mesh as it was; the reply reads every setting back from the rebuilt mesh.

#include "EngineWireSubsystem.h"
#include "Safety/McpSafeOperationsAssetClassification.h"
#include "Domains/AssetWorkflow/Optimization/McpMeshEditStep.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Engine/StaticMesh.h"
#include "JsonObjectConverter.h"

namespace McpMeshBuild
{
namespace
{
// A property of the struct by its name, its display name, or either without the b prefix, in any case or spacing.
FProperty* FindSetting(const UStruct* Struct, const FString& Given)
{
    const auto Plain = [](FString Name)
    {
        Name.ReplaceInline(TEXT(" "), TEXT(""));
        Name.ReplaceInline(TEXT("_"), TEXT(""));
        return Name.ToLower();
    };
    const FString Want = Plain(Given);
    for (TFieldIterator<FProperty> It(Struct); It; ++It)
    {
        const FString Name = Plain(It->GetName());
        const bool bFlag = It->IsA<FBoolProperty>() && Name.StartsWith(TEXT("b"));
        if (Name == Want || (bFlag && Name.Mid(1) == Want) || Plain(It->GetDisplayNameText().ToString()) == Want) return *It;
    }
    return nullptr;
}

TSharedPtr<FJsonObject> ReadSettings(const FMeshBuildSettings& Settings)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    FJsonObjectConverter::UStructToJsonObject(FMeshBuildSettings::StaticStruct(), &Settings, Out.ToSharedRef());
    return Out;
}
} // namespace

bool HandleSetMeshBuildSettings(UEngineWireSubsystem* Bridge, const FString& RequestId,
                                const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    auto Fail = [&](const FString& Message, const TCHAR* Code)
    {
        Bridge->SendAutomationError(Socket, RequestId, Message, Code);
        return true;
    };
    FString AssetPath;
    Payload->TryGetStringField(TEXT("assetPath"), AssetPath);
    if (AssetPath.IsEmpty()) return Fail(TEXT("assetPath required"), TEXT("INVALID_ARGUMENT"));
    const FString SafePath = SanitizeProjectRelativePath(AssetPath);
    if (SafePath.IsEmpty()) return Fail(McpPathRefusalMessage(TEXT("assetPath"), AssetPath), TEXT("SECURITY_VIOLATION"));
    const TSharedPtr<FJsonObject>* Given = nullptr;
    const bool bHasSettings = Payload->TryGetObjectField(TEXT("buildSettings"), Given) && Given && (*Given)->Values.Num() > 0;
    bool bOwnField = false;
    const bool bHasOwn = Payload->TryGetBoolField(TEXT("generateDistanceField"), bOwnField);
    if (!bHasSettings && !bHasOwn) return Fail(TEXT("buildSettings (an object of build setting names to values) or generateDistanceField is required"), TEXT("INVALID_ARGUMENT"));
    bool bSave = true;
    Payload->TryGetBoolField(TEXT("save"), bSave);

    UObject* Asset = McpLoadAsset(SafePath);
    UStaticMesh* Mesh = Cast<UStaticMesh>(Asset);
    if (!Asset) return Fail(FString::Printf(TEXT("No mesh asset at %s"), *AssetPath), TEXT("ASSET_NOT_FOUND"));
    if (!Mesh) return Fail(FString::Printf(TEXT("%s is a %s, not a static mesh"), *AssetPath, *Asset->GetClass()->GetName()), TEXT("TYPE_MISMATCH"));
    if (McpSafeOperations::IsEngineContentPackage(Asset->GetOutermost()->GetName()))
    {
        return Fail(TEXT("Engine content is not changed: duplicate the mesh into /Game and set the copy's build settings."), TEXT("ENGINE_CONTENT"));
    }
    double LodNumber = 0;
    Payload->TryGetNumberField(TEXT("lodIndex"), LodNumber);
    const int32 Lod = static_cast<int32>(LodNumber);
    if (Lod < 0 || Lod >= Mesh->GetNumSourceModels())
    {
        return Fail(FString::Printf(TEXT("lodIndex %d is not one of the mesh's %d source LODs"), Lod, Mesh->GetNumSourceModels()), TEXT("INVALID_ARGUMENT"));
    }
    // The mesh's own switch, beside the project's r.GenerateMeshDistanceFields: an editor-only property from 5.0.
    FBoolProperty* Own = FindFProperty<FBoolProperty>(UStaticMesh::StaticClass(), TEXT("bGenerateMeshDistanceField"));
    if (bHasOwn && !Own) return Fail(TEXT("This engine's static meshes have no distance field switch of their own"), TEXT("UNSUPPORTED"));

    // Checked into a copy first: a name or value that does not fit refuses the call with the mesh untouched.
    FMeshBuildSettings Next = Mesh->GetSourceModel(Lod).BuildSettings;
    TArray<FString> Changed;
    const TSharedPtr<FJsonObject> Empty = MakeShared<FJsonObject>();
    for (const auto& Pair : (bHasSettings ? *Given : Empty)->Values)
    {
        FProperty* Property = FindSetting(FMeshBuildSettings::StaticStruct(), FString(Pair.Key));
        if (!Property)
        {
            TArray<FString> Names;
            for (TFieldIterator<FProperty> It(FMeshBuildSettings::StaticStruct()); It; ++It) Names.Add(It->GetName());
            return Fail(FString::Printf(TEXT("'%s' is not a mesh build setting; these are: %s"), *FString(Pair.Key), *FString::Join(Names, TEXT(", "))), TEXT("INVALID_ARGUMENT"));
        }
        if (!FJsonObjectConverter::JsonValueToUProperty(Pair.Value, Property, Property->ContainerPtrToValuePtr<void>(&Next), 0, 0))
        {
            return Fail(FString::Printf(TEXT("%s does not take that value"), *Property->GetName()), TEXT("INVALID_ARGUMENT"));
        }
        Changed.Add(Property->GetName());
    }

    const FMcpMeshHandOver Step(Mesh, TEXT("set build settings"));
    Mesh->Modify();
    Mesh->PreEditChange(nullptr);
    Mesh->GetSourceModel(Lod).BuildSettings = Next;
    if (bHasOwn)
    {
        Own->SetPropertyValue_InContainer(Mesh, bOwnField);
        Changed.Add(TEXT("generateDistanceField"));
    }
    // As the static mesh editor's Apply Changes: PostEditChange builds the render data (and its distance field) from the
    // settings once; a Build before it built everything twice.
    Mesh->PostEditChange();
    Mesh->MarkPackageDirty();
    const bool bSaved = bSave && SaveLoadedAssetThrottled(Asset);

    TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
    Resp->SetStringField(TEXT("assetPath"), SafePath);
    Resp->SetNumberField(TEXT("lodIndex"), Lod);
    Resp->SetArrayField(TEXT("changed"), McpHandlerUtils::ToJsonStringArray(Changed));
    Resp->SetObjectField(TEXT("buildSettings"), ReadSettings(Mesh->GetSourceModel(Lod).BuildSettings));
    if (Own) Resp->SetBoolField(TEXT("generateDistanceField"), Own->GetPropertyValue_InContainer(Mesh));
    Resp->SetBoolField(TEXT("rebuilt"), true);
    Resp->SetBoolField(TEXT("saved"), bSaved);
    McpHandlerUtils::AddVerification(Resp, Asset);
    if (bSave && !bSaved)
    {
        Bridge->SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("%s rebuilt but could not be saved"), *SafePath), Resp, TEXT("SAVE_FAILED"));
        return true;
    }
    Bridge->SendAutomationResponse(Socket, RequestId, true,
                                   FString::Printf(TEXT("%s: %d build setting(s) of LOD %d set, rebuilt%s"), *SafePath, Changed.Num(), Lod, bSaved ? TEXT(" and saved") : TEXT("")), Resp);
    return true;
}
} // namespace McpMeshBuild
