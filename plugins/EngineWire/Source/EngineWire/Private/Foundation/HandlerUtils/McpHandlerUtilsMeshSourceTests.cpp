#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Domains/Scripts/Tests/McpDailyCalls.h"
#include "Core/Compatibility/McpPackageCompat.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsUnload.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "HAL/FileManager.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "Safety/McpSafeOperations.h"
#include "StaticMeshAttributes.h"
#include "Testing/McpIsolatedTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMeshSourceTest, "EngineWire.Foundation.MeshSource",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpIdleMeshesTest, "EngineWire.Foundation.IdleMeshes",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Of two sources read the older goes and the newer stays, and both read the same afterwards; a mesh a call saved is let go
// of as one it read; and a source never committed, the only copy of its geometry, stays whatever is asked.
bool FMcpMeshSourceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UStaticMesh* Cone = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cone.Cone"));
	if (!TestNotNull(TEXT("the engine's cube"), Cube) || !TestNotNull(TEXT("the engine's cone"), Cone))
	{
		return false;
	}
	const auto IsLoaded = [](const UStaticMesh* Mesh) { return Mesh->GetSourceModel(0).GetCachedMeshDescription() != nullptr; };
	const auto TrianglesOf = [](const UStaticMesh* Mesh)
	{
		const FMeshDescription* Source = McpHandlerUtils::MeshSource(Mesh);
		return Source ? Source->Triangles().Num() : 0;
	};
	const int32 InCube = TrianglesOf(Cube), InCone = TrianglesOf(Cone);
	TestTrue(TEXT("both have a source"), InCube > 0 && InCone > 0);
	McpHandlerUtils::TrimMeshSources(1);
	TestFalse(TEXT("the older source is let go of"), IsLoaded(Cube));
	TestTrue(TEXT("the last one read stays for the next read"), IsLoaded(Cone));
	McpHandlerUtils::TrimMeshSources(0);
	TestFalse(TEXT("none stays where none is to be kept"), IsLoaded(Cone));
	TestTrue(TEXT("both read as before"), TrianglesOf(Cube) == InCube && TrianglesOf(Cone) == InCone);
	McpHandlerUtils::TrimMeshSources();
	TestTrue(TEXT("two small sources stay loaded between calls"), IsLoaded(Cube) && IsLoaded(Cone));

	const FString Name = TEXT("/Game/McpMeshSourceTest_") + FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8);
	const FString File = FPackageName::LongPackageNameToFilename(Name, FPackageName::GetAssetPackageExtension());
	UPackage* Package = CreatePackage(*Name);
	UStaticMesh* Saved = DuplicateObject<UStaticMesh>(Cube, Package, *FPackageName::GetShortName(Name));
	UStaticMesh* Fresh = NewObject<UStaticMesh>(GetTransientPackage());
	ON_SCOPE_EXIT
	{
		McpHandlerUtils::TrimMeshSources(0);
		Fresh->MarkAsGarbage();
		Saved->ClearFlags(RF_Public | RF_Standalone);
		Saved->MarkAsGarbage();
		Package->SetDirtyFlag(false);
		Package->MarkAsGarbage();
		IFileManager::Get().Delete(*File, false, true, true);
	};
	Saved->SetFlags(RF_Public | RF_Standalone);
	Saved->GetMeshDescription(0); // as the build of an imported mesh leaves it
	TestTrue(TEXT("the copy is saved"), McpSafeOperations::McpSafeAssetSave(Saved));
	McpHandlerUtils::TrimMeshSources(0);
	TestFalse(TEXT("a saved mesh's source is let go of"), IsLoaded(Saved));
	TestEqual(TEXT("and reads the same"), TrianglesOf(Saved), InCube);

	Fresh->SetNumSourceModels(1);
	FMeshDescription* Only = Fresh->CreateMeshDescription(0);
	FStaticMeshAttributes(*Only).Register();
	TArray<FVertexInstanceID> Corners;
	for (int32 Corner = 0; Corner < 3; ++Corner)
	{
		Corners.Add(Only->CreateVertexInstance(Only->CreateVertex()));
	}
	Only->CreateTriangle(Only->CreatePolygonGroup(), Corners);
	McpHandlerUtils::NoteMeshSource(Fresh);
	McpHandlerUtils::TrimMeshSources(0);
	TestTrue(TEXT("a source never committed stays"), IsLoaded(Fresh));
	return true;
}

