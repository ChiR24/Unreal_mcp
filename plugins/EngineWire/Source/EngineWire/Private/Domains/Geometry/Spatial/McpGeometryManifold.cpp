// Copyright (c) 2025 EngineWire Contributors

// check_manifold and repair_manifold: a mesh measured as a surface (holes, fins, flipped faces, crossings), and
// repaired to a closed manifold by the exact pass, the remesh or the solidify (EngineWireSpatial's Repair).

#include "Domains/Geometry/McpGeometryHandlers.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT

#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "MeshDescription.h"
#include "Safety/McpSafeOperationsAssetClassification.h"
#include "StaticMeshAttributes.h"

namespace McpGeometryHandlers
{
bool HandleCheckManifold(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                         TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    McpSpatial::FMesh Mesh;
    FString Name;
    if (!McpSpatialMeshes::ReadTargetMesh(Self, RequestId, Socket, Payload, Mesh, Name, true)) return true;
    const bool bCrossings = GetJsonBoolField(Payload, TEXT("selfIntersections"), true);
    double Weld = -1.0;
    Payload->TryGetNumberField(TEXT("weldTolerance"), Weld);
    FBox3d Box(ForceInit);
    for (const FVector3d& P : Mesh.Positions) Box += P;
    const double Tolerance = Weld >= 0.0 ? Weld : 1e-6 * Box.GetSize().Size();
    const McpSpatial::FTopology Topology = McpSpatialMeshes::SurfaceTopology(Mesh, bCrossings, Tolerance);
    if (!Topology.ErrorCode.IsEmpty())
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s could not be measured: %s"), *Name, *Topology.Error), Topology.ErrorCode);
        return true;
    }
    const McpSpatial::FResult Verdict = McpSpatial::Validate(Mesh);
    const bool bManifold = Topology.bManifold && Verdict.bOk && Topology.Volume > 0.0;

    TSharedPtr<FJsonObject> Result = McpSpatialMeshes::TopologyJson(Topology);
    Result->SetStringField(TEXT("mesh"), Name);
    Result->SetBoolField(TEXT("manifold"), bManifold);
    Result->SetBoolField(TEXT("manifoldAccepts"), Verdict.bOk);
    if (!Verdict.bOk) Result->SetStringField(TEXT("manifoldError"), Verdict.ErrorCode);
    Result->SetBoolField(TEXT("insideOut"), Topology.bClosed && Topology.Volume < 0.0);
    Result->SetNumberField(TEXT("weldTolerance"), Tolerance);
    TArray<FString> Problems;
    if (Topology.BoundaryEdges > 0) Problems.Add(FString::Printf(TEXT("%d holes (%d open edges)"), Topology.BoundaryLoops, Topology.BoundaryEdges));
    if (Topology.NonManifoldEdges > 0) Problems.Add(FString::Printf(TEXT("%d edges shared by three or more faces"), Topology.NonManifoldEdges));
    if (Topology.InconsistentEdges > 0) Problems.Add(FString::Printf(TEXT("%d edges between faces facing opposite ways"), Topology.InconsistentEdges));
    if (Topology.NonManifoldVertices > 0) Problems.Add(FString::Printf(TEXT("%d vertices where separate fans touch"), Topology.NonManifoldVertices));
    if (Topology.DuplicateTriangles > 0) Problems.Add(FString::Printf(TEXT("%d repeated triangles"), Topology.DuplicateTriangles));
    if (Topology.DegenerateTriangles > 0) Problems.Add(FString::Printf(TEXT("%d degenerate triangles"), Topology.DegenerateTriangles));
    if (Topology.SelfIntersections > 0) Problems.Add(FString::Printf(TEXT("%d crossing triangle pairs"), Topology.SelfIntersections));
    if (Topology.bClosed && Topology.Volume < 0.0) Problems.Add(TEXT("it faces inward"));
    Self->SendAutomationResponse(Socket, RequestId, true,
        bManifold ? FString::Printf(TEXT("%s is a closed manifold (%d triangles, %d shells, genus %d)"), *Name, Topology.Triangles, Topology.Components, Topology.Genus)
                  : FString::Printf(TEXT("%s is not a closed manifold: %s"), *Name, *FString::Join(Problems, TEXT("; "))),
        Result);
    return true;
}

namespace
{
/** What a mesh carries besides its shape: UV channels, whether any vertex colour is not white, material slots. */
TSharedPtr<FJsonObject> AttributesJson(int32 UvChannels, bool bColors, int32 MaterialSlots)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetNumberField(TEXT("uvChannels"), UvChannels);
    Out->SetBoolField(TEXT("vertexColors"), bColors);
    Out->SetNumberField(TEXT("materialSlots"), MaterialSlots);
    return Out;
}

