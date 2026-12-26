// Copyright (c) 2025 EngineWire Contributors

#include "Destruction/McpDestruction.h"

#if MCP_HAS_DESTRUCTION
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Foundation/BridgeHelpers/Responses/McpResponses.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/GeometryCollectionEngineConversion.h"
#include "GeometryCollection/GeometryCollectionObject.h"
#include "Materials/MaterialInterface.h"
#include "MeshDescription.h"
#include <type_traits>

namespace McpDestruction
{
bool CheckSource(const UStaticMeshComponent& Component, FString& Error, FString& Code)
{
	if (Component.IsA<UInstancedStaticMeshComponent>())
	{
		return McpRefuse(Error, Code, TEXT("Convert instanced meshes to individual static mesh actors before fracturing them. Nothing was changed."));
	}
	const UStaticMesh* Mesh = Component.GetStaticMesh();
	if (!IsValid(Mesh)) return McpRefuse(Error, Code, TEXT("A source mesh is missing."), TEXT("NOT_A_STATIC_MESH"));
	if (!McpCapabilityPrincipal::ActiveRequestPermitsReferenceTo(Mesh) ||
		Component.GetMaterials().ContainsByPredicate([](const UMaterialInterface* Material) { return !McpCapabilityPrincipal::ActiveRequestPermitsReferenceTo(Material); }))
	{
		return McpRefuse(Error, Code, TEXT("A source mesh or material is outside the caller's paths. Nothing was changed."), TEXT("PATH_NOT_PERMITTED"));
	}
	// AppendStaticMesh dereferences the description it chooses before it can report failure.
	const FMeshDescription* Source = nullptr;
#if MCP_HAS_STATICMESH_HIRES_SOURCE_MODEL
	if (Mesh->IsHiResMeshDescriptionValid())
	{
		McpHandlerUtils::NoteMeshSource(Mesh);
		Source = Mesh->GetHiResMeshDescription();
	}
	else
#endif
	if (Mesh->GetNumSourceModels() > 0)
	{
		Source = McpHandlerUtils::MeshSource(Mesh);
	}
	if (!Source || !Source->Triangles().Num())
	{
		return McpRefuse(Error, Code, TEXT("Every source mesh needs editable triangle geometry. Nothing was changed."), TEXT("NOT_A_STATIC_MESH"));
	}
	return true;
}

// Older conversion overloads report success only through the collection they changed.
template <typename FAppend>
static bool TryAppendMesh(FAppend&& Append)
{
	if constexpr (std::is_void_v<decltype(Append())>)
	{
		Append();
		return true;
	}
	else return Append();
}

bool AppendSource(const UStaticMeshComponent& Component, const FTransform& Reference, UGeometryCollection& Asset, FGeometryCollection& Collection)
{
	const FTransform Local = Component.GetComponentTransform().GetRelativeTransform(Reference);
	const TArray<UMaterialInterface*> Materials = Component.GetMaterials();
	const int32 First = Collection.Transform.Num();
	const int32 Faces = Collection.Indices.Num();
	const bool bAdded = TryAppendMesh([&]() {
		return FGeometryCollectionEngineConversion::AppendStaticMesh(Component.GetStaticMesh(), Materials, Local, &Asset, false, false, false, false);
	});
	if (!bAdded || Collection.Transform.Num() <= First || Collection.Indices.Num() <= Faces) return false;
	Asset.GeometrySource.Emplace(FSoftObjectPath(Component.GetStaticMesh()), Local, TArray<TObjectPtr<UMaterialInterface>>(Materials), false, false);
	for (int32 Bone = First; Bone < Collection.Transform.Num(); ++Bone)
	{
		Collection.BoneName[Bone] = Component.GetOwner()->GetActorLabel();
	}
	return true;
}
} // namespace McpDestruction
#endif
