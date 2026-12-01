// Copyright (c) 2025 EngineWire Contributors
//
// The solved biome written as a PCG graph: per species, a Create Points node holding its solved points (transform, scale,
// seed) wired into a Static Mesh Spawner of its mesh; per landmark the same, with its one point. The graph is the layout itself, so it regenerates the same biome,
// partitioned or not, and stays editable as any graph is; a new layout is a new compile_biome.

#include "Biome/McpBiomeHandlers.h"

#if MCP_HAS_PCG
#include "Engine/StaticMesh.h"
#include "PCGPoint.h"
#include "UObject/UObjectGlobals.h"

namespace McpBiome
{
bool WriteGraph(UPCGGraph* Graph, const FSpec& Spec, const FResult& Solved, const TArray<FLandmarkPose>& Landmarks, FString& OutError)
{
    Graph->Modify();
    TArray<UPCGNode*> Old(Graph->GetNodes());
    for (UPCGNode* Node : Old)
    {
        Graph->RemoveNode(Node);
    }
    // One Create Points node of these transforms wired into a Static Mesh Spawner of the mesh, on row Row.
    const auto AddPair = [&](const FString& Name, const UStaticMesh* Mesh, const TArray<FTransform>& Transforms, int32 Row) -> bool
    {
        // Create Points is reached by reflection: its settings class is not exported from the PCG module on UE 5.4, so
        // its StaticClass, PointsToCreate and bCullPointsOutsideVolume can't be linked against there.
        UClass* CreatePointsClass = FindObject<UClass>(nullptr, TEXT("/Script/PCG.PCGCreatePointsSettings"));
        FArrayProperty* PointsProperty = CreatePointsClass ? FindFProperty<FArrayProperty>(CreatePointsClass, TEXT("PointsToCreate")) : nullptr;
        const FStructProperty* PointType = PointsProperty ? CastField<FStructProperty>(PointsProperty->Inner) : nullptr;
        PointsProperty = PointType && PointType->Struct == FPCGPoint::StaticStruct() ? PointsProperty : nullptr;
        UPCGSettings* PointSettings = nullptr;
        UPCGNode* Points = PointsProperty ? Graph->AddNodeOfType(CreatePointsClass, PointSettings) : nullptr;
        UPCGSettings* SpawnSettings = nullptr;
        UPCGNode* Spawner = Graph->AddNodeOfType(UPCGStaticMeshSpawnerSettings::StaticClass(), SpawnSettings);
        if (!Points || !PointSettings || !Spawner || !McpPCGHandlers::ApplyStaticMeshSpawnerMeshPath(SpawnSettings, Mesh->GetPathName(), OutError))
        {
            OutError = OutError.IsEmpty() ? TEXT("The PCG graph refused a Create Points or Static Mesh Spawner node.") : OutError;
            return false;
        }
        Points->NodeTitle = FName(*FString::Printf(TEXT("%s points"), *Name));
        Spawner->NodeTitle = FName(*FString::Printf(TEXT("%s spawner"), *Name));
        Points->SetNodePosition(0, Row * 300);
        Spawner->SetNodePosition(400, Row * 300);
        PointSettings->Modify();
        // Points in world space: CoordinateSpace World from UE 5.4, GridPivot Global before it (each the enum's first
        // value, and the default); the bounds cull would drop a point on the bounds' rim, so it is off.
        for (const TCHAR* Space : {TEXT("CoordinateSpace"), TEXT("GridPivot")})
        {
            if (FEnumProperty* Property = FindFProperty<FEnumProperty>(CreatePointsClass, Space))
            {
                Property->GetUnderlyingProperty()->SetIntPropertyValue(Property->ContainerPtrToValuePtr<void>(PointSettings), static_cast<int64>(0));
                break;
            }
        }
        if (FBoolProperty* Cull = FindFProperty<FBoolProperty>(CreatePointsClass, TEXT("bCullPointsOutsideVolume")))
        {
            Cull->SetPropertyValue_InContainer(PointSettings, false);
        }
        TArray<FPCGPoint>& Created = *PointsProperty->ContainerPtrToValuePtr<TArray<FPCGPoint>>(PointSettings);
        Created.Reset();
        for (const FTransform& Each : Transforms)
        {
            FPCGPoint& Point = Created.Emplace_GetRef();
            Point.Transform = Each;
            Point.Density = 1.0f;
            Point.Seed = Created.Num();
        }
        Graph->AddEdge(Points, PCGPinConstants::DefaultOutputLabel, Spawner, PCGPinConstants::DefaultInputLabel);
        return true;
    };
    for (int32 SpeciesIndex = 0; SpeciesIndex < Spec.Species.Num(); ++SpeciesIndex)
    {
        TArray<FTransform> Transforms;
        for (const FInstance& Each : Solved.Instances)
        {
            if (Each.Species == SpeciesIndex)
            {
                Transforms.Add(FTransform(Each.Rotation, Each.Location, FVector(Each.Scale)));
            }
        }
        if (!AddPair(Spec.Species[SpeciesIndex].Name, Spec.Meshes[SpeciesIndex], Transforms, SpeciesIndex))
        {
            return false;
        }
    }
    // Each landmark its own pair, one point, where the layout put it.
    for (int32 L = 0; L < Landmarks.Num() && L < Spec.Landmarks.Num(); ++L)
    {
        const TArray<FTransform> One = {FTransform(FRotator(0.0, Landmarks[L].Yaw, 0.0), Landmarks[L].Location)};
        if (!AddPair(Spec.Landmarks[L].Name, Spec.LandmarkMeshes[L], One, Spec.Species.Num() + L))
        {
            return false;
        }
    }
    Graph->MarkPackageDirty();
    return true;
}
} // namespace McpBiome
#endif