// Of four meshes a call saved, the one nothing uses goes and is there again when it is asked for. The one in the level and the
// one changed since stay as they are; the one a step of the undo history changed stays until that history goes.
bool FMcpIdleMeshesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!McpRequireIsolatedTest(*this)) return false;
	FMcpDaily Daily(*this);
	Daily.Run(TEXT(R"ew(
(for one (list "IDLE" "USED" "OPEN" "DONE") (asset.duplicate :sourcePath "/Engine/BasicShapes/Cone" :destinationPath (+ "/Game/DAILY/" one "_DAILY")))
(control_actor.spawn :spawnKind "class" :meshPath "/Game/DAILY/USED_DAILY" :actorName "DAILY_A" :location (list 0 0 300000))
)ew"));
	const TWeakObjectPtr<UStaticMesh> Idle = Daily.Asset<UStaticMesh>(TEXT("IDLE_")), Used = Daily.Asset<UStaticMesh>(TEXT("USED_"));
	const TWeakObjectPtr<UStaticMesh> Open = Daily.Asset<UStaticMesh>(TEXT("OPEN_")), Done = Daily.Asset<UStaticMesh>(TEXT("DONE_"));
	if (Daily.bOff || !TestTrue(TEXT("four meshes"), Idle.IsValid() && Used.IsValid() && Open.IsValid() && Done.IsValid()))
	{
		return Daily.bOff;
	}
	GEditor->ResetTransaction(FText::FromString(TEXT("idle meshes test")));
	Daily.Run(TEXT(R"((asset.process_asset :process "mesh_collision" :assetPath "/Game/DAILY/DONE_DAILY" :collisionType "none"))"));
	Open->GetPackage()->SetDirtyFlag(true);
	const auto StaysLoaded = [](const TWeakObjectPtr<UStaticMesh>& Mesh) { return Mesh.IsValid() && Mesh->HasAnyFlags(RF_Standalone); };
	McpHandlerUtils::UnloadIdleMeshes(MAX_uint64 / 2);
	TestTrue(TEXT("nothing goes before the editor has grown"), Idle.IsValid());
	const int32 Steps = GEditor->Trans->GetQueueLength();
	McpHandlerUtils::UnloadIdleMeshes(0);
	TestTrue(TEXT("cleanup preserves the whole undo queue"), Steps > 0 && GEditor->Trans->GetQueueLength() == Steps);
	TestFalse(TEXT("the idle one goes"), Idle.IsValid());
	TestTrue(TEXT("the one in the level stays"), StaysLoaded(Used) && Used->GetPackage()->IsFullyLoaded());
	TestTrue(TEXT("and the one changed since"), StaysLoaded(Open));
	TestTrue(TEXT("and the one an undo would change back"), StaysLoaded(Done));
	const UStaticMesh* const Again = Daily.Asset<UStaticMesh>(TEXT("IDLE_"));
	TestTrue(TEXT("asked for, the idle one is read again"), Again && Again->GetNumTriangles(0) > 0 && Again->GetNumTriangles(0) == Used->GetNumTriangles(0));
	McpHandlerUtils::UnloadIdleMeshes(0);
	TestTrue(TEXT("another collection keeps the mesh and its undo step"), StaysLoaded(Done) && GEditor->Trans->GetQueueLength() == Steps);
	TestTrue(TEXT("the step can still be undone"), GEditor->UndoTransaction());
	if (!Open.IsValid()) return false;
	UPackage* const Dirty = Open->GetPackage();
	McpCompat::MarkAsUnloaded(*Dirty, 0);
	{
		McpHandlerUtils::FMcpLoadedToRead Read;
	}
	TestTrue(TEXT("a read keeps a previously dirty partial package"), StaysLoaded(Open) && Open->GetPackage()->IsDirty());
	if (Open.IsValid())
	{
		Open->GetPackage()->MarkAsFullyLoaded();
		Open->GetPackage()->SetDirtyFlag(false);
	}
	return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
