// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/Import/McpImportNamesPipeline.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_IMPORT_INTO_FOLDER
#include "Domains/Scripts/Tests/McpDailyCalls.h"
#include "Engine/StaticMesh.h"
#include "HAL/FileManager.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "StaticMeshResources.h"
#include "Testing/McpIsolatedTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAssetReimportTest, "EngineWire.AssetWorkflow.Reimport", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// A flat mesh of so many triangles (two at most) as a glTF file; with none, a file that holds nothing to import.
FString McpFlatFile(int32 Triangles)
{
    const float Corners[] = {0, 0, 0, 0, 0, 1, 1, 0, 1, 0, 0, 0, 1, 0, 1, 1, 0, 0};
    const TArray<uint8> Bytes(reinterpret_cast<const uint8*>(Corners), 36 * Triangles);
    const FString Mesh = FString::Printf(TEXT(R"("meshes":[{"name":"Flat","primitives":[{"attributes":{"POSITION":0}}]}],
"accessors":[{"bufferView":0,"componentType":5126,"count":%d,"type":"VEC3","min":[0,0,0],"max":[1,0,1]}],"bufferViews":[{"buffer":0,"byteLength":%d}],
"buffers":[{"byteLength":%d,"uri":"data:application/octet-stream;base64,%s"}],)"), 3 * Triangles, Bytes.Num(), Bytes.Num(), *FBase64::Encode(Bytes));
    return FString(TEXT(R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],)")) + (Triangles ? Mesh + TEXT(R"("nodes":[{"mesh":0,"name":"Flat"}]})") : FString(TEXT(R"("nodes":[{"name":"Flat"}]})")));
}
} // namespace

// A model takes its shape from another file. One that holds nothing for it changes nothing and says so in the engine's words: the
// engine calls such a reimport a success, and the reply named the model as reimported beside an error of the editor.
bool FMcpAssetReimportTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    AddExpectedError(TEXT("nothing to import"), EAutomationExpectedErrorFlags::Contains, 0);
    const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
    const FString Stem = FPaths::ProjectSavedDir() / TEXT("SM_") + Daily->Name + TEXT("_");
    for (int32 Triangles = 0; Triangles <= 2; ++Triangles)
    {
        TestTrue(TEXT("the file is written"), FFileHelper::SaveStringToFile(McpFlatFile(Triangles), *FString::Printf(TEXT("%s%d.gltf"), *Stem, Triangles)));
    }
    Daily->Start(TEXT(R"((asset.import :sourcePath "Saved/SM_DAILY_1.gltf" :destinationPath "/Game/DAILY/SM_DAILY.SM_DAILY")
(let again (asset.reimport :assetPaths (list "/Game/DAILY/SM_DAILY") :sourceFile "Saved/SM_DAILY_2.gltf"))
(return (list again.reimported)))"), {TEXT("asset.reimport")});
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, Stem, From = FPlatformTime::Seconds()]() -> bool
    {
        if (!Daily->IsDone() && FPlatformTime::Seconds() < From + 90.0)
        {
            return false;
        }
        const auto Shape = [&Daily]()
        {
            const UStaticMesh* const Mesh = Daily->bOff ? nullptr : Daily->Asset<UStaticMesh>(TEXT("SM_"));
            return Mesh && Mesh->GetRenderData() && Mesh->GetRenderData()->LODResources.Num() ? Mesh->GetRenderData()->LODResources[0].GetNumTriangles() : 0;
        };
        TestEqual(TEXT("one model is reimported"), Daily->IsDone() ? Daily->Finish() : FString(), FString(Daily->bOff ? TEXT("") : TEXT("1")));
        TestEqual(TEXT("and has the other file's two triangles"), Shape(), Daily->bOff ? 0 : 2);
        Daily->bStops = true;
        const FString Said = Daily->bOff ? FString() : Daily->Run(TEXT(R"((asset.reimport :assetPaths (list "/Game/DAILY/SM_DAILY") :sourceFile "Saved/SM_DAILY_0.gltf"))"), {TEXT("asset.reimport")});
        TestTrue(TEXT("a file with nothing for it is a refusal with the reason: ") + Said, Daily->bOff || (Daily->ErrorCode == TEXT("REIMPORT_FAILED") && Said.Contains(TEXT("nothing to import"))));
        TestEqual(TEXT("which leaves the model as it was"), Shape(), Daily->bOff ? 0 : 2);
        for (int32 Triangles = 0; Triangles <= 2; ++Triangles)
        {
            IFileManager::Get().Delete(*FString::Printf(TEXT("%s%d.gltf"), *Stem, Triangles), false, true, true);
        }
        return true;
    }));
    return true;
}
#endif