/** The same, read back from a written static mesh's LOD 0 description (what the asset now holds). */
TSharedPtr<FJsonObject> StaticMeshAttributesJson(UStaticMesh* Mesh)
{
    const FMeshDescription* Description = McpHandlerUtils::MeshSource(Mesh);
    if (!Description) return AttributesJson(0, false, Mesh ? Mesh->GetStaticMaterials().Num() : 0);
    const FStaticMeshConstAttributes Attributes(*Description);
    const TVertexInstanceAttributesConstRef<FVector4f> Colors = Attributes.GetVertexInstanceColors();
    bool bColors = false;
    for (const FVertexInstanceID Id : Description->VertexInstances().GetElementIDs())
    {
        if (Colors.Get(Id) != FVector4f(1.0f, 1.0f, 1.0f, 1.0f))
        {
            bColors = true;
            break;
        }
    }
    return AttributesJson(Attributes.GetVertexInstanceUVs().GetNumChannels(), bColors, Mesh->GetStaticMaterials().Num());
}
} // namespace

bool HandleRepairManifold(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                          TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
    const FString MeshPath = GetJsonStringField(Payload, TEXT("meshPath"));
    const FString ModeName = GetJsonStringField(Payload, TEXT("mode"), TEXT("auto")).ToLower();
    McpSpatial::FRepairOptions Options;
    if (ModeName == TEXT("exact")) Options.Mode = McpSpatial::ERepairMode::Exact;
    else if (ModeName == TEXT("remesh")) Options.Mode = McpSpatial::ERepairMode::Remesh;
    else if (ModeName != TEXT("auto"))
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Unknown mode '%s'; use auto, exact or remesh."), *ModeName), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    double Number = 0.0;
    if (Payload->TryGetNumberField(TEXT("resolution"), Number)) Options.Resolution = FMath::Clamp(static_cast<int32>(Number), 8, 256);
    if (Payload->TryGetNumberField(TEXT("solidifyThickness"), Number)) Options.SolidifyThickness = FMath::Max(0.0, Number);
    if (Payload->TryGetNumberField(TEXT("deviationTolerance"), Number)) Options.DeviationTolerance = FMath::Clamp(Number, 1e-6, 1.0);
    if (Payload->TryGetNumberField(TEXT("maxResolution"), Number)) Options.MaxResolution = FMath::Clamp(static_cast<int32>(Number), 8, 512);
    if (Payload->TryGetNumberField(TEXT("weldTolerance"), Number)) Options.WeldTolerance = FMath::Max(0.0, Number);
    Options.bUnionShells = GetJsonBoolField(Payload, TEXT("unionShells"), true);
    Options.MaxOutputTriangles = MAX_TRIANGLES_PER_DYNAMIC_MESH;
    const FString Collision = GetJsonStringField(Payload, TEXT("collision"), TEXT("box")).ToLower();
    if (Collision != TEXT("box") && Collision != TEXT("complex") && Collision != TEXT("none"))
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Unknown collision '%s'; use box, complex or none."), *Collision), TEXT("INVALID_ARGUMENT"));
        return true;
    }

    McpSpatial::FMesh Input;
    TArray<UMaterialInterface*> Materials;
    UDynamicMeshComponent* DMC = nullptr;
    UDynamicMesh* DynMesh = nullptr;
    UStaticMesh* Source = nullptr;
    if (!ActorName.IsEmpty())
    {
        const TOptional<FMcpGeometryTarget> Target = ResolveGeometryTarget(Self, RequestId, ActorName, Socket);
        if (!Target) return true;
        DMC = Target->Component;
        DynMesh = Target->Mesh;
        DynMesh->ProcessMesh([&](const UE::Geometry::FDynamicMesh3& M) { Input = McpSpatialMeshes::FromDynamicMesh(M, FTransform::Identity); });
    }
    else if (!MeshPath.IsEmpty())
    {
        Source = Cast<UStaticMesh>(McpLoadAsset(SanitizeProjectRelativePath(MeshPath)));
        FString Error;
        if (!Source)
        {
            Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Static mesh not found: %s"), *MeshPath), TEXT("ASSET_NOT_FOUND"));
            return true;
        }
        if (!McpSpatialMeshes::ReadStaticMesh(Source, FTransform::Identity, Input, Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error, TEXT("MESH_READ_FAILED"));
            return true;
        }
        for (const FStaticMaterial& Slot : Source->GetStaticMaterials()) Materials.Add(Slot.MaterialInterface);
    }
    else
    {
        Self->SendAutomationError(Socket, RequestId, TEXT("Give actorName (a dynamic mesh actor, repaired in place) or meshPath (a static mesh asset)."),
                                  TEXT("INVALID_ARGUMENT"));
        return true;
    }

    // Where a repaired asset goes: outputPath, else beside the source as <name>_Manifold (the source is never overwritten
    // unless outputPath names it).
    FString AssetPath;
    if (Source)
    {
        const TSharedPtr<FJsonObject> PathPayload = MakeShared<FJsonObject>(*Payload);
        if (!Payload->HasField(TEXT("outputPath")))
        {
            PathPayload->SetStringField(TEXT("outputPath"), FPackageName::GetLongPackagePath(Source->GetOutermost()->GetName()) + TEXT("/"));
        }
        FString PathError, PathCode;
        if (!ResolveConversionAssetPath(PathPayload, Source->GetName() + TEXT("_Manifold"), AssetPath, PathError, PathCode))
        {
            Self->SendAutomationError(Socket, RequestId, PathError, PathCode);
            return true;
        }
        if (McpSafeOperations::IsEngineContentPackage(AssetPath))
        {
            Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s is engine content, which is never saved; pass outputPath, a /Game "
                "path, for the repaired mesh."), *AssetPath), TEXT("ENGINE_CONTENT"));
            return true;
        }
    }

    McpSpatial::FMesh Output;
    McpSpatial::FRepairReport Report;
    const bool bOk = McpSpatial::Repair(Input, Options, Output, Report);

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("mesh"), Source ? Source->GetPathName() : ActorName);
    const TSharedPtr<FJsonObject> ReportJson = McpSpatialMeshes::RepairReportJson(Report);
    ReportJson->RemoveField(TEXT("errorCode"));
    ReportJson->RemoveField(TEXT("error"));
    for (const auto& Field : ReportJson->Values) Result->SetField(Field.Key, Field.Value);
    const TSharedPtr<FJsonObject> Carried = MakeShared<FJsonObject>();
    Carried->SetObjectField(TEXT("before"), Source ? StaticMeshAttributesJson(Source)
                                                   : AttributesJson(McpSpatialMeshes::UvLayersOf(Input), McpSpatialMeshes::HasVertexColors(Input), DMC ? DMC->GetNumMaterials() : 0));
    if (!bOk)
    {
        Self->SendAutomationResponse(Socket, RequestId, false,
            FString::Printf(TEXT("The mesh could not be repaired to a closed manifold: %s. Nothing was changed."), *Report.Error), Result,
            Report.ErrorCode.IsEmpty() ? TEXT("REPAIR_FAILED") : Report.ErrorCode);
        return true;
    }
    if (Report.Tier == TEXT("already_manifold"))
    {
        Self->SendAutomationResponse(Socket, RequestId, true, TEXT("The mesh is already a closed manifold; nothing was changed."), Result);
        return true;
    }
    if (DMC)
    {
        if (!GuardMeshBudget(Self, RequestId, Socket, Output.NumTriangles(), TEXT("repair_manifold"))) return true;
        DynMesh->EditMesh([&](UE::Geometry::FDynamicMesh3& Out) { McpSpatialMeshes::ToDynamicMesh(Output, FTransform::Identity, Out); });
        DMC->NotifyMeshUpdated();
        DynMesh->ProcessMesh([&](const UE::Geometry::FDynamicMesh3& M) {
            const UE::Geometry::FDynamicMeshAttributeSet* A = M.Attributes();
            Carried->SetObjectField(TEXT("after"), AttributesJson(A ? A->NumUVLayers() : 0, A && A->HasPrimaryColors(), DMC->GetNumMaterials()));
        });
    }
    else
    {
        FString Code, Error;
        const bool bReplacing = McpAssetExists(AssetPath);
        UStaticMesh* Created = McpWriteStaticMesh(Output, Materials, AssetPath, FVector::ZeroVector, Collision, Code, Error);
        if (!Created)
        {
            Self->SendAutomationError(Socket, RequestId, Error, Code);
            return true;
        }
        Result->SetStringField(TEXT("assetPath"), Created->GetPathName());
        Carried->SetObjectField(TEXT("after"), StaticMeshAttributesJson(Created));
        Result->SetBoolField(TEXT("replaced"), bReplacing);
        Result->SetArrayField(TEXT("changedAssets"), McpHandlerUtils::ToJsonStringArray({Created->GetPathName()}));
    }
    Result->SetObjectField(TEXT("attributes"), Carried);
    Self->SendAutomationResponse(Socket, RequestId, true,
        FString::Printf(TEXT("Repaired to a closed manifold (%s): %d triangles, %d shells, deviation mean %.3f max %.3f"), *Report.Tier,
                        Report.After.Triangles, Report.After.Components, Report.MeanDeviation, Report.MaxDeviation),
        Result);
    return true;
}
} // namespace McpGeometryHandlers

#endif // MCP_HAS_FULL_GEOMETRY_SCRIPT
