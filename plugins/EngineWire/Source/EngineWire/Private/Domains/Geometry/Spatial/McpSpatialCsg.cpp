// Copyright (c) 2025 EngineWire Contributors

// The CSG chain through Manifold (and through the engine's own boolean, for comparison), and its result written as a
// static mesh asset.

#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT

#include "GeometryScript/MeshBooleanFunctions.h"
#include "Materials/MaterialInterface.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "Safety/McpSafeOperationsAssetDelete.h"
#include "PackageTools.h"

McpSpatial::FMesh McpEngineBooleanChain(TArrayView<const McpSpatial::FMesh* const> Meshes, TArrayView<const McpSpatial::EBoolOp> Ops)
{
    McpSpatial::FMesh Out;
    if (Meshes.Num() < 1 || Ops.Num() != Meshes.Num())
    {
        return Out;
    }
    UDynamicMesh* Acc = NewObject<UDynamicMesh>(GetTransientPackage());
    Acc->EditMesh([&](UE::Geometry::FDynamicMesh3& M) { McpSpatialMeshes::ToDynamicMesh(*Meshes[0], FTransform::Identity, M); });
    for (int32 I = 1; I < Meshes.Num(); ++I)
    {
        UDynamicMesh* Tool = NewObject<UDynamicMesh>(GetTransientPackage());
        Tool->EditMesh([&](UE::Geometry::FDynamicMesh3& M) { McpSpatialMeshes::ToDynamicMesh(*Meshes[I], FTransform::Identity, M); });
        const EGeometryScriptBooleanOperation EngineOp = Ops[I] == McpSpatial::EBoolOp::Union ? EGeometryScriptBooleanOperation::Union
            : Ops[I] == McpSpatial::EBoolOp::Difference ? EGeometryScriptBooleanOperation::Subtract : EGeometryScriptBooleanOperation::Intersection;
        FGeometryScriptMeshBooleanOptions Options;
        UGeometryScriptLibrary_MeshBooleanFunctions::ApplyMeshBoolean(Acc, FTransform::Identity, Tool, FTransform::Identity, EngineOp, Options, nullptr);
    }
    Acc->ProcessMesh([&](const UE::Geometry::FDynamicMesh3& M) { Out = McpSpatialMeshes::FromDynamicMesh(M, FTransform::Identity); });
    return Out;
}

FMcpCsgResult McpRunCsg(TArrayView<const FMcpCsgOperand> Operands, bool bRepair)
{
    FMcpCsgResult Result;
    if (Operands.Num() < 1)
    {
        Result.ErrorCode = TEXT("INVALID_ARGUMENT");
        Result.Error = TEXT("no operands");
        return Result;
    }
    // Each operand's mesh, its material slots merged into one list (a material two operands share is one slot).
    TArray<McpSpatial::FMesh> Meshes;
    Meshes.SetNum(Operands.Num());
    for (int32 I = 0; I < Operands.Num(); ++I)
    {
        const FMcpCsgOperand& Operand = Operands[I];
        TArray<UMaterialInterface*> OwnMaterials;
        FString Error;
        bool bRead = false;
        if (Operand.Mesh)
        {
            Meshes[I] = *Operand.Mesh;
            OwnMaterials = Operand.MeshMaterials;
            bRead = true;
        }
        else if (Operand.Actor)
        {
            bRead = McpSpatialMeshes::ReadActor(Operand.Actor, Meshes[I], OwnMaterials, Error);
        }
        else if (Operand.StaticMesh)
        {
            bRead = McpSpatialMeshes::ReadStaticMesh(Operand.StaticMesh, Operand.Transform, Meshes[I], Error);
            for (const FStaticMaterial& Slot : Operand.StaticMesh->GetStaticMaterials()) OwnMaterials.Add(Slot.MaterialInterface);
        }
        else
        {
            Error = TEXT("names no actor, asset or mesh");
        }
        if (!bRead)
        {
            Result.ErrorCode = TEXT("OPERAND_UNREADABLE");
            Result.Error = FString::Printf(TEXT("operand %d: %s"), I, *Error);
            Result.FailedOperand = I;
            return Result;
        }
        TMap<int32, int32> SlotOf;
        for (int32& Group : Meshes[I].TriGroups)
        {
            if (const int32* Known = SlotOf.Find(Group))
            {
                Group = *Known;
                continue;
            }
            UMaterialInterface* Material = OwnMaterials.IsValidIndex(Group) ? OwnMaterials[Group] : nullptr;
            int32 Slot = Result.Materials.IndexOfByKey(Material);
            if (Slot == INDEX_NONE) Slot = Result.Materials.Add(Material);
            SlotOf.Add(Group, Slot);
            Group = Slot;
        }
        // Manifold takes only closed oriented manifolds: close one that is not, exactly (welds, flips, hole caps),
        // or refuse it; a remesh would move the surface the caller placed.
        const McpSpatial::FResult Valid = McpSpatial::Validate(Meshes[I]);
        if (!Valid.bOk || Valid.Volume <= 0.0)
        {
            McpSpatial::FRepairReport Report;
            McpSpatial::FMesh Repaired;
            McpSpatial::FRepairOptions Options;
            Options.Mode = McpSpatial::ERepairMode::Exact;
            Options.SolidifyThickness = 0.0;
            if (!bRepair || !McpSpatial::Repair(Meshes[I], Options, Repaired, Report))
            {
                Result.ErrorCode = TEXT("NOT_MANIFOLD");
                Result.Error = FString::Printf(TEXT("operand %d is not a closed manifold (%d boundary edges, %d non-manifold edges, %d "
                                                    "flipped edges)%s"),
                                               I, Report.Before.BoundaryEdges, Report.Before.NonManifoldEdges, Report.Before.InconsistentEdges,
                                               bRepair ? *FString::Printf(TEXT(" and the exact repair could not close it: %s"), *Report.Error) : TEXT(""));
                Result.FailedOperand = I;
                return Result;
            }
            Meshes[I] = MoveTemp(Repaired);
            Result.RepairedOperands.Add(I);
        }
        Result.OperandVolumes.Add(McpSpatial::Validate(Meshes[I]).Volume);
    }
    TArray<McpSpatial::FBoolOperand> Chain;
    for (int32 I = 0; I < Operands.Num(); ++I) Chain.Add({&Meshes[I], Operands[I].Op});
    Result.Boolean = McpSpatial::Boolean(Chain);
    Result.bOk = Result.Boolean.bOk;
    if (!Result.bOk)
    {
        Result.ErrorCode = Result.Boolean.ErrorCode;
        Result.Error = Result.Boolean.Error;
        Result.FailedOperand = Result.Boolean.FailedOperand;
    }
    return Result;
}

