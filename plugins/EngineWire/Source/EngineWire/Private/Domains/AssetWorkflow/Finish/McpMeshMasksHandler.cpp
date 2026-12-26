// McpMeshMasksHandler.cpp: process_asset process=mesh_masks. One mesh or a set of them, a few each second: an imported model had
// no masks, for only the mesh of a dynamic mesh actor could be baked.
#include "Domains/AssetWorkflow/Finish/McpMeshMasks.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Core/Requests/McpVisitAssets.h"
#include "EditorAssetLibrary.h"
#include "Engine/StaticMesh.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsUnload.h"
#include "Foundation/Diagnostics/McpLowMemory.h"
#include "Safety/McpSafeOperations.h"

namespace McpMeshMasks
{
namespace HandlerParts
{
constexpr int32 DefaultMaxTriangles = 200000;
constexpr double HeavyTriangles = 30000.0; // for a mesh drawn without Nanite
// On a mesh whose vertex colours are masks of ours, with its triangles then: a file imported over it may bring colours of its own.
const TCHAR* const MaskTag = TEXT("EngineWireMasks");

struct FOptions
{
    FSettings Settings;
    double Longest = 0.0;
    int32 MaxTriangles = DefaultMaxTriangles;
    bool bOverColors = false;
};

struct FList
{
    TArray<TSharedPtr<FJsonValue>> Rows;
    TArray<FString> Problems;
    TArray<FString> Heavy;   // more triangles now than a mesh without Nanite should have
    TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
    FString Code;            // of the first problem
    bool bOutOfMemory = false; // the rest would each be refused alike
};

// One mesh dressed, baked, built and saved, told in Row; why not, with OutCode.
FString BakeOne(const FString& Given, UObject* Asset, const FOptions& Options, const FDress& Dress, FJsonObject& Row, FString& OutCode)
{
    McpHandlerUtils::TrimMeshSources(); // what the meshes before it left loaded
    const FString Low = McpLowMemory::Refusal(TEXT("The bake of ") + Given);
    if (!Low.IsEmpty())
    {
        OutCode = TEXT("MEMORY_PRESSURE");
        return Low;
    }
    if (SanitizeProjectRelativePath(Given).IsEmpty())
    {
        OutCode = TEXT("SECURITY_VIOLATION");
        return McpPathRefusalMessage(TEXT("assetPaths"), Given);
    }
    UStaticMesh* Mesh = Cast<UStaticMesh>(Asset);
    if (!Mesh)
    {
        OutCode = Asset ? TEXT("TYPE_MISMATCH") : TEXT("ASSET_NOT_FOUND");
        return Asset ? FString::Printf(TEXT("%s is a %s, not a static mesh."), *Given, *Asset->GetClass()->GetName()) : FString::Printf(TEXT("No mesh asset at %s."), *Given);
    }
    if (McpSafeOperations::IsEngineContentPackage(Mesh->GetOutermost()->GetName()))
    {
        OutCode = TEXT("ENGINE_CONTENT");
        return FString::Printf(TEXT("%s is engine content, which is not changed: duplicate it into /Game and bake the copy."), *Given);
    }
    const TArray<FStaticMaterial> Slots = Mesh->GetStaticMaterials();
    if (const FString Why = Dress ? Dress(*Mesh, Row, OutCode) : FString(); !Why.IsEmpty())
    {
        return Why;
    }
    FAssetBake Bake;
    const FString Error = BakeInto(*Mesh, Options.Settings, Options.Longest, Options.MaxTriangles, Options.bOverColors, Bake);
    const bool bMasked = Dress && Bake.Stored > 0 && UEditorAssetLibrary::GetMetadataTag(Mesh, MaskTag) == FString::FromInt(Bake.Stored);
    if (!Error.IsEmpty() && !bMasked)
    {
        Mesh->SetStaticMaterials(Slots);
        OutCode = Bake.TrianglesBefore > 0 ? TEXT("HAS_VERTEX_COLORS") : TEXT("NO_SOURCE_MESH");
        return Error;
    }
    UEditorAssetLibrary::SetMetadataTag(Mesh, MaskTag, FString::FromInt(Bake.Stored));
    Mesh->Build(true);
    Mesh->MarkPackageDirty();
    if (!McpSafeAssetSave(Mesh))
    {
        OutCode = TEXT("SAVE_FAILED");
        return FString::Printf(TEXT("%s was baked but could not be saved."), *Given);
    }
    if (!Error.IsEmpty())
    {
        return FString(); // its masks were there, and stayed
    }
    Row.SetNumberField(TEXT("triangles"), Bake.Triangles);
    if (Bake.Triangles != Bake.TrianglesBefore)
    {
        Row.SetNumberField(TEXT("trianglesBefore"), Bake.TrianglesBefore);
    }
    Row.SetNumberField(TEXT("open"), McpRoundTo(Bake.Baked.Mean.X, 100.0));
    Row.SetNumberField(TEXT("edge"), McpRoundTo(1.0 - Bake.Baked.Mean.Y, 100.0));
    Row.SetNumberField(TEXT("crack"), McpRoundTo(1.0 - Bake.Baked.Mean.Z, 100.0));
    return FString();
}
} // namespace HandlerParts

bool HandleBakeMeshMasks(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                         TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    return BakeMeshes(*Bridge, RequestId, Payload, Socket, TEXT("bake_mesh_masks"), TEXT("Masks baked into"));
}

bool BakeMeshes(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& Action, const FString& Did, FDress Dress)
{
    using namespace HandlerParts;
    TArray<FString> Given = McpHandlerUtils::GetStringArrayField(Payload, TEXT("assetPaths"));
    if (const FString One = GetJsonStringField(Payload, TEXT("assetPath")); !One.IsEmpty())
    {
        Given.Insert(One, 0);
    }
    if (Given.Num() == 0)
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("assetPath (or assetPaths) is required: the static meshes."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    FOptions Options;
    Options.Settings.Distance = GetJsonNumberField(Payload, TEXT("aoDistance"), 0.0);
    Options.Settings.CurvatureScale = GetJsonNumberField(Payload, TEXT("curvatureScale"), 1.0);
    Options.Settings.Blur = 0; // an edge stays as narrow as the triangles beside it
    Options.Settings.bFades = true;
    Options.Longest = GetJsonNumberField(Payload, TEXT("longestEdge"), 0.0);
    Options.MaxTriangles = GetJsonIntField(Payload, TEXT("maxTriangles"), DefaultMaxTriangles);
    Options.bOverColors = GetJsonBoolField(Payload, TEXT("overwrite"), false);
    TArray<FSoftObjectPath> Meshes;
    for (const FString& Each : Given)
    {
        const FString Safe = SanitizeProjectRelativePath(Each);
        Meshes.Emplace(Safe.IsEmpty() ? FString() : McpToObjectPath(Safe));
    }
    const TSharedRef<FList> List = MakeShared<FList>();
    const auto Each = [List, Given, Options, Dress](int32 Index, UObject* Asset)
    {
        if (List->bOutOfMemory)
        {
            return;
        }
        const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("assetPath"), Given[Index]);
        FString Code;
        const FString Error = BakeOne(Given[Index], Asset, Options, Dress, *Row, Code);
        if (!Error.IsEmpty())
        {
            Row->SetStringField(TEXT("error"), Error);
            List->Problems.Add(Error);
            List->Code = List->Code.IsEmpty() ? Code : List->Code;
        }
        double Triangles = 0.0;
        const UStaticMesh* const Mesh = Cast<UStaticMesh>(Asset);
        if (Error.IsEmpty() && Row->TryGetNumberField(TEXT("triangles"), Triangles) && Triangles > HeavyTriangles && !MCP_STATIC_MESH_NANITE_ENABLED(Mesh))
        {
            List->Heavy.Add(Given[Index]);
        }
        List->Rows.Add(MakeShared<FJsonValueObject>(Row));
        List->Resp->SetArrayField(TEXT("meshes"), List->Rows);
        List->bOutOfMemory = Code == TEXT("MEMORY_PRESSURE");
    };
    const auto Answer = [List, RequestId, Socket, Did, Count = Given.Num()](UEngineWireSubsystem& Live)
    {
        const int32 Failed = List->Problems.Num();
        FString Said = FString::Printf(TEXT("%s %d of %d mesh(es), built and saved."), *Did, List->Rows.Num() - Failed, Count);
        if (Failed > 0)
        {
            Said += TEXT(" ") + List->Problems[0] + (Failed > 1 ? FString::Printf(TEXT(" (%d more under meshes)"), Failed - 1) : FString());
        }
        if (List->Heavy.Num() > 0)
        {
            McpHandlerUtils::AppendWarning(List->Resp, FString::Printf(TEXT("%d mesh(es) have more than %.0f triangles now and no Nanite (%s%s): asset.nanite_rebuild_mesh turns it on for all of them."),
                                                                       List->Heavy.Num(), HeavyTriangles, *List->Heavy[0], List->Heavy.Num() > 1 ? TEXT(", ...") : TEXT("")));
        }
        Live.SendAutomationResponse(Socket, RequestId, Failed == 0, Said, List->Resp, Failed == 0 ? FString() : Count == 1 ? List->Code : FString(TEXT("BAKE_PARTIAL")));
    };
    McpVisitAssets(Bridge, RequestId, TEXT("manage_asset ") + Action, Socket, Meshes, Each, Answer, 1.0, List->Resp);
    return true;
}
} // namespace McpMeshMasks
