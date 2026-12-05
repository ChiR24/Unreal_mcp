// Copyright (c) 2025 EngineWire Contributors

// mesh_boolean: a chain of placed actors and static mesh assets, each united with, cut from or intersected with
// everything before it through Manifold, written as one static mesh asset (the cut-openings path compilers use).

#include "Domains/Geometry/McpGeometryHandlers.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT

#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#include "Engine/StaticMeshActor.h"
#include "Materials/MaterialInterface.h"
#include "Safety/McpSafeOperationsAssetClassification.h"
#include "StaticMeshResources.h"

namespace McpGeometryHandlers
{
bool HandleMeshBoolean(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                       TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const TArray<TSharedPtr<FJsonValue>>* OperandValues = nullptr;
    if (!Payload->TryGetArrayField(TEXT("operands"), OperandValues) || !OperandValues || OperandValues->Num() < 2)
    {
        Self->SendAutomationError(Socket, RequestId, TEXT("operands needs at least two entries, each {actorName} or {meshPath, location, rotation, scale} "
            "with op union, subtract or intersect (the first is the base)."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    const FString Collision = GetJsonStringField(Payload, TEXT("collision"), TEXT("box")).ToLower();
    if (Collision != TEXT("box") && Collision != TEXT("complex") && Collision != TEXT("none"))
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Unknown collision '%s'; use box, complex or none."), *Collision), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    TArray<FMcpCsgOperand> Operands;
    int64 Budget = 0;
    for (int32 I = 0; I < OperandValues->Num(); ++I)
    {
        const TSharedPtr<FJsonObject> Entry = (*OperandValues)[I]->AsObject();
        if (!Entry.IsValid())
        {
            Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("operands[%d] is not an object."), I), TEXT("INVALID_ARGUMENT"));
            return true;
        }
        FMcpCsgOperand Operand;
        bool bOpOk = true;
        Operand.Op = McpSpatialMeshes::ParseOp(GetJsonStringField(Entry, TEXT("op")), bOpOk);
        if (!bOpOk)
        {
            Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("operands[%d].op '%s' is not union, subtract or intersect."), I,
                                                                         *GetJsonStringField(Entry, TEXT("op"))), TEXT("INVALID_ARGUMENT"));
            return true;
        }
        const FString ActorName = GetJsonStringField(Entry, TEXT("actorName"));
        const FString MeshPath = GetJsonStringField(Entry, TEXT("meshPath"));
        if (!ActorName.IsEmpty())
        {
            Operand.Actor = FindActorOfClassForMcp<AActor>(World, ActorName);
            if (!Operand.Actor)
            {
                Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("operands[%d]: actor not found: %s"), I, *ActorName), TEXT("ACTOR_NOT_FOUND"));
                return true;
            }
        }
        else if (!MeshPath.IsEmpty())
        {
            Operand.StaticMesh = Cast<UStaticMesh>(McpLoadAsset(SanitizeProjectRelativePath(MeshPath)));
            if (!Operand.StaticMesh)
            {
                Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("operands[%d]: static mesh not found: %s"), I, *MeshPath), TEXT("ASSET_NOT_FOUND"));
                return true;
            }
            Operand.Transform = ReadTransformFromPayload(Entry);
            if (const FStaticMeshRenderData* Render = Operand.StaticMesh->GetRenderData())
            {
                if (Render->LODResources.Num() > 0) Budget += Render->LODResources[0].GetNumTriangles();
            }
        }
        else
        {
            Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("operands[%d] needs actorName or meshPath."), I), TEXT("INVALID_ARGUMENT"));
            return true;
        }
        Operands.Add(Operand);
    }
    if (!GuardMeshBudget(Self, RequestId, Socket, Budget * 3, TEXT("mesh_boolean"))) return true;

    // The asset path is settled before any work, so a bad path costs nothing.
    FString AssetPath, PathError, PathCode;
    if (!ResolveConversionAssetPath(Payload, TEXT("CSG_Result"), AssetPath, PathError, PathCode))
    {
        Self->SendAutomationError(Socket, RequestId, PathError, PathCode);
        return true;
    }
    if (McpSafeOperations::IsEngineContentPackage(AssetPath))
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s is engine content, which is never saved; give outputPath a /Game path."), *AssetPath),
                                  TEXT("ENGINE_CONTENT"));
        return true;
    }

    const FMcpCsgResult Csg = McpRunCsg(Operands);
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    if (!Csg.bOk)
    {
        if (Csg.FailedOperand != INDEX_NONE) Result->SetNumberField(TEXT("refusedOperand"), Csg.FailedOperand);
        Self->SendAutomationResponse(Socket, RequestId, false,
            FString::Printf(TEXT("The boolean was not applied: %s. Nothing was created."), *Csg.Error), Result,
            Csg.ErrorCode.IsEmpty() ? TEXT("BOOLEAN_FAILED") : Csg.ErrorCode);
        return true;
    }
    McpSpatialMeshes::SetCsgFields(Result, Csg);
    Result->SetNumberField(TEXT("triangles"), Csg.Boolean.Mesh.NumTriangles());
    if (Csg.Boolean.Mesh.NumTriangles() == 0)
    {
        Self->SendAutomationResponse(Socket, RequestId, false,
            TEXT("The boolean left nothing (the operands do not overlap the way the chain keeps). Nothing was created."), Result, TEXT("EMPTY_RESULT"));
        return true;
    }
    // Pivot: the first operand's placement, so the asset placed there stands where the operands stood.
    const FVector Pivot = Operands[0].Actor ? Operands[0].Actor->GetActorLocation() : Operands[0].Transform.GetLocation();
    FString Code, Error;
    const bool bReplacing = McpAssetExists(AssetPath);
    UStaticMesh* Created = McpWriteStaticMesh(Csg.Boolean.Mesh, Csg.Materials, AssetPath, Pivot, Collision, Code, Error);
    if (!Created)
    {
        Self->SendAutomationError(Socket, RequestId, Error, Code);
        return true;
    }
    Result->SetStringField(TEXT("assetPath"), Created->GetPathName());
    Result->SetBoolField(TEXT("replaced"), bReplacing);
    Result->SetArrayField(TEXT("pivot"), McpHandlerUtils::RoundedVectorToJsonArray(Pivot));
    Result->SetArrayField(TEXT("changedAssets"), McpHandlerUtils::ToJsonStringArray({Created->GetPathName()}));
    if (GetJsonBoolField(Payload, TEXT("placeActor"), false))
    {
        FActorSpawnParameters Params;
        AStaticMeshActor* Placed = World->SpawnActor<AStaticMeshActor>(Pivot, FRotator::ZeroRotator, Params);
        if (Placed)
        {
            Placed->GetStaticMeshComponent()->SetStaticMesh(Created);
            const FString Label = GetJsonStringField(Payload, TEXT("actorLabel"), Created->GetName());
            Placed->SetActorLabel(Label);
            Result->SetStringField(TEXT("actorName"), Placed->GetActorLabel());
        }
    }
    Self->SendAutomationResponse(Socket, RequestId, true,
        FString::Printf(TEXT("Created %s: %d triangles, closed manifold, %d shells, genus %d"), *Created->GetPathName(),
                        Csg.Boolean.Mesh.NumTriangles(), Csg.Boolean.Shells, Csg.Boolean.Genus),
        Result);
    return true;
}
} // namespace McpGeometryHandlers

#endif // MCP_HAS_FULL_GEOMETRY_SCRIPT
