// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Scripts/McpScript.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpScriptFormsTest, "EngineWire.Scripts.Forms", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Forms with one possible reading, as models write them: a step before the first value of an (if cond a b), and an item read straight
// off a value in brackets. Two scripts in three days were refused for each. What can be read two ways is still refused.
bool FMcpScriptFormsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UEngineWireSubsystem* const Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    if (!TestNotNull(TEXT("subsystem"), Subsystem))
    {
        return false;
    }
    // What (return Text) gives, or the code it is refused with before it runs.
    const auto Gives = [Subsystem](const TCHAR* Text) -> FString
    {
        TArray<McpGraphCode::FSExpr> Script;
        FString Error, Code;
        if (!McpGraphCode::ParseScript(FString::Printf(TEXT("(let c true)\n(let n false)\n(let rows (list (list 1 2 3) (list 4 5 6)))\n(return %s)"), Text), Script, Error) ||
            !McpScript::Check(Script, TSet<FString>(), Error, Code))
        {
            return Code.IsEmpty() ? FString(TEXT("PARSE")) : Code;
        }
        McpScript::FRunLimits Limits;
        Limits.DeadlineSeconds = FPlatformTime::Seconds() + 5.0;
        McpScript::FRunner Runner(*Subsystem, TEXT("script-forms"), nullptr, FMcpCapabilityPrincipal(), TSet<FString>(), Limits);
        double Number = 0.0;
        return Runner.Run(Script) && Runner.Returned.IsValid() && Runner.Returned->TryGetNumber(Number) ? FString::SanitizeFloat(Number, 0) : Runner.ErrorCode;
    };
    TestEqual(TEXT("a let before the first value is its step"), Gives(TEXT("(if c (let g (nth rows 1)) (len g) 9)")), FString(TEXT("3")));
    TestEqual(TEXT("and is none of the second's"), Gives(TEXT("(if n (let g (nth rows 7)) (len g) 9)")), FString(TEXT("9")));
    TestEqual(TEXT("one before the second is that one's"), Gives(TEXT("(if n (len rows) (let g (nth rows 0)) (+ g.1 g.2))")), FString(TEXT("5")));
    TestEqual(TEXT("each side its own"), Gives(TEXT("(if n (let g 1) (+ g 1) (let h 5) (+ h 1))")), FString(TEXT("6")));
    TestEqual(TEXT("two values alone stay what they were"), Gives(TEXT("(if c (let g 4) 9)")), FString(TEXT("4")));
    TestEqual(TEXT("two lets and one value do not say which side it is"), Gives(TEXT("(if c (let g 1) (let h 2) 3)")), FString(TEXT("SCRIPT_INVALID")));
    TestEqual(TEXT("nor do two calls and a value"), Gives(TEXT("(if c (len rows) (len rows) 0)")), FString(TEXT("SCRIPT_INVALID")));
    TestEqual(TEXT("one let and one value lack the other"), Gives(TEXT("(if c (let g 1))")), FString(TEXT("SCRIPT_INVALID")));
    TestEqual(TEXT("an item off a value in brackets"), Gives(TEXT("(nth rows 1).2")), FString(TEXT("6")));
    TestEqual(TEXT("compared as a name's is"), Gives(TEXT("(if (== (nth rows 1).0 rows.1.0) 1 0)")), FString(TEXT("1")));
    return TestEqual(TEXT("a number after a blank is a number"), Gives(TEXT("(if (> (len rows) .5) 1 0)")), FString(TEXT("1")));
}
#endif // WITH_DEV_AUTOMATION_TESTS
