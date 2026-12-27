#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Misc/AutomationTest.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

namespace McpMeshExport
{
bool MendRefraction(TArray<uint8>& File); // McpAssetMeshExport.cpp
bool FinishExport(bool bExported, const FString& Format, const FString& File, FString& Error);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMeshExportMendTest, "EngineWire.AssetWorkflow.ExportRefraction", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The engine's glTF exporter wrote "ior":inf for materials whose refraction it bakes as 0: no reader opened the file.
bool FMcpMeshExportMendTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const auto Mended = [this](const char* Text, bool bBroken)
    {
        TArray<uint8> File(reinterpret_cast<const uint8*>(Text), FCStringAnsi::Strlen(Text));
        TestEqual(TEXT("told whether one was there"), McpMeshExport::MendRefraction(File), bBroken);
        File.Add(0);
        return FString(ANSI_TO_TCHAR(reinterpret_cast<const char*>(File.GetData())));
    };
    TestEqual(TEXT("each is a number after it, and as long"), Mended(R"([{"ior":inf}},{"name":"inf"},{"ior":inf}])", true), FString(TEXT(R"([{"ior":1.5}},{"name":"inf"},{"ior":1.5}])")));
    TestEqual(TEXT("a file without one is left"), Mended(R"({"ior":1.33})", false), FString(TEXT(R"({"ior":1.33})")));
    const FString Path = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Exports") / (FGuid::NewGuid().ToString() + TEXT(".gltf")));
    const FString Broken = TEXT("{\"ior\":inf}");
    FString Error, Text;
    if (!TestTrue(TEXT("write previous export"), McpWriteProjectText(Path, Broken, Error))) return false;
    ON_SCOPE_EXIT { IFileManager::Get().Delete(*Path, false, true); };
    TestFalse(TEXT("a failed export is not repaired"), McpMeshExport::FinishExport(false, TEXT("gltf"), Path, Error));
    TestTrue(TEXT("the previous file is unchanged"), FFileHelper::LoadFileToString(Text, *Path) && Text == Broken);
    TestTrue(TEXT("repair a successful export"), McpMeshExport::FinishExport(true, TEXT("gltf"), Path, Error));
    TestTrue(TEXT("the repair reached disk"), FFileHelper::LoadFileToString(Text, *Path) && Text == TEXT("{\"ior\":1.5}"));
    TestFalse(TEXT("cannot report success without output"), McpMeshExport::FinishExport(true, TEXT("glb"), Path + TEXT(".missing"), Error));
    return true;
}
#endif
