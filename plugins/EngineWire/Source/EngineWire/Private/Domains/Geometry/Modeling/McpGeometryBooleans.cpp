#include "Domains/Geometry/McpGeometryHandlers.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT

#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#include "Materials/MaterialInterface.h"

// The booleans run through Manifold (EngineWireSpatial): closed manifold operands give a closed manifold result,
// coplanar and coincident faces included, which the engine's mesh boolean left cracked or with slivers. An operand
// that is not closed (an exporter's split vertices, a flipped face, a small hole) is first closed by the exact repair;
// one it cannot close is refused with what is wrong with it, rather than cut into a mesh with holes.

namespace McpGeometryHandlers
{
bool HandleBooleanOperation(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                            TSharedPtr<FMcpBridgeWebSocket> Socket, McpSpatial::EBoolOp BoolOp, const FString& OpName)
{
    using namespace McpSpatialMeshes;
    const FString TargetActorName = GetJsonStringField(Payload, TEXT("targetActor"));
    const FString ToolActorName = GetJsonStringField(Payload, TEXT("toolActor"));
    const bool bKeepTool = GetJsonBoolField(Payload, TEXT("keepTool"), true);
    if (TargetActorName.IsEmpty() || ToolActorName.IsEmpty())
    {
        Self->SendAutomationError(Socket, RequestId, TEXT("targetActor and toolActor required"), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    ADynamicMeshActor* TargetActor = FindActorOfClassForMcp<ADynamicMeshActor>(World, TargetActorName);
    // The tool may be any placed mesh: a dynamic mesh actor, or a static mesh actor (a kit door frame, a window box).
    AActor* ToolActor = FindActorOfClassForMcp<AActor>(World, ToolActorName);
    if (!TargetActor)
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Target actor not found: %s"), *TargetActorName), TEXT("ACTOR_NOT_FOUND"));
        return true;
    }
    if (!ToolActor || ToolActor == TargetActor)
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Tool actor not found: %s"), *ToolActorName), TEXT("ACTOR_NOT_FOUND"));
        return true;
    }
    UDynamicMeshComponent* TargetDMC = TargetActor->GetDynamicMeshComponent();
    UDynamicMesh* TargetMesh = TargetDMC ? TargetDMC->GetDynamicMesh() : nullptr;
    if (!TargetMesh)
    {
        Self->SendAutomationError(Socket, RequestId, TEXT("DynamicMesh not available"), TEXT("MESH_NOT_FOUND"));
        return true;
    }

    McpSpatial::FMesh Target;
    TargetMesh->ProcessMesh([&](const UE::Geometry::FDynamicMesh3& M) { Target = McpSpatialMeshes::FromDynamicMesh(M, TargetDMC->GetComponentTransform()); });
    McpSpatial::FMesh Tool;
    TArray<UMaterialInterface*> ToolMaterials;
    FString ReadError;
    if (!McpSpatialMeshes::ReadActor(ToolActor, Tool, ToolMaterials, ReadError))
    {
        Self->SendAutomationError(Socket, RequestId, ReadError, TEXT("MESH_NOT_FOUND"));
        return true;
    }
    const int32 TargetTriCount = Target.NumTriangles();
    const int32 ToolTriCount = Tool.NumTriangles();
    // A boolean can at most combine both meshes, plus the new cut geometry.
    if (!GuardMeshBudget(Self, RequestId, Socket, (static_cast<int64>(TargetTriCount) + ToolTriCount) * 3,
                         *FString::Printf(TEXT("Boolean %s"), *OpName))) return true;

    FMcpCsgOperand Operands[2];
    Operands[0].Mesh = &Target;
    Operands[0].MeshMaterials = ComponentMaterials(TargetDMC, Target);
    Operands[1].Mesh = &Tool;
    Operands[1].MeshMaterials = ToolMaterials;
    Operands[1].Op = BoolOp;
    const FMcpCsgResult Csg = McpRunCsg(Operands);

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("targetActor"), TargetActorName);
    Result->SetStringField(TEXT("operation"), OpName);
    Result->SetNumberField(TEXT("targetTriangles"), TargetTriCount);
    Result->SetNumberField(TEXT("toolTriangles"), ToolTriCount);
    if (!Csg.bOk)
    {
        Result->SetBoolField(TEXT("success"), false);
        Result->SetBoolField(TEXT("toolKept"), true);
        if (Csg.FailedOperand != INDEX_NONE) Result->SetStringField(TEXT("refusedOperand"), Csg.FailedOperand == 0 ? TEXT("target") : TEXT("tool"));
        Self->SendAutomationResponse(Socket, RequestId, false,
            FString::Printf(TEXT("Boolean %s was not applied: %s. The target was left unchanged and the tool kept. repair_manifold closes a mesh "
                                 "the exact pass cannot (mode remesh)."), *OpName, *Csg.Error),
            Result, Csg.ErrorCode.IsEmpty() ? TEXT("BOOLEAN_FAILED") : Csg.ErrorCode);
        return true;
    }

