// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/Import/McpImportBuildOnce.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AssetCompilingManager.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Engine/StaticMesh.h"
#include MCP_MATERIAL_DOMAIN_HEADER
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpImportBuildOnceTest, "EngineWire.AssetWorkflow.ImportBuildOnce", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The importer's two steps on a cube, a build and the notice that builds again: the mesh is built once, unless a material in its slot
// became two-sided between them. And it is an asset as any other afterwards, also where the notice never came.
bool FMcpImportBuildOnceTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const TStrongObjectPtr<UStaticMesh> Mesh(DuplicateObject<UStaticMesh>(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")), GetTransientPackage()));
    const TStrongObjectPtr<UMaterialInstanceConstant> Paint(NewObject<UMaterialInstanceConstant>(GetTransientPackage()));
    Paint->SetParentEditorOnly(UMaterial::GetDefaultMaterial(MD_Surface));
    Mesh->GetStaticMaterials()[0].MaterialInterface = Paint.Get();
    int32 Builds = 0;
    Mesh->OnPostMeshBuild().AddLambda([&Builds](UStaticMesh*) { ++Builds; });
    const auto Finish = [&Mesh]
    {
        TArray<UObject*> Objects{Mesh.Get()};
        MCP_FINISH_COMPILATION_FOR_OBJECTS(FAssetCompilingManager::Get(), Objects);
    };
    const auto Import = [&](bool bTurns, bool bStops)
    {
        Builds = 0;
        FMcpImportBuildOnce Once;
        Once.Watch(*Mesh);
        Mesh->Build(true);
        Finish();
        if (bTurns)
        {
            Paint->BasePropertyOverrides.bOverride_TwoSided = true;
            Paint->BasePropertyOverrides.TwoSided = true;
            Paint->PostEditChange();
        }
        const TCHAR* const Between = Mesh->IsTemplate() ? TEXT("held") : TEXT("not held");
        bStops ? Once.End() : Mesh->PostEditChange();
        Finish();
        return FString::Printf(TEXT("%d %s%s"), Builds, Between, Mesh->IsTemplate() ? TEXT(", a template") : TEXT(""));
    };
    TestEqual(TEXT("built once"), Import(false, false), FString(TEXT("1 held")));
    TestEqual(TEXT("built again for a material that changed"), Import(true, false), FString(TEXT("2 held")));
    TestEqual(TEXT("an import that stops lets go of it"), Import(false, true), FString(TEXT("1 held")));
    Mesh->PostEditChange();
    Finish();
    return TestEqual(TEXT("and it is built as ever from then on"), Builds, 2);
}
#endif
