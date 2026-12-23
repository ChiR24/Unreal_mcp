// Copyright (c) 2025 EngineWire Contributors
//
// What a material costs is in its stats: the shader instructions, or why there are none to count.

#include "Core/Requests/McpResponseCaptureRegistry.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAssetMatStatsTest, "EngineWire.AssetWorkflow.MaterialStats",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpAssetMatStatsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetStringField(TEXT("subAction"), TEXT("get_material_stats"));
    Payload->SetStringField(TEXT("assetPath"), TEXT("/Engine/EngineMaterials/WorldGridMaterial"));
    const FString Id = TEXT("material-stats-test");
    const FMcpCapturedResponse Reply = McpCaptureResponse(Id, [&] { GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, TEXT("manage_asset"), Payload, nullptr); }, false);
    const TSharedPtr<FJsonObject>* Details = nullptr;
    if (!TestTrue(*FString::Printf(TEXT("the stats read (%s)"), *Reply.Message), Reply.bSuccess && Reply.Result.IsValid() && Reply.Result->TryGetObjectField(TEXT("details"), Details)))
    {
        return false;
    }
    double Pixel = 0.0;
    const bool bCounted = (*Details)->TryGetNumberField(TEXT("pixelShaderInstructions"), Pixel) && Pixel > 0.0;
    TestTrue(TEXT("either the instructions or why they are not counted, never both"), bCounted != (*Details)->HasField(TEXT("instructionsNotCounted")));
    TestTrue(TEXT("an editor that renders counts them"), bCounted || !FApp::CanEverRender());
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