    const double VolumeBefore = Csg.OperandVolumes.IsValidIndex(0) ? Csg.OperandVolumes[0] : 0.0;
    const double VolumeAfter = Csg.Boolean.Volume;
    const int32 ResultTriCount = Csg.Boolean.Mesh.NumTriangles();
    Result->SetNumberField(TEXT("volumeBefore"), Rounded(VolumeBefore));
    SetCsgFields(Result, Csg);
    if (ResultTriCount == 0)
    {
        Result->SetBoolField(TEXT("success"), false);
        Result->SetBoolField(TEXT("toolKept"), true);
        Self->SendAutomationResponse(Socket, RequestId, false,
            FString::Printf(TEXT("Boolean %s produced an empty result — the meshes do not overlap in a way this operation keeps, so the target "
                                 "mesh was left unchanged (%d triangles). Reposition the tool actor (it was kept) so the volumes intersect."),
                            *OpName, TargetTriCount),
            Result, TEXT("EMPTY_RESULT"));
        return true;
    }
    // A subtract that removed no volume did nothing: the tool missed the target, or sits wholly inside it with no surface
    // crossing (a pocket Manifold would add as an inner shell is still a change; a miss is not).
    if (BoolOp == McpSpatial::EBoolOp::Difference && FMath::Abs(VolumeAfter - VolumeBefore) <= 1e-6 * FMath::Max(1.0, FMath::Abs(VolumeBefore)))
    {
        const FBox TargetBox = TargetActor->GetComponentsBoundingBox(true);
        const FBox ToolBox = ToolActor->GetComponentsBoundingBox(true);
        Result->SetBoolField(TEXT("success"), false);
        Result->SetBoolField(TEXT("toolKept"), true);
        const FString NoEffectMessage = TargetBox.Intersect(ToolBox)
            ? FString::Printf(TEXT("Boolean Subtract had no effect — the target mesh is unchanged at %d triangles even though the tool bounds overlap "
                                   "it. The tool's volume does not reach into the target's. Reposition or resize the tool actor so its surface "
                                   "crosses the target's surface. The tool actor was kept so you can move it."), TargetTriCount)
            : FString::Printf(TEXT("Boolean Subtract had no effect — the tool volume does not overlap the target mesh (%d triangles, unchanged). Move "
                                   "the tool actor so the volumes intersect (the tool actor was kept), or choose a different operation."),
                              TargetTriCount);
        Self->SendAutomationResponse(Socket, RequestId, false, NoEffectMessage, Result, TEXT("NO_EFFECT"));
        return true;
    }

    WriteBack(TargetDMC, TargetMesh, Csg);
    const bool bDestroyTool = !bKeepTool;
    if (bDestroyTool) ToolActor->Destroy();
    Result->SetBoolField(TEXT("success"), true);
    Result->SetBoolField(TEXT("toolKept"), !bDestroyTool);
    Result->SetNumberField(TEXT("resultTriangles"), ResultTriCount);
    Self->SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Boolean %s completed"), *OpName), Result);
    return true;
}

bool HandleBooleanUnion(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                        TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    return HandleBooleanOperation(Self, RequestId, Payload, Socket, McpSpatial::EBoolOp::Union, TEXT("Union"));
}

bool HandleBooleanSubtract(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                           TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    return HandleBooleanOperation(Self, RequestId, Payload, Socket, McpSpatial::EBoolOp::Difference, TEXT("Subtract"));
}

bool HandleBooleanIntersection(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                               TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    return HandleBooleanOperation(Self, RequestId, Payload, Socket, McpSpatial::EBoolOp::Intersection, TEXT("Intersection"));
}

