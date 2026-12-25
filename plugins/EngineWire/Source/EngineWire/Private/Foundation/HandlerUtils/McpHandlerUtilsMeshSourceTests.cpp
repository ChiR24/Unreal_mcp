#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/StaticMesh.h"
#include "HAL/FileManager.h"
#include "MeshDescription.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "Safety/McpSafeOperations.h"
#include "StaticMeshAttributes.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMeshSourceTest, "EngineWire.Foundation.MeshSource",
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

#endif // WITH_DEV_AUTOMATION_TESTS
