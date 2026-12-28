// McpScriptRefusalTests.cpp — a step's refusal as a script's failed reply words it. A schema refusal names its
// parameter by a JSON pointer, and a failed reply's message is searched for host paths: the pointer left the editor as
// "[path redacted]", so the reply no longer said which parameter was wrong. McpRefusalMessageForReply names it instead.
// And what a script's write of Blueprint code is refused for before the script's first step.

#include "Core/Subsystem/EngineWireSubsystemResponseSanitization.h"
#include "Domains/Scripts/McpScript.h"
#include "MCP/Execute/McpNativeGatewayReceipt.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Blueprint.h"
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpScriptCodeFirstTest, "EngineWire.Scripts.CodeBeforeItsStep",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A function written with an input of no type was refused when the script got to it, and all it had done before was undone.
bool FMcpScriptCodeFirstTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const TCHAR* Sky = TEXT("/Engine/EngineSky/BP_Sky_Sphere");
    if (!TestNotNull(TEXT("the engine's sky is a Blueprint with functions"), LoadObject<UBlueprint>(nullptr, TEXT("/Engine/EngineSky/BP_Sky_Sphere.BP_Sky_Sphere"))))
    {
        return false;
    }
    const auto CodeOf = [Sky](const FString& Before, const TCHAR* Code)
    {
        TArray<McpGraphCode::FSExpr> Forms;
        FString Error, Why;
        const FString Script = Before + FString::Printf(TEXT("(blueprint.write_graph_from_code :blueprintPath \"%s\" :code \"%s\")"), Sky, Code);
        return McpGraphCode::ParseScript(Script, Forms, Error) && McpScript::Check(Forms, TSet<FString>(), Error, Why) ? FString(TEXT("ok")) : Why;
    };
    TestEqual(TEXT("code that ends too early"), CodeOf(FString(), TEXT("(event Go (Development|PrintString 1)")), FString(TEXT("CODE_PARSE_ERROR")));
    TestEqual(TEXT("a statement outside every event"), CodeOf(FString(), TEXT("(Development|PrintString 1)")), FString(TEXT("CODE_INVALID")));
    TestEqual(TEXT("a function it lacks, whose input has no type"), CodeOf(FString(), TEXT("(fn McpNobodys (P))")), FString(TEXT("FUNCTION_NOT_FOUND")));
    TestEqual(TEXT("which one with a type makes"), CodeOf(FString(), TEXT("(fn McpNobodys (P:Float))")), FString(TEXT("ok")));
    TestEqual(TEXT("a function it has needs none"), CodeOf(FString(), TEXT("(fn RefreshMaterial (P))")), FString(TEXT("ok")));
    TestEqual(TEXT("nor one an earlier step names"),
              CodeOf(FString::Printf(TEXT("(blueprint.add_function :blueprintPath \"%s\" :functionName \"McpNobodys\")\n"), Sky), TEXT("(fn McpNobodys (P))")), FString(TEXT("ok")));

    TArray<McpGraphCode::FSExpr> Forms;
    FString Error, Why;
    TestFalse(TEXT("a word that lacks an argument"), McpGraphCode::ParseScript(TEXT("(return (contains \"ab\"))"), Forms, Error) && McpScript::Check(Forms, TSet<FString>(), Error, Why));
    TestEqual(TEXT("is told as it is written, not every word there is"), Error, FString(TEXT("Line 1: (contains ...) was given 1 argument(s); it is written (contains text part).")));

    // Eighteen keys were mapped by (if (== (len i) 3) (map it with a modifier) (map it without)): five came out, each mapped twice,
    // the second time without. As a value the same words pick one.
    const auto After = [&Error](const TCHAR* Statements)
    {
        TArray<McpGraphCode::FSExpr> Script;
        FString Code;
        return McpGraphCode::ParseScript(FString::Printf(TEXT("(let n 1)\n(if (== n 1) %s)"), Statements), Script, Error) && McpScript::Check(Script, TSet<FString>(), Error, Code) ? FString(TEXT("ok")) : Code;
    };
    TestEqual(TEXT("two calls after a condition do not say whether the second is the other choice"), After(TEXT("(manage_level.get_summary) (try (control_actor.list))")), FString(TEXT("SCRIPT_INVALID")));
    TestTrue(TEXT("and are told both ways to say it"), Error.Contains(TEXT("(if cond a (else b))")) && Error.Contains(TEXT("(if cond a b (else))")));
    TestEqual(TEXT("one of them"), After(TEXT("(manage_level.get_summary) (else (control_actor.list))")), FString(TEXT("ok")));
    TestEqual(TEXT("both"), After(TEXT("(manage_level.get_summary) (control_actor.list) (else)")), FString(TEXT("ok")));
    TestEqual(TEXT("a step the next one reads is no choice"), After(TEXT("(let l (control_actor.list)) (expect (> l.count 0))")), FString(TEXT("ok")));
    return true;
}
#endif