bool HandleBooleanTrim(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                       TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    // A trim is an intersection (keepInside) or a subtract that always keeps the trim actor.
    const TSharedPtr<FJsonObject> BooleanPayload = MakeShared<FJsonObject>(*Payload);
    BooleanPayload->SetStringField(TEXT("targetActor"), GetJsonStringField(Payload, TEXT("actorName")));
    BooleanPayload->SetStringField(TEXT("toolActor"), GetJsonStringField(Payload, TEXT("trimActorName")));
    BooleanPayload->SetBoolField(TEXT("keepTool"), true);
    const bool bKeepInside = GetJsonBoolField(Payload, TEXT("keepInside"), false);
    return HandleBooleanOperation(Self, RequestId, BooleanPayload, Socket,
                                  bKeepInside ? McpSpatial::EBoolOp::Intersection : McpSpatial::EBoolOp::Difference,
                                  bKeepInside ? TEXT("Intersection") : TEXT("Subtract"));
}

bool HandleSelfUnion(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                     TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    using namespace McpSpatialMeshes;
    const FString ActorName = GetJsonStringField(Payload, TEXT("actorName"));
    const TOptional<FMcpGeometryTarget> Target = ResolveGeometryTarget(Self, RequestId, ActorName, Socket);
    if (!Target) return true;
    // Named, not a structured binding: a lambda cannot capture one before C++20 (UE 5.0-5.2 build as C++17).
    UDynamicMeshComponent* DMC = Target->Component;
    UDynamicMesh* Mesh = Target->Mesh;
    // The repair and the shell union copy the mesh several times over, as a boolean does.
    if (!GuardMeshBudget(Self, RequestId, Socket, static_cast<int64>(Mesh->GetMeshRef().TriangleCount()) * 3, TEXT("self_union"))) return true;
    McpSpatial::FMesh Whole;
    Mesh->ProcessMesh([&](const UE::Geometry::FDynamicMesh3& M) { Whole = McpSpatialMeshes::FromDynamicMesh(M, DMC->GetComponentTransform()); });
    const int32 TrisBefore = Whole.NumTriangles();

    // Close each shell exactly if it needs it (no remesh), then union the shells through Manifold.
    McpSpatial::FRepairOptions Options;
    Options.Mode = McpSpatial::ERepairMode::Exact;
    Options.SolidifyThickness = 0.0;
    Options.bUnionShells = true;
    McpSpatial::FMesh Joined;
    McpSpatial::FRepairReport Report;
    if (!McpSpatial::Repair(Whole, Options, Joined, Report))
    {
        Self->SendAutomationError(Socket, RequestId,
            FString::Printf(TEXT("Self-union not applied: %s. The mesh was left unchanged; repair_manifold with mode remesh rebuilds a mesh "
                                 "the exact pass cannot close."), *Report.Error),
            Report.ErrorCode.IsEmpty() ? TEXT("NOT_MANIFOLD") : Report.ErrorCode);
        return true;
    }
    FMcpCsgResult Csg;
    Csg.bOk = true;
    Csg.Boolean.Mesh = MoveTemp(Joined);
    Csg.Materials = ComponentMaterials(DMC, Whole);
    const McpSpatial::FResult Measured = McpSpatial::Validate(Csg.Boolean.Mesh);
    Csg.Boolean.Volume = Measured.Volume;
    Csg.Boolean.SurfaceArea = Measured.SurfaceArea;
    Csg.Boolean.Genus = Measured.Genus;
    Csg.Boolean.Shells = Measured.Shells;
    Csg.Boolean.Seconds = Report.Seconds;
    WriteBack(DMC, Mesh, Csg);

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("actorName"), ActorName);
    Result->SetNumberField(TEXT("trianglesBefore"), TrisBefore);
    Result->SetNumberField(TEXT("trianglesAfter"), Csg.Boolean.Mesh.NumTriangles());
    Result->SetNumberField(TEXT("shellsBefore"), Report.Before.Components);
    SetCsgFields(Result, Csg);
    Self->SendAutomationResponse(Socket, RequestId, true, TEXT("Self-union applied"), Result);
    return true;
}
} // namespace McpGeometryHandlers

#endif // MCP_HAS_FULL_GEOMETRY_SCRIPT
