// save_recipe's tests (see McpRecipes.h): each runs the script as run_recipe would, its expect judged on the editor it
// left and the run taken back whatever the outcome; the recipe is stored only when every test passed.
#include "Domains/Scripts/McpRecipeParts.h"

#include "Domains/Scripts/McpScript.h"
#include "EngineWireSubsystem.h"
#include "Domains/Scripts/McpRecipes.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/Solvers/Pratt/McpPratt.h"
#include "Misc/DateTime.h"
#include "Misc/EngineVersion.h"
#include "Misc/Paths.h"

namespace McpRecipes
{
namespace RecipeParts
{
constexpr int32 MaxTests = 8;
constexpr int32 MaxTestExpects = 16;


// The (expect ...) forms in a script, at any depth: a test whose own expect is empty is still a test when they judge it.
int32 CountExpects(const TArray<McpGraphCode::FSExpr>& Forms)
{
    int32 Count = 0;
    for (const McpGraphCode::FSExpr& Form : Forms)
    {
        Count += McpScript::HeadIs(Form, TEXT("expect")) ? 1 : CountExpects(Form.Items);
    }
    return Count;
}

// tests: 1-8 of {args, expect}. Each gives every parameter a value and states at least one thing that must hold (its own
// expect, or the script's (expect ...) forms), each assertion in execute's expect language.
bool ReadTests(const TSharedPtr<FJsonObject>& Payload, const TArray<FString>& Params, int32 ScriptExpects, TArray<FTest>& Out,
               FString& OutError, FString& OutCode)
{
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    if (!Payload->TryGetArrayField(TEXT("tests"), Rows) || !Rows || Rows->Num() == 0)
    {
        OutCode = TEXT("RECIPE_UNTESTED");
        OutError = TEXT("A recipe is kept only after it passes a test: tests lists 1-8 runs, each {args, expect}, args a value for every parameter and expect what holds after the run (execute's expect language, e.g. \"Crate_1.location.z >= 50\"). Each runs the script, is judged, and is undone; nothing is saved unless every one passes.");
        return false;
    }
    if (Rows->Num() > MaxTests)
    {
        OutCode = TEXT("INVALID_ARGUMENT");
        OutError = FString::Printf(TEXT("tests holds at most %d runs."), MaxTests);
        return false;
    }
    for (int32 Index = 0; Index < Rows->Num(); ++Index)
    {
        const TSharedPtr<FJsonObject> Row = (*Rows)[Index].IsValid() ? (*Rows)[Index]->AsObject() : nullptr;
        FTest Test;
        const TSharedPtr<FJsonObject>* Args = nullptr;
        if (Row.IsValid() && Row->TryGetObjectField(TEXT("args"), Args) && Args)
        {
            Test.Args = *Args;
        }
        TArray<FString> Missing;
        for (const FString& Param : Params)
        {
            if (!Test.Args.IsValid() || !Test.Args->HasField(Param))
            {
                Missing.Add(Param);
            }
        }
        if (Missing.Num() > 0)
        {
            OutCode = TEXT("RECIPE_ARGS");
            OutError = FString::Printf(TEXT("tests[%d].args lacks %s."), Index, *FString::Join(Missing, TEXT(", ")));
            return false;
        }
        Test.Expect = Row.IsValid() ? McpHandlerUtils::GetStringArrayField(Row, TEXT("expect")) : TArray<FString>();
        if (Test.Expect.Num() > MaxTestExpects)
        {
            OutCode = TEXT("INVALID_ARGUMENT");
            OutError = FString::Printf(TEXT("tests[%d].expect holds at most %d assertions."), Index, MaxTestExpects);
            return false;
        }
        for (const FString& Assertion : Test.Expect)
        {
            TSharedPtr<McpPratt::FNode> Root;
            FString Why;
            if (!McpPratt::Parse(Assertion, Root, Why))
            {
                OutCode = TEXT("RECIPE_TEST_INVALID");
                OutError = FString::Printf(TEXT("tests[%d].expect '%s': %s"), Index, *Assertion, *Why);
                return false;
            }
        }
        if (Test.Expect.Num() == 0 && ScriptExpects == 0)
        {
            OutCode = TEXT("RECIPE_UNTESTED");
            OutError = FString::Printf(TEXT("tests[%d] states nothing that must hold: give it expect, or put (expect ...) in the script. A run that only ends without an error proves nothing about what it made."), Index);
            return false;
        }
        Out.Add(MoveTemp(Test));
    }
    return true;
}



// The reply once every test ran or one failed: kept and verified, or refused with what failed and what to change.
void EndTrials(const TSharedRef<FSaveTrials>& Trials, const bool bPassed, const FString& Failure)
{
    UEngineWireSubsystem& Bridge = Trials->Bridge;
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("name"), Trials->Name);
    Result->SetArrayField(TEXT("tests"), Trials->Rows);
    Result->SetBoolField(TEXT("restored"), Trials->bAllRestored);
    const FString Restored = Trials->bAllRestored ? TEXT(" Every test run was undone.")
                           : TEXT(" A test run could not all be undone: tests[].rollback and assetsLeft say what stays.");
    if (!bPassed || !Trials->bAllRestored)
    {
        Bridge.SendAutomationResponse(Trials->Socket, Trials->RequestId, false,
            Failure + TEXT(" Nothing was saved.") + Restored, Result, TEXT("RECIPE_TEST_FAILED"));
        return;
    }
    // Taken while the tests ran, or not overwritable now: checked again, as the tests took time.
    if (FPaths::FileExists(PathOf(Trials->Name)) && !Trials->bOverwrite)
    {
        Bridge.SendAutomationResponse(Trials->Socket, Trials->RequestId, false,
            FString::Printf(TEXT("A recipe named %s was saved while the tests ran: pass overwrite true to replace it."), *Trials->Name) + Restored,
            Result, TEXT("RECIPE_EXISTS"));
        return;
    }
    TSharedPtr<FJsonObject> Verified = MakeShared<FJsonObject>();
    Verified->SetStringField(TEXT("engine"), FEngineVersion::Current().ToString(EVersionComponent::Patch));
    Verified->SetStringField(TEXT("at"), FDateTime::UtcNow().ToIso8601());
    Verified->SetNumberField(TEXT("tests"), Trials->Tests.Num());
    Trials->Recipe->SetObjectField(TEXT("verified"), Verified);
    // The tests are kept with the recipe: what it was proved against, and what a later change to it is checked by.
    TArray<TSharedPtr<FJsonValue>> Kept;
    for (const FTest& Test : Trials->Tests)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetObjectField(TEXT("args"), Test.Args.IsValid() ? Test.Args : MakeShared<FJsonObject>());
        Row->SetArrayField(TEXT("expect"), McpHandlerUtils::ToJsonStringArray(Test.Expect));
        Kept.Add(MakeShared<FJsonValueObject>(Row));
    }
    Trials->Recipe->SetArrayField(TEXT("tests"), Kept);
    if (!Store(Trials->Name, Trials->Recipe))
    {
        Bridge.SendAutomationResponse(Trials->Socket, Trials->RequestId, false,
            FString::Printf(TEXT("The recipe passed its tests but could not be written to %s."), *PathOf(Trials->Name)), Result, TEXT("RECIPE_WRITE_FAILED"));
        return;
    }
    Result->SetStringField(TEXT("path"), FPaths::ConvertRelativePathToFull(PathOf(Trials->Name)));
    Result->SetObjectField(TEXT("verified"), Verified);
    Bridge.SendAutomationResponse(Trials->Socket, Trials->RequestId, true, FString::Printf(
        TEXT("Recipe %s passed %d test(s) and is saved; run_recipe runs it."), *Trials->Name, Trials->Tests.Num()) + Restored, Result);
}