UStaticMesh* McpWriteStaticMesh(const McpSpatial::FMesh& Mesh, TArrayView<UMaterialInterface* const> Materials, const FString& AssetPath,
                                const FVector& PivotWorld, const FString& Collision, FString& OutCode, FString& OutError)
{
    UDynamicMesh* Dyn = NewObject<UDynamicMesh>(GetTransientPackage());
    Dyn->EditMesh([&](UE::Geometry::FDynamicMesh3& Out) { McpSpatialMeshes::ToDynamicMesh(Mesh, FTransform(PivotWorld), Out); });
    const bool bReplacing = McpAssetExists(AssetPath);
    if (const UPackage* Existing = FindPackage(nullptr, *AssetPath); Existing && Existing->IsDirty()) {
        OutCode = TEXT("UNSAVED_CHANGES"); OutError = TEXT("Save or move the existing mesh before replacing it."); return nullptr;
    }
    FGeometryScriptCreateNewStaticMeshAssetOptions CreateOptions;
    // The normals carried through the boolean keep each cut face hard against its neighbours; recomputing them would
    // smooth across the cut edges.
    CreateOptions.bEnableRecomputeNormals = false;
    CreateOptions.bEnableRecomputeTangents = true;
    FMcpGeometryScriptOutcome Outcome = EGeometryScriptOutcomePins::Failure;
    UStaticMesh* Created = UGeometryScriptLibrary_CreateNewAssetFunctions::CreateNewStaticMeshAssetFromMesh(Dyn, AssetPath, CreateOptions, Outcome, nullptr);
    if (!Created || Outcome != EGeometryScriptOutcomePins::Success)
    {
        OutCode = TEXT("ASSET_CREATION_FAILED");
        OutError = FString::Printf(TEXT("could not create %s"), *AssetPath);
        return nullptr;
    }
    const int32 Slots = FMath::Max(1, Materials.Num());
    TArray<UMaterialInterface*> SlotMaterials(Materials.GetData(), Materials.Num());
    McpGeometryHandlers::ApplyConversionMaterials(Created, SlotMaterials, Slots);
    McpGeometryHandlers::ApplyConversionCollision(Created, Collision);
    if (!McpSafeAssetSave(Created))
    {
        OutCode = TEXT("SAVE_FAILED");
        // Not left in memory to be saved later by someone else: a mesh it replaced goes back to its saved state, a new
        // one is removed.
        if (bReplacing)
        {
            FText ReloadError;
            if (!UPackageTools::ReloadPackages(TArray<UPackage*>{Created->GetPackage()}, ReloadError, EReloadPackagesInteractionMode::AssumePositive)) {
                OutCode = TEXT("ROLLBACK_FAILED"); OutError = TEXT("Save and reload failed: ") + ReloadError.ToString(); return nullptr;
            }
            OutError = FString::Printf(TEXT("%s could not be saved; the mesh there was put back as saved"), *AssetPath);
        }
        else
        {
            if (!McpSafeOperations::McpDeleteAssetAndFile(Created->GetPathName())) {
                OutCode = TEXT("ROLLBACK_FAILED"); OutError = TEXT("Save failed and the new asset remains: ") + AssetPath; return nullptr;
            }
            OutError = FString::Printf(TEXT("%s could not be saved; nothing was created"), *AssetPath);
        }
        return nullptr;
    }
    return Created;
}
#endif // MCP_HAS_FULL_GEOMETRY_SCRIPT
