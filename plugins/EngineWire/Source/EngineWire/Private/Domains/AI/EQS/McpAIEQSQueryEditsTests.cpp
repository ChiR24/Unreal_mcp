#include "Domains/AI/McpAIContext.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Editor.h"
#include "EnvironmentQuery/EnvQuery.h"
#include "EnvironmentQuery/EnvQueryOption.h"
#include "EnvironmentQuery/EnvQueryTest.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpEQSEmptyOptionTest, "EngineWire.AI.EQS.EmptyOption",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Known answers: a test added to a query with no option, or whose first option is empty (a damaged asset), goes into the
// first option, made in that place. An option was added behind the empty one, and reading the empty one's tests crashed.
bool FMcpEQSEmptyOptionTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    if (!TestNotNull(TEXT("the subsystem"), Bridge))
    {
        return false;
    }
    for (const int32 Empty : {0, 1})
    {
        UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/EQ_McpEmpty_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
        UEnvQuery* Query = NewObject<UEnvQuery>(Package, TEXT("EQ_McpEmpty"), RF_Public | RF_Standalone | RF_Transactional);
        auto& Options = Query->GetOptionsMutable();
        Options.AddZeroed(Empty);
        const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
        Payload->SetStringField(TEXT("queryPath"), Query->GetPathName());
        Payload->SetStringField(TEXT("testType"), TEXT("Distance"));
        const FMcpCapturedResponse Reply = McpCaptureResponse(TEXT("eqs-empty-option"), [&]() { McpAIHandlers::HandleAddEQSTest(Bridge, TEXT("eqs-empty-option"), Payload, nullptr); }, false);
        TestTrue(FString::Printf(TEXT("%d empty options: the test is added (%s)"), Empty, *Reply.Message), Reply.bSuccess);
        TestTrue(TEXT("into the first option, the only one"), Options.Num() == 1 && Options[0] && Options[0]->Tests.Num() == 1);
        Query->ClearFlags(RF_Public | RF_Standalone);
        Query->MarkAsGarbage();
        Package->SetDirtyFlag(false);
        Package->MarkAsGarbage();
    }
    return true;
}
#endif
