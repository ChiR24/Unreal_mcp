#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"

#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/StaticMesh.h"
#include "Foundation/Diagnostics/McpLowMemory.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsUnload.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "MeshDescription.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

namespace McpHandlerUtils
{
namespace MeshSourceParts // named: a unity blob merges files, and anonymous helper names collide
{
static TArray<TWeakObjectPtr<UStaticMesh>> Noted; // oldest first; game thread only, as the handlers are
static int64 AskedFor = -1; // what TrimMeshSources last kept to, while nothing was noted since
static TSet<TWeakObjectPtr<UStaticMesh>> Touched; // every mesh noted, for UnloadIdleMeshes
static uint64 HeldThen = 0; // what the editor held as the first was noted, or after the last collection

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
		HeldThen = HeldThen ? HeldThen : McpLowMemory::EditorHolds();
		Touched.Add(Each);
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

namespace MeshSourceParts
{
// One collection with the noted meshes that may go no longer kept loaded; whether any of them is still there after it.
static bool LetIdleGo()
{
	UAssetEditorSubsystem* const Editors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
	TArray<UPackage*> Idle;
	for (auto Each = Touched.CreateIterator(); Each; ++Each)
	{
		UStaticMesh* const Mesh = Each->Get();
		if (!Mesh)
		{
			Each.RemoveCurrent();
		}
		else if (!Editors || Editors->FindEditorsForAsset(Mesh).Num() == 0)
		{
			Idle.Add(Mesh->GetPackage());
		}
	}
	return UnloadUnused(Idle);
}

// Whether the undo history is what still holds one of the noted meshes: a step changed it, or a part of it as its collision,
// and no component draws it, the level's or a Blueprint's.
static bool HistoryHolds()
{
	TSet<const UObject*> Drawn;
	TSet<const UPackage*> Held;
	for (TObjectIterator<UStaticMeshComponent> It; It; ++It)
	{
		Drawn.Add(It->GetStaticMesh());
	}
	for (const TWeakObjectPtr<UStaticMesh>& Each : Touched)
	{
		if (Each.IsValid() && !Each->GetPackage()->IsDirty() && !Drawn.Contains(Each.Get()))
		{
			Held.Add(Each->GetPackage());
		}
	}
	for (int32 Step = 0; GEditor->Trans && Held.Num() > 0 && Step < GEditor->Trans->GetQueueLength(); ++Step)
	{
		TArray<UObject*> Changed;
		GEditor->Trans->GetTransaction(Step)->GetTransactionObjects(Changed);
		if (Changed.ContainsByPredicate([&Held](const UObject* Object) { return Object && Held.Contains(Object->GetPackage()); }))
		{
			return true;
		}
	}
	return false;
}
} // namespace MeshSourceParts

bool UnloadIdleMeshes(uint64 Grown, uint64 Much)
{
	using namespace MeshSourceParts;
	const bool bGrown = Grown == 0 || McpLowMemory::EditorHolds() >= HeldThen + Grown; // what it holds falls as well, by a little at any time
	if (Touched.Num() == 0 || !GEditor || IsPlaySessionRunning() || !bGrown)
	{
		return false;
	}
	const bool bUndoToo = LetIdleGo() && McpLowMemory::EditorHolds() > Much && !GEditor->IsTransactionActive() && HistoryHolds();
	if (bUndoToo)
	{
		GEditor->ResetTransaction(NSLOCTEXT("EngineWire", "IdleMeshes", "Meshes of earlier imports let go of"));
		LetIdleGo();
	}
	HeldThen = McpLowMemory::EditorHolds();
	return bUndoToo;
}
} // namespace McpHandlerUtils