// Loaded again once the run ended: a save over the recipe or its removal in between was undone by storing the object
// loaded before the run, the older text under a verified stamp or a removed recipe back.
TFunction<void(bool)> StampWhenRun(const FString& Name, const FString& RanScript)
{
    if (McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
    {
        return [](bool) {};
    }
    return [Name, RanScript](const bool bRan)
    {
        const TSharedPtr<FJsonObject> Current = bRan ? Load(Name) : nullptr;
        if (Current.IsValid() && GetJsonStringField(Current, TEXT("script")).Equals(RanScript, ESearchCase::CaseSensitive))
        {
            TSharedPtr<FJsonObject> Verified = MakeShared<FJsonObject>();
            Verified->SetStringField(TEXT("engine"), FEngineVersion::Current().ToString(EVersionComponent::Patch));
            Verified->SetStringField(TEXT("at"), FDateTime::UtcNow().ToIso8601());
            Current->SetObjectField(TEXT("verified"), Verified);
            Store(Name, Current);
        }
    };
}

void NextTrial(const TSharedRef<FSaveTrials>& Trials)
{
    if (Trials->At >= Trials->Tests.Num())
    {
        EndTrials(Trials, true, FString());
        return;
    }
    const int32 Index = Trials->At++;
    const FTest& Test = Trials->Tests[Index];
    TSharedPtr<FJsonObject> Run = MakeShared<FJsonObject>();
    Run->SetStringField(TEXT("subAction"), TEXT("save_recipe"));
    Run->SetStringField(TEXT("script"), Bound(McpHandlerUtils::GetStringArrayField(Trials->Recipe, TEXT("paramNames")), Test.Args) +
                                            GetJsonStringField(Trials->Recipe, TEXT("script")));
    Run->SetArrayField(TEXT("destructive"), McpHandlerUtils::ToJsonStringArray(Trials->Destructive));
    const TSharedPtr<McpScript::FTrial> Trial = MakeShared<McpScript::FTrial>();
    Trial->Expect = Test.Expect;
    Trial->OnEnd = [Trials, Index](const McpScript::FTrialOutcome& Outcome)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetNumberField(TEXT("test"), Index);
        Row->SetBoolField(TEXT("passed"), Outcome.CanAdvance());
        Row->SetArrayField(TEXT("steps"), McpHandlerUtils::ToJsonStringArray(Outcome.Steps));
        Row->SetArrayField(TEXT("verdicts"), Outcome.Verdicts);
        if (!Outcome.bRan)
        {
            Row->SetStringField(TEXT("error"), Outcome.Error);
            Row->SetStringField(TEXT("errorCode"), Outcome.ErrorCode);
        }
        Row->SetBoolField(TEXT("restored"), Outcome.bRestored);
        Row->SetStringField(TEXT("rollback"), Outcome.Rollback);
        if (Outcome.AssetsLeft.Num() > 0)
        {
            Row->SetArrayField(TEXT("assetsLeft"), McpHandlerUtils::ToJsonStringArray(Outcome.AssetsLeft));
        }
        Trials->Rows.Add(MakeShared<FJsonValueObject>(Row));
        Trials->bAllRestored &= Outcome.bRestored;
        if (!Outcome.bRestored) {
            EndTrials(Trials, false, TEXT("Trial restoration incomplete. No further trials ran."));
            return;
        }
        if (Outcome.CanAdvance())
        {
            NextTrial(Trials);
            return;
        }
        // What to change: the step or expectation that stopped the run, or each assertion that did not hold with what
        // was found (its nextCall, when the verdict knows the fix, is in tests[].verdicts).
        FString Failure;
        if (!Outcome.bRan)
        {
            Failure = FString::Printf(TEXT("Test %d did not run to its end: %s (%s)."), Index, *Outcome.Error, *Outcome.ErrorCode);
        }
        else
        {
            TArray<FString> Failed;
            for (const TSharedPtr<FJsonValue>& Verdict : Outcome.Verdicts)
            {
                const TSharedPtr<FJsonObject> V = Verdict->AsObject();
                if (GetJsonStringField(V, TEXT("verdict")) != TEXT("ok"))
                {
                    Failed.Add(FString::Printf(TEXT("'%s' is %s (%s)"), *GetJsonStringField(V, TEXT("assertion")),
                                               *GetJsonStringField(V, TEXT("verdict")), *GetJsonStringField(V, TEXT("actual"))));
                }
            }
            Failure = Failed.IsEmpty() ? TEXT("The trial did not execute an assertion.") : FString::Printf(TEXT("Test %d ran, but %s."), Index, *FString::Join(Failed, TEXT("; ")));
        }
        EndTrials(Trials, false, Failure);
    };
    McpScript::HandleRunScript(Trials->Bridge, Trials->RequestId, Run, Trials->Socket, nullptr, Trial);
}
} // namespace RecipeParts
} // namespace McpRecipes

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Editor.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveTrialEvidence, "EngineWire.Preservation.TrialEvidence", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveTrialEvidence::RunTest(const FString&)
{
    using namespace McpScript;
    auto* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    if (!TestNotNull(TEXT("subsystem"), Bridge)) return false;
    FRunLimits Limits;
    Limits.DeadlineSeconds = FPlatformTime::Seconds() + 5;
    const TSet<FString> None;
    FMcpCapabilityPrincipal Principal;
    for (const bool bRun : {false, true}) {
        TArray<McpGraphCode::FSExpr> Forms;
        FString Why;
        FRunner Runner(*Bridge, TEXT("preserve-trial"), nullptr, Principal, None, Limits);
        if (!TestTrue(TEXT("parse"), McpGraphCode::ParseSExpr(bRun ? TEXT("(if true (expect true))") : TEXT("(if false (expect true))"), Forms, Why))) return false;
        TestTrue(TEXT("script runs"), Runner.Run(Forms));
        TestEqual(TEXT("only executed assertions count"), Runner.AssertionsRun, bRun ? 1 : 0);
    }
    FTrialOutcome Trial;
    Trial.bRan = Trial.bPassed = true;
    TestFalse(TEXT("restoration failure stops the trials"), Trial.CanAdvance());
    Trial.bRestored = true;
    TestTrue(TEXT("clean run may advance"), Trial.CanAdvance());
    return true;
}
#endif
