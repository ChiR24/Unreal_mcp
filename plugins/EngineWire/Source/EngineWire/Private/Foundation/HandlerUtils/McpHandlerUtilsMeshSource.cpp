#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"

#include "Core/Compatibility/McpPackageCompat.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Foundation/Diagnostics/McpLowMemory.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "MeshDescription.h"
#include "Misc/PackageName.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"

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
	TArray<TWeakObjectPtr<UStaticMesh>> Asked;
	TArray<TWeakObjectPtr<UObject>> Standing; // what had the flag that keeps an asset loaded, to be given back to those that stay
	for (auto Each = Touched.CreateIterator(); Each; ++Each)
	{
		UStaticMesh* const Mesh = Each->Get();
		UPackage* const Package = Mesh ? Mesh->GetPackage() : nullptr;
		if (!Package)
		{
			Each.RemoveCurrent();
			continue;
		}
		if (Package == GetTransientPackage() || Package->IsDirty() || Mesh->IsCompiling() || !FPackageName::DoesPackageExist(Package->GetName()) ||
			(Editors && Editors->FindEditorsForAsset(Mesh).Num() > 0))
		{
			continue;
		}
		ForEachObjectWithPackage(Package, [&Standing](UObject* Object)
		{
			if (Object->HasAnyFlags(RF_Standalone))
			{
				Object->ClearFlags(RF_Standalone);
				Standing.Add(Object);
			}
			return true;
		});
		McpCompat::MarkAsUnloaded(*Package, 0); // else what is read from it next is looked for in what is left of it
		Asked.Add(*Each);
	}
	if (Asked.Num() == 0)
	{
		return false;
	}
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	for (const TWeakObjectPtr<UObject>& Each : Standing)
	{
		if (UObject* const Object = Each.Get())
		{
			Object->SetFlags(RF_Standalone);
		}
	}
	bool bStays = false;
	for (const TWeakObjectPtr<UStaticMesh>& Each : Asked)
	{
		if (const UStaticMesh* const Mesh = Each.Get())
		{
			Mesh->GetPackage()->MarkAsFullyLoaded();
			bStays = true;
		}
	}
	return bStays;
}
} // namespace MeshSourceParts

bool UnloadIdleMeshes(uint64 Grown, uint64 Much)
{
	using namespace MeshSourceParts;
	if (Touched.Num() == 0 || !GEditor || IsPlaySessionRunning() || McpLowMemory::EditorHolds() < HeldThen + Grown)
	{
		return false;
	}
	const bool bUndoToo = LetIdleGo() && McpLowMemory::EditorHolds() > Much && !GEditor->IsTransactionActive();
	if (bUndoToo)
	{
		GEditor->ResetTransaction(NSLOCTEXT("EngineWire", "IdleMeshes", "Meshes of earlier imports let go of"));
		LetIdleGo();
	}
	HeldThen = McpLowMemory::EditorHolds();
	return bUndoToo;
}
} // namespace McpHandlerUtils
