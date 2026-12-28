// (include "file") in a script: the file's statements run in its place, with the names bound around it, and an error names the file.

#include "Domains/Scripts/McpScript.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpScriptFilesTest, "EngineWire.Scripts.Files",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpScriptFilesTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpScript;
    UEngineWireSubsystem* const Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    if (!TestNotNull(TEXT("subsystem"), Subsystem))
    {
        return false;
    }
    const FString Name = TEXT("McpInclude_") + FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8);
    const FString Folder = FPaths::ProjectSavedDir() / TEXT("Imports") / Name;
    ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Folder, false, true); };
    const auto Holds = [&](const TCHAR* File, const FString& Text) { TestTrue(TEXT("a file is written"), FFileHelper::SaveStringToFile(Text, *(Folder / File))); };
    Holds(TEXT("twice.txt"), TEXT("(let b (* a 2))\n(let c (+ b 1))"));
    Holds(TEXT("both.txt"), TEXT("(include \"Saved/Imports/") + Name + TEXT("/twice.txt\")\n(let d (+ b c))"));
    Holds(TEXT("own.txt"), TEXT("(include \"Saved/Imports/") + Name + TEXT("/own.txt\")"));
    Holds(TEXT("open.txt"), TEXT("(let b 1)\n(let c (* b 2)"));
    Holds(TEXT("wrong.txt"), TEXT("(let b 1)\n(let c (len b))"));
    FString Error, Code;
    const auto Picks = [&](const FString& Text)
    {
        TArray<McpGraphCode::FSExpr> Script;
        double Picked = -1.0;
        FRunLimits Limits;
        Limits.DeadlineSeconds = FPlatformTime::Seconds() + 10.0;
        const TSet<FString> None;
        Error.Reset();
        Code.Reset();
        if (!McpGraphCode::ParseScript(Text.Replace(TEXT("HERE"), *(TEXT("Saved/Imports/") + Name)), Script, Error) || !SpliceFiles(Script, Error, Code) || !Check(Script, None, Error, Code))
        {
            return Picked;
        }
        FRunner Runner(*Subsystem, TEXT("script-files-test"), nullptr, FMcpCapabilityPrincipal(), None, Limits);
        if (Runner.Run(Script) && Runner.Returned.IsValid())
        {
            Runner.Returned->TryGetNumber(Picked);
        }
        Error = Runner.Error;
        Code = Runner.ErrorCode;
        return Picked;
    };
    TestEqual(TEXT("a file reads the names before it and binds its own for what follows"), Picks(TEXT("(let a 5)\n(include \"HERE/twice.txt\")\n(return (+ a b c))")), 26.0);
    TestEqual(TEXT("in a loop for each item"), Picks(TEXT("(let xs (map a (list 1 2) (include \"HERE/twice.txt\") c))\n(return (+ (* 10 xs.0) xs.1))")), 35.0);
    TestEqual(TEXT("and one may include another"), Picks(TEXT("(let a 1)\n(include \"HERE/both.txt\")\n(return d)")), 5.0);
    Holds(TEXT("gives.txt"), TEXT("(let b (+ a 1))\n(return (* b 10))"));
    TestEqual(TEXT("what a file returns can be bound to a name, and its own names stay its own"), Picks(TEXT("(let a 1)\n(let b 100)\n(let d (include \"HERE/gives.txt\"))\n(return (+ d b))")), 120.0);
    Holds(TEXT("again.txt"), TEXT("(+ d 1)\n(let e (* d 2))\n(return (+ e d))"));
    TestEqual(TEXT("it may read what the name held before"), Picks(TEXT("(let d 3)\n(let d (include \"HERE/again.txt\"))\n(return d)")), 9.0);
    TestEqual(TEXT("in a loop too"), Picks(TEXT("(let xs (map a (list 1 2) (let d (include \"HERE/gives.txt\")) d))\n(return (+ xs.0 xs.1))")), 50.0);
    TestTrue(TEXT("so none of them is there afterwards: ") + Error, Picks(TEXT("(let a 1)\n(let d (include \"HERE/gives.txt\"))\n(return b)")) == -1.0 && Code == TEXT("SCRIPT_UNBOUND_NAME"));
    TestEqual(TEXT("or returned"), Picks(TEXT("(let a 1)\n(return (include \"HERE/gives.txt\"))")), 20.0);
    TestTrue(TEXT("one that returns nothing says so: ") + Error, Picks(TEXT("(let a 1)\n(let d (include \"HERE/twice.txt\"))\n(return d)")) == -1.0 && Error.Contains(TEXT("gives no value")));
    {
        FMcpCapabilityPrincipal Caller;
        Caller.Scopes = {EMcpCapabilityScope::Destructive};
        const McpCapabilityPrincipal::FActiveRequestScope Scope(&Caller);
        TestEqual(TEXT("no include needs no extra scope"), Picks(TEXT("(return 2)")), 2.0);
        Picks(TEXT("(include \"HERE/none.txt\")"));
        TestEqual(TEXT("Read is required before even resolving a file"), Code, FString(TEXT("SCOPE_NOT_GRANTED")));
        Caller.Scopes.Add(EMcpCapabilityScope::Read);
        TestEqual(TEXT("Read permits inclusion"), Picks(TEXT("(let a 1) (include \"HERE/both.txt\") (return d)")), 5.0);
    }
    Holds(TEXT("over.txt"), FString::ChrN(1000001, ' '));
    Picks(TEXT("(include \"HERE/over.txt\") (return 1)"));
    TestEqual(TEXT("decoded length is bounded too"), Code, FString(TEXT("SCRIPT_INVALID")));
    TestTrue(TEXT("not itself: ") + Error, Picks(TEXT("(include \"HERE/own.txt\")\n(return 1)")) == -1.0 && Code == TEXT("SCRIPT_INVALID") && Error.Contains(TEXT("5 files deep")));
    TestTrue(TEXT("one that is not there is refused"), Picks(TEXT("(include \"HERE/none.txt\")\n(return 1)")) == -1.0 && Code == TEXT("FILE_NOT_FOUND"));
    TestTrue(TEXT("so is one outside the folders a script reads"), Picks(TEXT("(include \"Config/DefaultEngine.ini\")\n(return 1)")) == -1.0 && Code == TEXT("PATH_OUTSIDE_OUTPUT_ROOTS"));
    Picks(TEXT("(let a 1)\n(include \"HERE/open.txt\")\n(return a)"));
    TestTrue(TEXT("one that does not close its brackets is named: ") + Error, Code == TEXT("SCRIPT_PARSE_ERROR") && Error.StartsWith(TEXT("Line 2: open.txt: ")));
    Picks(TEXT("(let a 1)\n(include \"HERE/wrong.txt\")\n(return a)"));
    TestTrue(TEXT("and a line of one that stops the script says which: ") + Error, Code == TEXT("SCRIPT_TYPE") && Error.StartsWith(TEXT("Line 2 of wrong.txt: ")));
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
