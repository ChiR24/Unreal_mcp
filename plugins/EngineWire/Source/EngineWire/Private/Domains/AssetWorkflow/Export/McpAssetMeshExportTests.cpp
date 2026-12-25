#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Misc/AutomationTest.h"

namespace McpMeshExport
{
bool MendRefraction(TArray<uint8>& File); // McpAssetMeshExport.cpp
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
    return true;
}
#endif
