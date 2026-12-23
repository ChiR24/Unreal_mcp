#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsLods.h"
#include "Safety/McpSafeOperations.h"
#include "Engine/StaticMesh.h"

int32 McpHandlerUtils::FirstLodWithOwnGeometry(const UStaticMesh& Mesh)
{
    for (int32 LODIndex = 1; LODIndex < Mesh.GetNumSourceModels(); ++LODIndex)
    {
        if (Mesh.IsMeshDescriptionValid(LODIndex))
        {
            return LODIndex;
        }
    }
    return INDEX_NONE;
}

// An undo step is the caller's to open; it gives back what was there, dropped geometry too.
bool McpHandlerUtils::ApplyProgressiveLods(UStaticMesh* Mesh, int32 NumLODs)
{
    Mesh->Modify();
    // An LOD with geometry of its own would be built from that, halved, not from LOD 0: from it on they are made anew.
    const int32 Own = FirstLodWithOwnGeometry(*Mesh);
    if (Own != INDEX_NONE)
    {
        // Each LOD's geometry is an object of its own, which Modify() on the mesh does not record: undo gave the LODs back empty.
        for (int32 LODIndex = Own; LODIndex < Mesh->GetNumSourceModels(); ++LODIndex)
        {
            Mesh->ModifyMeshDescription(LODIndex);
        }
        Mesh->SetNumSourceModels(Own);
    }
    Mesh->SetNumSourceModels(NumLODs);
    for (int32 LODIndex = 1; LODIndex < NumLODs; ++LODIndex)
    {
        FStaticMeshSourceModel& SourceModel = Mesh->GetSourceModel(LODIndex);
        // 50%, 25%, 12.5%...
        const float ReductionPercent = 1.0f / FMath::Pow(2.0f, static_cast<float>(LODIndex));
        SourceModel.ReductionSettings.PercentTriangles = ReductionPercent;
        SourceModel.ReductionSettings.PercentVertices = ReductionPercent;
        SourceModel.BuildSettings.bRecomputeNormals = false;
        SourceModel.BuildSettings.bRecomputeTangents = false;
        SourceModel.BuildSettings.bUseMikkTSpace = true;
    }
    Mesh->PostEditChange(); // rebuilds the render data once
    return McpSafeOperations::McpSafeAssetSave(Mesh);
}
