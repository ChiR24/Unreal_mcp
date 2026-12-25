// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/Import/McpImportNamesPipeline.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_IMPORT_INTO_FOLDER
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/AssetWorkflow/Operations/McpAssetImportCollect.h"
#include "Testing/McpIsolatedTest.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"
#include "Engine/StaticMesh.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "StaticMeshResources.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpImportNormalsTest, "EngineWire.AssetWorkflow.ImportOverNormals", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpImportReusedTest, "EngineWire.AssetWorkflow.ImportReusedMaterials", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The materials a file shares with those already in the folder are told of in one sentence, not one each.
bool FMcpImportReusedTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    TArray<FMcpImportClash> Clashes;
    for (const TCHAR* Name : {TEXT("Brass"), TEXT("Cream"), TEXT("Rope")})
    {
        Clashes.Add({TEXT("Material"), Name, FString(TEXT("/Game/Props/")) + Name, FString()});
        Clashes.Last().bReused = true;
    }
    const TSharedPtr<FJsonObject> Reply = MakeShared<FJsonObject>();
    McpAppendClashWarnings(Clashes, TSet<FString>(), FString(), FString(), Reply);
    const TArray<FString> Said = McpHandlerUtils::GetStringArrayField(Reply, TEXT("warnings"));
    return TestEqual(TEXT("one warning"), Said.Num(), 1) &&
        TestTrue(TEXT("with the folder and the three names"), Said[0].Contains(TEXT("/Game/Props has")) && Said[0].Contains(TEXT("Brass, Cream, Rope")));
}

namespace
{
// A flat plate of one metre as a glTF file, its normals leaning 45 degrees from up.
FString McpLeaningPlate()
{
    const float L = FMath::Sqrt(0.5f);
    const float Numbers[] = {0, 0, 0, 0, 0, 1, 1, 0, 1, 1, 0, 0, L, L, 0, L, L, 0, L, L, 0, L, L, 0}; // four places, four normals
    const uint16 Corners[] = {0, 1, 2, 0, 2, 3};
    TArray<uint8> Bytes(reinterpret_cast<const uint8*>(Numbers), sizeof(Numbers));
    Bytes.Append(reinterpret_cast<const uint8*>(Corners), sizeof(Corners));
    return FString(TEXT(R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0,"name":"Plate"}],
"meshes":[{"name":"Plate","primitives":[{"attributes":{"POSITION":0,"NORMAL":1},"indices":2}]}],
"accessors":[{"bufferView":0,"componentType":5126,"count":4,"type":"VEC3","min":[0,0,0],"max":[1,0,1]},
{"bufferView":1,"componentType":5126,"count":4,"type":"VEC3"},{"bufferView":2,"componentType":5123,"count":6,"type":"SCALAR"}],
"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":48},{"buffer":0,"byteOffset":48,"byteLength":48},{"buffer":0,"byteOffset":96,"byteLength":12}],
"buffers":[{"byteLength":108,"uri":"data:application/octet-stream;base64,)")) + FBase64::Encode(Bytes) + TEXT("\"}]}");
}
} // namespace

// A file imported over a mesh that computes its normals, as convert_to_static_mesh once left every mesh: the file's normals
// are the ones drawn, where the engine keeps that mesh's build settings and computes them away. Its Nanite, off there, is on
// as the call asks.
bool FMcpImportNormalsTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
    const FString File = FPaths::ProjectSavedDir() / TEXT("SM_") + Daily->Name + TEXT(".gltf");
    TestTrue(TEXT("the file is written"), FFileHelper::SaveStringToFile(McpLeaningPlate(), *File));
    Daily->Run(TEXT(R"((asset.duplicate :sourcePath "/Engine/BasicShapes/Cube" :destinationPath "/Game/DAILY/SM_DAILY"))"));
    UStaticMesh* There = Daily->Asset<UStaticMesh>(TEXT("SM_"));
    if (Daily->bOff || !TestNotNull(TEXT("a mesh there"), There))
    {
        IFileManager::Get().Delete(*File, false, true, true);
        return Daily->bOff;
    }
    There->GetSourceModel(0).BuildSettings.bRecomputeNormals = true;
    MCP_STATIC_MESH_NANITE_SETTINGS(There).bEnabled = false;
    const TSharedRef<int32> Builds = MakeShared<int32>(0);
    There->OnPostMeshBuild().AddLambda([Builds](UStaticMesh*) { ++*Builds; });
    Daily->Start(TEXT(R"((let made (asset.import :sourcePath "Saved/SM_DAILY.gltf" :destinationPath "/Game/DAILY/SM_DAILY.SM_DAILY" :overwrite true :nanite true))
(return (list made.assetPath)))"), {TEXT("asset.import")});
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, File, Builds, From = FPlatformTime::Seconds()]() -> bool
    {
        if (!Daily->IsDone() && FPlatformTime::Seconds() < From + 90.0)
        {
            return false;
        }
        TestTrue(TEXT("the import answers"), Daily->IsDone());
        TestTrue(TEXT("the asset is where it was"), Daily->Finish().Contains(TEXT("/SM_") + Daily->Name));
        const UStaticMesh* Mesh = Daily->Asset<UStaticMesh>(TEXT("SM_"));
        const FStaticMeshRenderData* Drawn = Mesh ? Mesh->GetRenderData() : nullptr;
        if (TestTrue(TEXT("a mesh with something to draw"), Drawn && Drawn->LODResources.Num() > 0 && Drawn->LODResources[0].GetNumTriangles() == 2))
        {
            const FStaticMeshVertexBuffer& Corners = Drawn->LODResources[0].VertexBuffers.StaticMeshVertexBuffer;
            for (uint32 Corner = 0; Corner < Corners.GetNumVertices(); ++Corner)
            {
                TestEqual(TEXT("each normal leans as in the file"), static_cast<double>(Corners.VertexTangentZ(Corner).Z), 0.707, 0.03);
            }
            TestFalse(TEXT("the mesh computes none from now on"), Mesh->GetSourceModel(0).BuildSettings.bRecomputeNormals);
            TestTrue(TEXT("it has the Nanite the call asked for"), MCP_STATIC_MESH_NANITE_ENABLED(Mesh));
            AddInfo(FString::Printf(TEXT("built %d time(s)"), *Builds));
        }
        IFileManager::Get().Delete(*File, false, true, true);
        return true;
    }));
    return true;
}
#endif
