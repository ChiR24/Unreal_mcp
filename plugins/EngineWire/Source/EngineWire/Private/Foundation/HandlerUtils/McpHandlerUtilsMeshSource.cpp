#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"

#include "Engine/StaticMesh.h"
#include "MeshDescription.h"

namespace McpHandlerUtils
{
namespace MeshSourceParts // named: a unity blob merges files, and anonymous helper names collide
{
static TArray<TWeakObjectPtr<UStaticMesh>> Noted; // oldest first; game thread only, as the handlers are
static int64 AskedFor = -1; // what TrimMeshSources last kept to, while nothing was noted since

// Each source model Mesh holds loaded and has committed too: one never committed is the only copy of its geometry.
template <typename FDo>
void ForEachLoaded(UStaticMesh& Mesh, FDo Do)
{
	const auto Ask = [&Do](FStaticMeshSourceModel& Model)
	{
		const FMeshDescriptionBulkData* Committed = Model.GetMeshDescriptionBulkData();
		const FMeshDescription* Loaded = Committed && !Committed->IsEmpty() ? Model.GetCachedMeshDescription() : nullptr;
		if (Loaded)
		{
			Do(Model, Loaded->Triangles().Num());
		}
	};
	for (int32 Lod = 0; Lod < Mesh.GetNumSourceModels(); ++Lod)
	{
		Ask(Mesh.GetSourceModel(Lod));
	}
#if MCP_HAS_STATICMESH_HIRES_SOURCE_MODEL
	Ask(Mesh.GetHiResSourceModel());
#endif
}
} // namespace MeshSourceParts

const FMeshDescription* MeshSource(const UStaticMesh* Mesh)
{
	NoteMeshSource(Mesh);
	return Mesh ? Mesh->GetMeshDescription(0) : nullptr;
}

void NoteMeshSource(const UObject* Object)
{
	using namespace MeshSourceParts;
	if (const UStaticMesh* Mesh = Cast<UStaticMesh>(Object))
	{
		const TWeakObjectPtr<UStaticMesh> Each(const_cast<UStaticMesh*>(Mesh)); // what is loaded is a cache to the engine as well
		Noted.Remove(Each);
		Noted.Add(Each);
		AskedFor = -1;
	}
}

void TrimMeshSources(int64 KeptTriangles)
{
	using namespace MeshSourceParts;
	if (KeptTriangles == AskedFor)
	{
		return;
	}
	AskedFor = KeptTriangles;
	int64 Newer = 0;
	for (int32 Index = Noted.Num() - 1; Index >= 0; --Index)
	{
		UStaticMesh* Mesh = Noted[Index].Get();
		if (Mesh && Mesh->IsCompiling())
		{
			AskedFor = -1; // its build reads the source on another thread: the next tick asks again
			continue;
		}
		int64 Triangles = 0;
		if (Mesh)
		{
			ForEachLoaded(*Mesh, [&Triangles](FStaticMeshSourceModel&, int32 Count) { Triangles += Count; });
		}
		if (Triangles > 0 && Newer < KeptTriangles)
		{
			Newer += Triangles;
			continue;
		}
		if (Triangles > 0)
		{
			ForEachLoaded(*Mesh, [](FStaticMeshSourceModel& Model, int32) { Model.ClearMeshDescription(); });
		}
		Noted.RemoveAt(Index);
	}
}
} // namespace McpHandlerUtils
