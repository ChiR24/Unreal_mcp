// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Scripts/McpScript.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpScriptListsTest, "EngineWire.Scripts.Joins",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// An operator over more than two operands, a list read at a counted place, and what joining may not outgrow.
bool FMcpScriptListsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpScript;
    UEngineWireSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    if (!TestNotNull(TEXT("subsystem"), Subsystem))
    {
        return false;
    }
    FString Code;
    TSharedPtr<FJsonObject> Held;
    const auto Picks = [&](const FString& Text)
    {
        TArray<McpGraphCode::FSExpr> Script;
        FString Error;
        FRunLimits Limits;
        Limits.DeadlineSeconds = FPlatformTime::Seconds() + 10.0;
        const TSet<FString> None;
        FRunner Runner(*Subsystem, TEXT("script-lists-test"), nullptr, FMcpCapabilityPrincipal(), None, Limits);
        double Picked = -1.0;
        if (McpGraphCode::ParseSExpr(Text, Script, Error) && Runner.Run(Script) && Runner.Returned.IsValid())
        {
            Runner.Returned->TryGetNumber(Picked);
        }
        Code = Runner.ErrorCode;
        Held = PlainValues(Runner.Held);
        return Picked;
    };
    TestEqual(TEXT("operators take more than two; or stops at the first true, and needs all"),
              Picks(TEXT("(return (+ 1 (* 2 2 2) (- 10 1 2) (if (or false (> 2 1) (/ 1 0)) 4 0) (if (and true (> 2 1) false) 100 0)))")), 20.0);
    TestEqual(TEXT("text is joined whole"), Picks(TEXT("(return (if (== (+ \"Crate_\" 3 \"_top\") \"Crate_3_top\") 1 0))")), 1.0);
    TestEqual(TEXT("and lists"), Picks(TEXT("(let xs (+ (list 1) (list 2 3) (list 4)))\n(return xs.3)")), 4.0);
    TestEqual(TEXT("(nth list i) reads by a number made as it runs"), Picks(TEXT("(let xs (list 5 6 7))\n(let i (+ 1 1))\n(return (nth xs i))")), 7.0);
    TestEqual(TEXT("past the end it stops the script"), Picks(TEXT("(return (nth (list 5 6 7) 3))")), -1.0);
    TestEqual(TEXT("saying so"), Code, FString(TEXT("SCRIPT_VALUE")));
    // What is joined is counted first, as a made list is: a thousand items, a long text and a list that holds one, each
    // doubled sixteen times, are past what a value may hold.
    const FString Long = TEXT("\"") + FString::ChrN(1000, TEXT('x')) + TEXT("\"");
    for (const FString& Seed : {FString(TEXT("(range 1000)")), Long, TEXT("(list ") + Long + TEXT(")")})
    {
        FString Doubling = TEXT("(let a0 ") + Seed + TEXT(")\n");
        for (int32 Step = 1; Step <= 16; ++Step)
        {
            Doubling += FString::Printf(TEXT("(let a%d (+ a%d a%d))\n"), Step, Step - 1, Step - 1);
        }
        TestEqual(Seed.Left(12) + TEXT(" doubled past the limit stops the script"), Picks(Doubling + TEXT("(return 1)")), -1.0);
        TestEqual(TEXT("at its size, not the editor"), Code, FString(TEXT("SCRIPT_BUDGET")));
    }
    // A loop that plays the game was cut at its deadline with no word of how far it got.
    Picks(TEXT("(let n 3)\n(for i (range 5)\n  (let at (obj :place (list 1 2 3) :key \"a text\" :hit true))\n  (if (> i 1) (return (/ 1 0))))"));
    TestEqual(TEXT("a run that stops"), Code, FString(TEXT("SCRIPT_TYPE")));
    const TSharedPtr<FJsonObject>* At = nullptr;
    if (TestTrue(TEXT("tells what its names held"), Held.IsValid() && Held->TryGetObjectField(TEXT("at"), At) && At))
    {
        TestEqual(TEXT("the loop's own"), Held->GetNumberField(TEXT("i")), 2.0);
        TestEqual(TEXT("one bound before the loop"), Held->GetNumberField(TEXT("n")), 3.0);
        TestTrue(TEXT("a place and a flag of an object"), (*At)->HasTypedField<EJson::Array>(TEXT("place")) && (*At)->HasTypedField<EJson::Boolean>(TEXT("hit")));
        TestFalse(TEXT("no text: it is masked only as a reply leaves"), (*At)->HasField(TEXT("key")));
    }
    FStep Moved;
    Moved.Line = 3;
    Moved.Capability = TEXT("a.move");
    Moved.bSuccess = true;
    FStep Looked = Moved;
    Looked.Line = 6;
    FStep Failed = Looked;
    Failed.bSuccess = false;
    Failed.ErrorCode = TEXT("NOT_FOUND");
    Failed.Message = TEXT("gone");
    TestEqual(TEXT("a loop of two calls is two rows, and its failure one"), FString::Join(StepRows({Moved, Looked, Moved, Looked, Moved, Failed}), TEXT("; ")),
              FString(TEXT("line 3 a.move ok x3; line 6 a.move ok x2; line 6 a.move NOT_FOUND: gone")));
    return true;
}
#endif
