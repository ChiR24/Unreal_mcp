// Copyright (c) 2025 EngineWire Contributors
//
// Every play test kept under Tests/EngineWire/PlayTests as an Unreal Automation test, EngineWire.Generated.<id>: the
// session frontend lists them, and -ExecCmds="Automation RunTests EngineWire.Generated" runs them in a build pass. Each
// opens its level when another is open (as the engine's own map tests do), runs through McpPlayTests::Run, and reports
// every assertion that did not hold as an error with the game time it failed at and what was found.

#include "Domains/Play/Tests/McpPlayTests.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Tests/AutomationEditorCommon.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace
{
struct FMcpGeneratedRunState
{
    bool bStarted = false;
    bool bDone = false;
    TArray<McpPlayTests::FResult> Results;
};

class FMcpRunGeneratedPlayTest : public IAutomationLatentCommand
{
public:
    FMcpRunGeneratedPlayTest(FAutomationTestBase* InTest, const McpPlayTests::FSpec& InSpec)
        : Test(InTest), Spec(InSpec), State(MakeShared<FMcpGeneratedRunState>())
    {
    }

    virtual bool Update() override
    {
        if (!State->bStarted)
        {
            State->bStarted = true;
            if (McpPlayTests::OpenLevel() != Spec.Level)
            {
                if (!FPackageName::DoesPackageExist(Spec.Level))
                {
                    Test->AddError(FString::Printf(TEXT("Its level %s is not saved anywhere it can be opened from."), *Spec.Level));
                    return true;
                }
                FAutomationEditorCommonUtils::LoadMap(Spec.Level);
            }
            TSharedRef<FMcpGeneratedRunState> Shared = State;
            FString Error;
            if (!McpPlayTests::Run({Spec}, [Shared](const TArray<McpPlayTests::FResult>& Results) {
                    Shared->Results = Results;
                    Shared->bDone = true;
                }, Error))
            {
                Test->AddError(Error);
                return true;
            }
            return false;
        }
        if (!State->bDone)
        {
            return false;
        }
        for (const McpPlayTests::FResult& Result : State->Results)
        {
            for (const McpPlayTests::FRow& Row : Result.Rows)
            {
                if (Row.Verdict == TEXT("failed"))
                {
                    Test->AddError(FString::Printf(TEXT("'%s' did not hold in the running game at %.2f s: %s"), *Row.Assertion, Row.FailedAtSeconds, *Row.Actual));
                }
                else if (Row.Verdict == TEXT("unknown"))
                {
                    Test->AddError(FString::Printf(TEXT("'%s' could not be judged in the running game: %s"), *Row.Assertion, *Row.Actual));
                }
            }
            for (const FString& ScriptError : Result.ScriptErrors)
            {
                Test->AddError(FString::Printf(TEXT("Blueprint runtime error during Play: %s"), *ScriptError));
            }
            if (Result.Verdict != TEXT("pass") && Result.Verdict != TEXT("fail") && Result.Verdict != TEXT("inconclusive"))
            {
                Test->AddError(Result.Message);
            }
            else if (Result.Verdict == TEXT("pass"))
            {
                Test->AddInfo(Result.Message);
            }
        }
        return true;
    }

private:
    FAutomationTestBase* Test;
    McpPlayTests::FSpec Spec;
    TSharedRef<FMcpGeneratedRunState> State;
};
} // namespace

// What the engine logs while the game runs (an audio device a cloud machine lacks, a level without a nav mesh) is not
// what a play test states: it fails on its own assertions and on Blueprint runtime errors, which it reports itself.
class FMcpGeneratedPlayTestBase : public FAutomationTestBase
{
public:
    FMcpGeneratedPlayTestBase(const FString& InName, const bool bInComplexTask) : FAutomationTestBase(InName, bInComplexTask)
    {
    }
    virtual bool SuppressLogErrors() override
    {
        return true;
    }
    virtual bool SuppressLogWarnings() override
    {
        return true;
    }
};

IMPLEMENT_CUSTOM_COMPLEX_AUTOMATION_TEST(FMcpGeneratedPlayTests, FMcpGeneratedPlayTestBase, "EngineWire.Generated",
                                         EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

void FMcpGeneratedPlayTests::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
    TArray<McpPlayTests::FUnloadable> Unloadable;
    for (const McpPlayTests::FSpec& Spec : McpPlayTests::LoadAll(Unloadable))
    {
        // The id names the test; the level and the first assertion say what it is about (no '.', which nests names).
        const FString About = (FPackageName::GetShortName(Spec.Level) + TEXT(" ") + (Spec.Expect.Num() > 0 ? Spec.Expect[0] : Spec.Invariants[0]))
                                  .Replace(TEXT("."), TEXT("_"));
        OutBeautifiedNames.Add(Spec.Id + TEXT(" ") + About.Left(80));
        OutTestCommands.Add(Spec.Id);
    }
    // A test whose file no longer loads stays listed, and RunTest fails it with the load error: a regression test
    // that went missing must not read as a pass.
    for (const McpPlayTests::FUnloadable& Each : Unloadable)
    {
        OutBeautifiedNames.Add(Each.Id + TEXT(" does not load"));
        OutTestCommands.Add(Each.Id);
    }
}

bool FMcpGeneratedPlayTests::RunTest(const FString& Parameters)
{
    McpPlayTests::FSpec Spec;
    FString Error;
    if (!McpPlayTests::Load(Parameters, Spec, Error))
    {
        AddError(Error);
        return false;
    }
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        AddError(TEXT("Play is running: a generated play test starts Play itself."));
        return false;
    }
    ADD_LATENT_AUTOMATION_COMMAND(FMcpRunGeneratedPlayTest(this, Spec));
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
