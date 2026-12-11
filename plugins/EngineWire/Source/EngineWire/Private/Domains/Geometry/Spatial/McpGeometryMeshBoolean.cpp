// Copyright (c) 2025 EngineWire Contributors

// mesh_boolean: a chain of placed actors and static mesh assets, each united with, cut from or intersected with
// everything before it through Manifold, written as one static mesh asset (the cut-openings path compilers use).

#include "Domains/Geometry/McpGeometryHandlers.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT

#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMeshActor.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "ScopedTransaction.h"
#include "Materials/MaterialInterface.h"
#include "Safety/McpSafeOperationsAssetClassification.h"
#include "StaticMeshResources.h"

namespace McpGeometryHandlers
{
namespace
{
int64 StaticMeshTriangles(const UStaticMesh* Mesh)
{
    const FStaticMeshRenderData* Render = Mesh ? Mesh->GetRenderData() : nullptr;
    return Render && Render->LODResources.Num() > 0 ? Render->LODResources[0].GetNumTriangles() : 0;
}

// The triangles an actor operand brings: its static and dynamic mesh components (only meshPath operands were counted).
int64 ActorTriangles(const AActor* Actor)
{
    int64 Count = 0;
    TInlineComponentArray<UPrimitiveComponent*> Components(Actor);
    for (UPrimitiveComponent* Component : Components)
    {
        if (const UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(Component))
        {
            Count += StaticMeshTriangles(Static->GetStaticMesh());
        }
        else if (UDynamicMeshComponent* Dynamic = Cast<UDynamicMeshComponent>(Component))
        {
            Count += Dynamic->GetDynamicMesh() ? Dynamic->GetDynamicMesh()->GetMeshRef().TriangleCount() : 0;
        }
    }
    return Count;
}
} // namespace

bool HandleMeshBoolean(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                       TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const TArray<TSharedPtr<FJsonValue>>* OperandValues = nullptr;
    if (!Payload->TryGetArrayField(TEXT("operands"), OperandValues) || !OperandValues || OperandValues->Num() < 2 || OperandValues->Num() > 64)
    {
        Self->SendAutomationError(Socket, RequestId, TEXT("operands needs 2 to 64 entries, each {actorName} or {meshPath, location, rotation, scale} "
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
    // Only placing the result needs the level: mesh operands and the asset do not.
    if (!World && GetJsonBoolField(Payload, TEXT("placeActor"), false))
    {
        Self->SendAutomationError(Socket, RequestId, TEXT("No editor world available"), TEXT("NO_WORLD"));
        return true;
    }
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
            Budget += ActorTriangles(Operand.Actor);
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
            Budget += StaticMeshTriangles(Operand.StaticMesh);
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
    // The placed actor's label is checked before anything is written: a taken one is refused, not renamed.
    const bool bPlace = GetJsonBoolField(Payload, TEXT("placeActor"), false);
    const FString Label = GetJsonStringField(Payload, TEXT("actorLabel"), FPackageName::GetShortName(AssetPath));
    if (const AActor* Taken = bPlace ? McpActorAnsweringTo(World, Label) : nullptr)
    {
        Self->SendAutomationError(Socket, RequestId, McpActorNameTakenMessage(Label, *Taken), TEXT("ACTOR_NAME_TAKEN"));
        return true;
    }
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
    if (bPlace)
    {
        const FScopedTransaction Transaction(NSLOCTEXT("EngineWire", "PlaceMeshBoolean", "Place Mesh Boolean"));
        FActorSpawnParameters Params;
        AStaticMeshActor* Placed = World->SpawnActor<AStaticMeshActor>(Pivot, FRotator::ZeroRotator, Params);
        if (Placed)
        {
            Placed->GetStaticMeshComponent()->SetStaticMesh(Created);
            Placed->SetActorLabel(Label);
            Result->SetStringField(TEXT("actorName"), Placed->GetActorLabel());
        }
        else
        {
            Result->SetStringField(TEXT("placeError"), TEXT("the asset was written, but its actor could not be spawned"));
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
