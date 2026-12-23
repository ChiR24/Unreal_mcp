// McpScriptRefusalTests.cpp — a step's refusal as a script's failed reply words it. A schema refusal names its
// parameter by a JSON pointer, and a failed reply's message is searched for host paths: the pointer left the editor as
// "[path redacted]", so the reply no longer said which parameter was wrong. McpRefusalMessageForReply names it instead.

#include "Core/Subsystem/EngineWireSubsystemResponseSanitization.h"
#include "MCP/Execute/McpNativeGatewayReceipt.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpScriptRefusalWordingTest, "EngineWire.Scripts.RefusalNamesParameter",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpScriptRefusalWordingTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using EngineWireSubsystemResponse::SanitizeEngineErrorForResponse;
    const auto Refusal = [](const TCHAR* Pointer, const TCHAR* Message)
    {
        const FMcpReceiptContext Context;
        return McpBuildErrorReceipt(TEXT("blueprint.edit_scs"),
                                    McpValidationError(TEXT("INVALID_PARAMETER_VALUE"), Message, Pointer), Context, nullptr);
    };
    const TCHAR* Flat = TEXT("/edit is not an allowed value (received 'sideways'; allowed: modify | reparent) for blueprint.edit_scs.");
    TestTrue(TEXT("the pointer is read as a host path"), SanitizeEngineErrorForResponse(Flat).Contains(TEXT("[path redacted]")));
    const FString Named = McpRefusalMessageForReply(Refusal(TEXT("/edit"), Flat));
    TestTrue(TEXT("the parameter is named"), Named.StartsWith(TEXT("'edit' is not an allowed value")));
    TestEqual(TEXT("and the reply's path search leaves it whole"), SanitizeEngineErrorForResponse(Named), Named);

    const FString Deep = McpRefusalMessageForReply(
        Refusal(TEXT("/operations/0/type"), TEXT("/operations/0/type must be of type string for blueprint.edit_scs.")));
    TestTrue(TEXT("a nested one by its dotted path"), Deep.StartsWith(TEXT("'operations.0.type' must be of type string")));
    TestEqual(TEXT("which is left whole too"), SanitizeEngineErrorForResponse(Deep), Deep);

    const FString Echo = McpRefusalMessageForReply(
        Refusal(TEXT("/mode"), TEXT("/mode is not an allowed value (received 'fast/mode'; allowed: slow) for a.b.")));
    TestTrue(TEXT("a value the refusal echoes keeps its own letters"), Echo.StartsWith(TEXT("'mode' is not an allowed value (received 'fast/mode';")));

    // As the schema check answers: the pointer beside typedError. "[path redacted] must be <= 256" named nothing.
    const TSharedPtr<FJsonObject> Beside = Refusal(TEXT(""), TEXT("/resolution must be <= 256 for a.b."));
    Beside->SetStringField(TEXT("pointer"), TEXT("/resolution"));
    TestTrue(TEXT("a pointer beside the typed error is read too"), McpRefusalMessageForReply(Beside).StartsWith(TEXT("'resolution' must be <= 256")));

    TestEqual(TEXT("the root names no parameter and stays"),
              McpRefusalMessageForReply(Refusal(TEXT("/"), TEXT("/ must be of type object."))), FString(TEXT("/ must be of type object.")));
    TestEqual(TEXT("a refusal with no pointer is its message"),
              McpRefusalMessageForReply(Refusal(TEXT(""), TEXT("Runs only outside Play."))), FString(TEXT("Runs only outside Play.")));
    return true;
}
#endif
