#include "Domains/SystemControl/McpSystemPrivate.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "EngineWireSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Testing/McpIsolatedTest.h"

#include "Editor/UnrealEd/Public/Editor.h"

// run_tests runs automation tests one after another in the editor and answers with each one's result. It used to
// type "automation RunTests" into the console and answer "check the Output Log", so a caller could never tell
// whether anything passed. Each test is driven the way the engine's own automation worker drives it: start it,
// tick its latent and network commands until they are done, then stop it and read what it reported.
namespace McpSystemControlHandlers {
namespace {
constexpr int32 McpMaxTestMessages = 10;

struct FMcpTestRun {
  TArray<FAutomationTestInfo> Tests;
  int32 Matched = 0;
  int32 Index = 0;
  bool bRunning = false;
  bool bAwaitingAssets = false;
  FAutomationTestBase* Current = nullptr; // the running test's registered instance, which keeps its result
  double TestStart = 0.0;
  double Began = 0.0; // before the test's own body ran; TestStart is after it, where its latent commands begin
  double TimeoutSeconds = 60.0;
  int32 Passed = 0, Failed = 0, NotRun = 0;
  TArray<TSharedPtr<FJsonValue>> Rows;
};

// The test's own verdict, by the name this engine version gives it.
bool McpTestSucceeded(FAutomationTestBase& Test) {
#if !MCP_HAS_AUTOMATION_LAST_EXECUTION_SUCCESS
  return Test.GetSuccessState();
#else
  return Test.GetLastExecutionSuccessState();
#endif
}

// The run in progress, held by its ticker alone. Between two of its tests the framework runs none, and a second run let
// in there took turns with it: each left the other's tests as "not run".
TWeakPtr<FMcpTestRun> McpCurrentTestRun;

TSharedPtr<FJsonObject> McpTestRow(const FAutomationTestInfo& Test, bool bPassed, const FString& Note) {
  TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
  Row->SetStringField(TEXT("name"), Test.GetFullTestPath());
  Row->SetBoolField(TEXT("passed"), bPassed);
  if (!Note.IsEmpty()) {
    Row->SetStringField(TEXT("note"), Note);
  }
  return Row;
}

// What the test reported: its errors and warnings (the first few of each, as the log carries them) and their totals.
void McpAddTestEvents(const FAutomationTestExecutionInfo& Info, double Seconds, const TSharedPtr<FJsonObject>& Row) {
  Row->SetNumberField(TEXT("durationSeconds"), McpRoundTo(Seconds, 1000.0));
  TArray<TSharedPtr<FJsonValue>> Errors, Warnings;
  for (const FAutomationExecutionEntry& Entry : Info.GetEntries()) {
    TArray<TSharedPtr<FJsonValue>>* List = Entry.Event.Type == EAutomationEventType::Error     ? &Errors
                                           : Entry.Event.Type == EAutomationEventType::Warning ? &Warnings
                                                                                               : nullptr;
    if (List && List->Num() < McpMaxTestMessages) {
      List->Add(MakeShared<FJsonValueString>(Entry.Event.Message.Left(300)));
    }
  }
  if (Info.GetErrorTotal() > 0) {
    Row->SetNumberField(TEXT("errorCount"), Info.GetErrorTotal());
    Row->SetArrayField(TEXT("errors"), Errors);
  }
  if (Info.GetWarningTotal() > 0) {
    Row->SetNumberField(TEXT("warningCount"), Info.GetWarningTotal());
    Row->SetArrayField(TEXT("warnings"), Warnings);
  }
}

void McpSendTestRun(UEngineWireSubsystem* Self, const FString& RequestId, FSystemControlSocket Socket,
                    const FMcpTestRun& Run) {
  TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
  Result->SetArrayField(TEXT("tests"), Run.Rows);
  Result->SetNumberField(TEXT("matched"), Run.Matched);
  Result->SetNumberField(TEXT("passed"), Run.Passed);
  Result->SetNumberField(TEXT("failed"), Run.Failed);
  if (Run.NotRun > 0) {
    Result->SetNumberField(TEXT("notRun"), Run.NotRun);
  }
  const int32 LeftOut = Run.Matched - Run.Tests.Num();
  Result->SetBoolField(TEXT("allPassed"), Run.Passed > 0 && Run.Passed == Run.Matched);
  FString Message = FString::Printf(TEXT("Ran %d of %d matching test(s): %d passed, %d failed"), Run.Passed + Run.Failed,
                                    Run.Matched, Run.Passed, Run.Failed);
  if (Run.NotRun > 0) {
    Message += FString::Printf(TEXT(", %d not run"), Run.NotRun);
  }
  if (LeftOut > 0) {
    Message += FString::Printf(TEXT(", %d left out by maxTests"), LeftOut);
  }
  // A failed test is a finding, not a failed call: tests[] says which one and why. Answered inside the request's
  // brackets again, as every latent answer is: its principal, change watch and undo ledger.
  Self->RunLatentReply(RequestId, TEXT("system_control run_tests"),
                      [Self, RequestId, Socket, Message, Result]() { Self->SendAutomationResponse(Socket, RequestId, true, Message, Result, FString()); });
}

// One tick of the run: finish the test in progress when its commands are done (or it timed out), else start the
// next one. Answers and returns false once every test has had its turn.
bool McpTickTestRun(UEngineWireSubsystem* Self, const FString& RequestId, FSystemControlSocket Socket,
                    FMcpTestRun& Run) {
  FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
  if (Run.bRunning) {
    const double Seconds = FPlatformTime::Seconds() - Run.TestStart;
    const bool bTimedOut = Seconds > Run.TimeoutSeconds;
    // The editor's own automation worker ticks every frame too, and finishes a test it finds running whenever it
    // expects the next network command (always true for its first one): then the framework is no longer testing,
    // and the result is read off the test instead. ExecuteLatentCommands runs a test's latent commands, which
    // that worker also runs once a frame.
    // ponytail: latent commands can run twice a frame; a test counting frames would see them pass at double speed.
    // Past its time, a test with work still queued is stopped there. One that held the game thread through its whole
    // run (the held-out search test: eight minutes in one call) has already finished when this tick sees it late:
    // nothing is stopped, and its row said "Stopped after 60 s" beside a duration of 472 s and no failed check.
    bool bStopped = false;
    if (GIsAutomationTesting && Framework.GetCurrentTest() == Run.Current) {
      if (!bTimedOut && !(Framework.ExecuteLatentCommands() && Framework.ExecuteNetworkCommands())) {
        return true;
      }
      if (bTimedOut) {
        bStopped = !(Framework.ExecuteLatentCommands() && Framework.ExecuteNetworkCommands());
        Framework.DequeueAllCommands();
      } else {
        Framework.ExecuteLatentCommands(); // what the last network command queued, as the worker does
      }
      FAutomationTestExecutionInfo Stopped;
      Framework.StopTest(Stopped);
    }
    FAutomationTestExecutionInfo Info;
    Run.Current->GetExecutionInfo(Info);
    const bool bPassed = McpTestSucceeded(*Run.Current) && !bTimedOut;
    // Counted failed either way, as timeoutSeconds says; the note tells a test cut short from one that only ran long.
    const bool bOwnChecksHeld = bPassed || (bTimedOut && !bStopped && McpTestSucceeded(*Run.Current));
    const TSharedPtr<FJsonObject> Row = McpTestRow(
        Run.Tests[Run.Index], bPassed,
        !bTimedOut ? FString()
        : bStopped ? FString::Printf(TEXT("Stopped after %.0f s (timeoutSeconds)."), Run.TimeoutSeconds)
        : FString::Printf(TEXT("Finished by itself after %.0f s, past timeoutSeconds %.0f, holding the editor that long: counted "
                               "failed for the time alone; its own checks %s."),
                          Seconds, Run.TimeoutSeconds, bOwnChecksHeld ? TEXT("held") : TEXT("failed")));
    // The whole test: its own body runs inside StartTestByName, before the time its latent commands are held to.
    McpAddTestEvents(Info, FPlatformTime::Seconds() - Run.Began, Row);
    Run.Rows.Add(MakeShared<FJsonValueObject>(Row));
    (bPassed ? Run.Passed : Run.Failed) += 1;
    Run.bRunning = false;
    Run.Index += 1;
    return true;
  }
  if (Run.Index >= Run.Tests.Num()) {
    McpSendTestRun(Self, RequestId, Socket, Run);
    return false;
  }
  // As the engine's own controller does: in the first seconds after a start, while the editor still reads the project's
  // assets from disk, a test that asks about them fails that passes a minute later.
  if (Run.Index == 0 && FAssetRegistryModule::GetRegistry().IsLoadingAssets()) {
    if (!Run.bAwaitingAssets) {
      Run.bAwaitingAssets = true;
      Self->SendProgressUpdate(RequestId, 0.0f, TEXT("Waiting until the editor has read the project's assets"));
    }
    return true;
  }
  const FAutomationTestInfo& Test = Run.Tests[Run.Index];
  // Another runner (the Session Frontend) or a game started meanwhile: the framework would refuse or interleave.
  const bool bBlocked = GIsAutomationTesting || McpHandlerUtils::IsPlaySessionRunning();
  if (!bBlocked) {
    Self->SendProgressUpdate(RequestId, 100.0f * Run.Index / Run.Tests.Num(),
                             FString::Printf(TEXT("Running test %d of %d: %s"), Run.Index + 1, Run.Tests.Num(),
                                             *Test.GetFullTestPath()));
    Run.Began = FPlatformTime::Seconds();
    Framework.StartTestByName(Test.GetTestName(), 0);
    Run.Current = GIsAutomationTesting ? Framework.GetCurrentTest() : nullptr;
    if (Run.Current) {
      Run.bRunning = true;
      Run.TestStart = FPlatformTime::Seconds();
      return true;
    }
  }
  Run.Rows.Add(MakeShared<FJsonValueObject>(McpTestRow(
      Test, false,
      bBlocked ? TEXT("Not run: another automation run or Play In Editor started meanwhile.")
               : TEXT("Not run: the automation framework did not start it (see the Output Log)."))));
  Run.NotRun += 1;
  Run.Index += 1;
  return true;
}
} // namespace

static bool McpRequiresIsolatedHost(const FString& FullName, bool bOptedIn)
{
    // The play tests a project keeps are registered as EngineWire.Generated.<id>, and they are the project's own.
    return !bOptedIn && FullName.StartsWith(TEXT("EngineWire.")) && !FullName.StartsWith(TEXT("EngineWire.Generated."));
}

// The tests a run takes. A normal editor leaves EngineWire's own out, since they change what all of it shares; how many.
static int32 McpPickTests(const TArray<FAutomationTestInfo>& Available, const FString& Filter, int32 Cap, bool bOptedIn, FMcpTestRun& Run)
{
    int32 Own = 0;
    for (const FAutomationTestInfo& Test : Available) {
        const FString Path = Test.GetFullTestPath();
        if (!Filter.IsEmpty() && !Path.Contains(Filter, ESearchCase::IgnoreCase)) continue;
        if (McpRequiresIsolatedHost(Path, bOptedIn)) { ++Own; continue; }
        if (Run.Matched++ < Cap) Run.Tests.Add(Test);
    }
    return Own;
}

bool HandleRunTests(UEngineWireSubsystem* Self,
                    const FString& RequestId,
                    const TSharedPtr<FJsonObject>& Payload,
                    FSystemControlSocket RequestingSocket) {
  FString Filter;
  Payload->TryGetStringField(TEXT("filter"), Filter);
  Filter.TrimStartAndEndInline();
  if (!McpIsSafeAutomationTestFilter(Filter)) {
    Self->SendAutomationError(RequestingSocket, RequestId,
                              TEXT("Test filter contains unsafe characters"),
                              TEXT("INVALID_ARGUMENT"));
    return true;
  }
  if (McpHandlerUtils::IsPlaySessionRunning()) {
    Self->SendAutomationError(RequestingSocket, RequestId,
                              TEXT("Play In Editor is running, and the automation framework starts no test while "
                                   "a game runs: stop it (control_editor.stop) first."),
                              TEXT("PIE_ACTIVE"));
    return true;
  }
  if (GIsAutomationTesting || McpCurrentTestRun.IsValid()) {
    Self->SendAutomationError(RequestingSocket, RequestId,
                              TEXT("Another automation run is in progress (the Session Frontend or an earlier "
                                   "run_tests); run again once it ends."),
                              TEXT("AUTOMATION_BUSY"));
    return true;
  }

  double MaxTests = 50.0, TimeoutSeconds = 60.0;
  Payload->TryGetNumberField(TEXT("maxTests"), MaxTests);
  Payload->TryGetNumberField(TEXT("timeoutSeconds"), TimeoutSeconds);
  TSharedRef<FMcpTestRun> Run = MakeShared<FMcpTestRun>();
  Run->TimeoutSeconds = FMath::Clamp(TimeoutSeconds, 1.0, 600.0);
  const int32 Cap = FMath::Clamp(FMath::RoundToInt(MaxTests), 1, 200);

  // Every test this editor can run, whatever filter an earlier run left on the framework.
  FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
  // Spelled out: the filter mask is EAutomationTestFlags::FilterMask before 5.5 and EAutomationTestFlags_FilterMask after.
  Framework.SetRequestedTestFilter(EAutomationTestFlags::EditorContext | EAutomationTestFlags::SmokeFilter |
                                   EAutomationTestFlags::EngineFilter | EAutomationTestFlags::ProductFilter |
                                   EAutomationTestFlags::PerfFilter | EAutomationTestFlags::StressFilter |
                                   EAutomationTestFlags::NegativeFilter);
  TArray<FAutomationTestInfo> Available;
  Framework.GetValidTestNames(Available);
  const int32 Own = McpPickTests(Available, Filter, Cap, McpIsolatedTestHost(), *Run);
  if (Run->Matched == 0 && Own > 0) {
    Self->SendAutomationError(RequestingSocket, RequestId, FString::Printf(
        TEXT("The %d matching test(s) are EngineWire's own: they need a disposable project started with -unattended -EngineWireIsolatedTests. Nothing ran."), Own),
        TEXT("ISOLATED_TEST_HOST_REQUIRED"));
    return true;
  }
  if (Run->Matched == 0) {
    Self->SendAutomationError(RequestingSocket, RequestId,
                              FString::Printf(TEXT("No automation test's full path contains '%s' (%d tests are "
                                                   "available, e.g. System.Core, Project.Functional Tests)."),
                                              *Filter, Available.Num()),
                              TEXT("NOT_FOUND"));
    return true;
  }

  McpCurrentTestRun = Run;
  TWeakObjectPtr<UEngineWireSubsystem> WeakSelf(Self);
  FTSTicker::GetCoreTicker().AddTicker(
      FTickerDelegate::CreateLambda([WeakSelf, Run, RequestId, RequestingSocket](float) -> bool {
        UEngineWireSubsystem* Subsystem = WeakSelf.Get();
        return Subsystem && McpTickTestRun(Subsystem, RequestId, RequestingSocket, *Run);
      }),
      0.0f);
  return true;
}
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveTestHost, "EngineWire.Preservation.TestHost", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveTestHost::RunTest(const FString&)
{
    using namespace McpSystemControlHandlers;
    TestTrue(TEXT("no editor-state fixture by default"), McpRequiresIsolatedHost(TEXT("EngineWire.AssetWorkflow.GenerateLods"), false));
    TestFalse(TEXT("isolated host can opt in"), McpRequiresIsolatedHost(TEXT("EngineWire.AssetWorkflow.GenerateLods"), true));
    TestFalse(TEXT("project tests unaffected"), McpRequiresIsolatedHost(TEXT("Project.Math"), false));
    TestFalse(TEXT("nor the play tests a project keeps"), McpRequiresIsolatedHost(TEXT("EngineWire.Generated.door_opens"), false));
    // Without a filter a normal editor runs what else there is; only a filter that means EngineWire's own finds nothing to run.
    TArray<FAutomationTestInfo> Available;
    FAutomationTestFramework::Get().GetValidTestNames(Available);
    FMcpTestRun All, Ours, Isolated;
    const int32 Own = McpPickTests(Available, FString(), 1, false, All);
    TestTrue(TEXT("this very test is left out"), Own > 0 && All.Matched == Available.Num() - Own && All.Tests.Num() == FMath::Min(1, All.Matched));
    TestTrue(TEXT("nothing left to run"), McpPickTests(Available, TEXT("EngineWire.Preservation"), 50, false, Ours) > 0 && Ours.Matched == 0);
    TestTrue(TEXT("a disposable editor runs them"), McpPickTests(Available, TEXT("EngineWire.Preservation"), 50, true, Isolated) == 0 && Isolated.Tests.Num() == FMath::Min(50, Isolated.Matched));
    return true;
}
#endif
