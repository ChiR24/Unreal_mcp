// (wait seconds) in a script: the run stops there for the frames those seconds take, once, and goes on.

#include "Domains/Scripts/McpScript.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpScriptWaitTest, "EngineWire.Scripts.Wait",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpScriptWaitTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpScript;
    UEngineWireSubsystem* const Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    if (!TestNotNull(TEXT("subsystem"), Subsystem) || GEditor->PlayWorld) // a running game's own frames would be counted
    {
        return Subsystem != nullptr;
    }
    const double DeltaWas = FApp::GetDeltaTime();
    FApp::SetDeltaTime(0.125);
    ON_SCOPE_EXIT { FApp::SetDeltaTime(DeltaWas); };
    const TSet<FString> None;
    FRunLimits Limits;
    Limits.DeadlineSeconds = FPlatformTime::Seconds() + 10.0;
    TArray<McpGraphCode::FSExpr> Script;
    FString Error, Refused, Frames;
    const auto Checked = [&](const TCHAR* Text)
    {
        Script.Reset();
        return McpGraphCode::ParseScript(Text, Script, Error) && Check(Script, None, Error, Refused);
    };
    TestFalse(TEXT("(wait) names no time"), Checked(TEXT("(wait)")));
    TestFalse(TEXT("and gives no value"), Checked(TEXT("(let n (wait 1))")));

    TestTrue(TEXT("a wait in a map's turn is a step before its value"), Checked(TEXT("(let n (map a (list 1 2) (wait (* a 0.25)) a))\n(return (+ n.0 n.1))")));
    FRunner Runner(*Subsystem, TEXT("script-wait-test"), nullptr, FMcpCapabilityPrincipal(), None, Limits);
    while (!Runner.Run(Script) && Runner.bWaitingFrame && Runner.ErrorCode.IsEmpty() && Frames.Len() < 20)
    {
        int32 Taken = 1;
        while (!Runner.FrameCame() && Taken < 100) ++Taken;
        Frames += FString::Printf(TEXT("%d "), Taken);
        Runner.ResumeFrame(true);
    }
    TestEqual(TEXT("each takes the frames of its seconds, once"), Frames, FString(TEXT("2 4 ")));
    double Sum = 0.0;
    TestTrue(TEXT("and the script comes to its end"), Runner.Returned.IsValid() && Runner.Returned->TryGetNumber(Sum) && Sum == 3.0);

    FRunner Late(*Subsystem, TEXT("script-wait-late-test"), nullptr, FMcpCapabilityPrincipal(), None, Limits);
    TestTrue(TEXT("one longer than the script may take"), Checked(TEXT("(wait 900)")) && !Late.Run(Script) && Late.bWaitingFrame && !Late.ResumeFrame(false));
    TestTrue(TEXT("says so: ") + Late.Error, Late.ErrorCode == TEXT("SCRIPT_DEADLINE") && Late.Error.Contains(TEXT("in this (wait ...)")));
    FRunner Wrong(*Subsystem, TEXT("script-wait-wrong-test"), nullptr, FMcpCapabilityPrincipal(), None, Limits);
    TestTrue(TEXT("and one of no number is refused"), Checked(TEXT("(wait \"soon\")")) && !Wrong.Run(Script) && Wrong.ErrorCode == TEXT("SCRIPT_TYPE"));
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
