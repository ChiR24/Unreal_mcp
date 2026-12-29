// McpInflightLedgerTests.cpp — the in-flight ledger's file, on a ledger of its own in a temporary folder.

#include "Core/Requests/McpInflightLedger.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpLogCapture.h"
#include "Core/Subsystem/McpEndpointFile.h"
#include "EngineWireSubsystem.h"
#include "Dom/JsonObject.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace McpInflightLedgerTestData
{
TSharedPtr<FJsonObject> ReadJson(const FString& Path)
{
    FString Text;
    TSharedPtr<FJsonObject> Json;
    if (FFileHelper::LoadFileToString(Text, *Path))
    {
        const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
        FJsonSerializer::Deserialize(Reader, Json);
    }
    return Json;
}

TArray<TSharedPtr<FJsonValue>> Rows(const FString& Dir)
{
    const TSharedPtr<FJsonObject> Json = ReadJson(FPaths::Combine(Dir, TEXT("inflight.json")));
    return Json.IsValid() ? Json->GetArrayField(TEXT("entries")) : TArray<TSharedPtr<FJsonValue>>();
}
} // namespace McpInflightLedgerTestData

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpInflightLedgerTest,
    "EngineWire.Core.InflightLedger.File",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpInflightLedgerTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpInflightLedgerTestData;
    const FString Dir = FPaths::Combine(FPaths::ProjectIntermediateDir(), TEXT("McpInflightLedgerTest"));
    IFileManager::Get().DeleteDirectory(*Dir, false, true);
    IFileManager::Get().MakeDirectory(*Dir, true);
    FMcpInflightLedger Ledger(Dir);
    const double Self = static_cast<double>(FPlatformProcess::GetCurrentProcessId());

    Ledger.Dispatch(TEXT("req-a"), TEXT("manage_asset.create_material"), TEXT("scoped:teama"));
    Ledger.Dispatch(TEXT("req-b"), TEXT("control_actor.spawn"), FString());
    TArray<TSharedPtr<FJsonValue>> Listed = Rows(Dir);
    TestEqual(TEXT("both calls are on disk once dispatched"), Listed.Num(), 2);
    if (Listed.Num() == 2)
    {
        const TSharedPtr<FJsonObject> First = Listed[0]->AsObject();
        TestEqual(TEXT("in dispatch order"), First->GetStringField(TEXT("requestId")), FString(TEXT("req-a")));
        TestEqual(TEXT("named by tool and action"), First->GetStringField(TEXT("capability")), FString(TEXT("manage_asset.create_material")));
        TestEqual(TEXT("running"), First->GetStringField(TEXT("phase")), FString(TEXT("dispatch")));
        TestEqual(TEXT("with this editor's pid"), First->GetNumberField(TEXT("pid")), Self);
        TestEqual(TEXT("and whose call it is"), First->GetStringField(TEXT("owner")), FString(TEXT("scoped:teama")));
        TestFalse(TEXT("and no parameters"), First->HasField(TEXT("params")));
    }
    FString Waiting;
    double WaitingSeconds = -1.0;
    TestFalse(TEXT("a call still in its handler is not a waiting one"), Ledger.NewestWaiting(Waiting, WaitingSeconds));
    Ledger.Wait(TEXT("req-a"));
    TestTrue(TEXT("the call that returned without a reply is the one waiting"),
        Ledger.NewestWaiting(Waiting, WaitingSeconds) && Waiting == TEXT("manage_asset.create_material"));
    TestTrue(TEXT("with how long ago it was sent"), WaitingSeconds >= 0.0 && WaitingSeconds < 60.0);
    TestTrue(TEXT("it is another's to every call but itself"), Ledger.AnotherWaits(TEXT("somebody")) && !Ledger.AnotherWaits(TEXT("req-a")));
    Listed = Rows(Dir);
    TestTrue(TEXT("a call that returned without a reply waits"), Listed.Num() == 2 &&
        Listed[0]->AsObject()->GetStringField(TEXT("phase")) == TEXT("latent"));
    Ledger.Done(TEXT("req-a"));
    Ledger.Done(TEXT("req-unknown"));
    TestFalse(TEXT("once it answered none waits"), Ledger.NewestWaiting(Waiting, WaitingSeconds) || Ledger.AnotherWaits(TEXT("somebody")));
    Listed = Rows(Dir);
    TestTrue(TEXT("an answered call leaves; an unknown one changes nothing"), Listed.Num() == 1 &&
        Listed[0]->AsObject()->GetStringField(TEXT("requestId")) == TEXT("req-b"));
    Ledger.Stop();
    TestEqual(TEXT("a clean stop lists nothing"), Rows(Dir).Num(), 0);

    // Another process's entries (pid 1 is never this editor) move into last-crash.json at the next start: a row an
    // older editor wrote, with no owner, and Team B's.
    const TSharedRef<FJsonObject> Old = MakeShared<FJsonObject>();
    TArray<TSharedPtr<FJsonValue>> OldRows;
    for (const TCHAR* Capability : {TEXT("manage_asset.import"), TEXT("manage_blueprint.compile")})
    {
        const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
        Entry->SetStringField(TEXT("requestId"), FString(TEXT("req-old-")) + Capability);
        Entry->SetStringField(TEXT("capability"), Capability);
        Entry->SetStringField(TEXT("phase"), TEXT("dispatch"));
        Entry->SetNumberField(TEXT("pid"), 1.0);
        if (OldRows.Num() == 1)
        {
            Entry->SetStringField(TEXT("owner"), TEXT("scoped:teamb"));
        }
        OldRows.Add(MakeShared<FJsonValueObject>(Entry));
    }
    Old->SetArrayField(TEXT("entries"), OldRows);
    McpEndpointFile::WriteWhole(FPaths::Combine(Dir, TEXT("inflight.json")), Old);
    TestEqual(TEXT("start moves the earlier editor's calls"), Ledger.Start(), 2);
    const TSharedPtr<FJsonObject> Crash = ReadJson(FPaths::Combine(Dir, TEXT("last-crash.json")));
    TestTrue(TEXT("into last-crash.json, under that process"), Crash.IsValid() &&
        Crash->GetNumberField(TEXT("processId")) == 1.0 && Crash->GetArrayField(TEXT("inflight")).Num() == 2);
    TestEqual(TEXT("and inflight.json starts empty"), Rows(Dir).Num(), 0);
    // That capability, called again in this editor run, is warned about once to each caller; another one is not. A
    // caller held to paths is told only of its own call: Team A of neither, Team B of its compile. A caller held to none
    // is told of both, and telling one caller uses up no other's: after the in-process caller is told of the compile,
    // Team B still is of its own, and the owner's client (loopback) still is too.
    FMcpCapabilityPrincipal TeamA;
    TeamA.Identity = TEXT("scoped:teama");
    TeamA.AllowedPathPrefixes = {TEXT("/Game/TeamA")};
    FMcpCapabilityPrincipal TeamB = TeamA;
    TeamB.Identity = TEXT("scoped:teamb");
    TeamB.AllowedPathPrefixes = {TEXT("/Game/TeamB")};
    FMcpCapabilityPrincipal Owner;
    Owner.Identity = TEXT("loopback");
    AddExpectedError(TEXT("ended while running manage_asset.import"), EAutomationExpectedErrorFlags::Contains, 1);
    AddExpectedError(TEXT("ended while running manage_blueprint.compile"), EAutomationExpectedErrorFlags::Contains, 3);
    // The warnings each call logs, counted where it logs them, so each is told to the caller it is for.
    const auto Warned = [&Ledger](const TCHAR* Capability, const FMcpCapabilityPrincipal* Caller)
    {
        FMcpLogCapture Capture; // every verbosity: the test framework logs an expected warning as Verbose
        Ledger.WarnIfEndedIn(Capability, Caller);
        return Capture.TakeShown().FilterByPredicate([](const FMcpLogCapture::FLine& Line)
        {
            return Line.Text.Contains(TEXT("ended while running"));
        }).Num();
    };
    const TCHAR* const Compile = TEXT("manage_blueprint.compile");
    TestEqual(TEXT("Team A is not told of the import no one owns"), Warned(TEXT("manage_asset.import"), &TeamA), 0);
    TestEqual(TEXT("nor of Team B's compile"), Warned(Compile, &TeamA), 0);
    TestEqual(TEXT("the in-process caller is told of the compile"), Warned(Compile, nullptr), 1);
    TestEqual(TEXT("once"), Warned(Compile, nullptr), 0);
    TestEqual(TEXT("Team B is still told of its own compile"), Warned(Compile, &TeamB), 1);
    TestEqual(TEXT("once"), Warned(Compile, &TeamB), 0);
    TestEqual(TEXT("the owner's client still is too"), Warned(Compile, &Owner), 1);
    TestEqual(TEXT("Team A still is not, after Team B was"), Warned(Compile, &TeamA), 0);
    TestEqual(TEXT("the in-process caller is told of the import"), Warned(TEXT("manage_asset.import"), nullptr), 1);
    TestEqual(TEXT("once"), Warned(TEXT("manage_asset.import"), nullptr), 0);
    TestEqual(TEXT("and of no capability the ended editor was not running"), Warned(TEXT("control_actor.spawn"), nullptr), 0);

    // Two writes per call on the game thread: what they cost here.
    const double Begin = FPlatformTime::Seconds();
    for (int32 Index = 0; Index < 100; ++Index)
    {
        const FString Id = FString::Printf(TEXT("req-%d"), Index);
        Ledger.Dispatch(Id, TEXT("inspect.get_property"), FString());
        Ledger.Done(Id);
    }
    const double PerCallMs = (FPlatformTime::Seconds() - Begin) * 1000.0 / 100.0;
    AddInfo(FString::Printf(TEXT("inflight ledger: %.2f ms per call (dispatch + done)"), PerCallMs));
    // Only a pathological cost fails: the figure itself is the measurement (a build beside it slows the disk).
    TestTrue(TEXT("a call's two writes stay under 50 ms"), PerCallMs < 50.0);

    IFileManager::Get().DeleteDirectory(*Dir, false, true);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpInflightLedgerTestSubsystemTest,
    "EngineWire.Core.InflightLedger.TestSubsystemsStayOut",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpInflightLedgerTestSubsystemTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    // A test's own subsystem (no transport) runs a request whose handler never replies, as the queue tests' fixtures
    // do: the editor's inflight.json must not list it, or the next start reports it as a call the editor died in.
    UEngineWireSubsystem* Subsystem = NewObject<UEngineWireSubsystem>();
    Subsystem->RegisterHandler(TEXT("ledger_probe_fixture"),
        [](const FString&, const FString&, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket>) { return true; });
    const FString Id = TEXT("ledger-probe-never-replies");
    TestEqual(TEXT("queued"), Subsystem->QueueAutomationRequest(Id, TEXT("ledger_probe_fixture"), MakeShared<FJsonObject>(), nullptr),
              EAutomationQueueRejection::None);
    Subsystem->ProcessPendingAutomationRequests();
    FString Text;
    FFileHelper::LoadFileToString(Text, *FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MCP"), TEXT("inflight.json")));
    TestFalse(TEXT("the editor's ledger does not list a test subsystem's call"), Text.Contains(Id));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpInflightHeldWarningsTest,
    "EngineWire.Core.InflightLedger.HeldWarnings",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpInflightHeldWarningsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    // A call that answers later (a test run, a playtest) replies from a fresh capture: what its dispatch logged, such as
    // the notice that the last editor died in this capability, is held for it and handed back once.
    UEngineWireSubsystem* Subsystem = NewObject<UEngineWireSubsystem>();
    auto Has = [](const TArray<FString>& Lines) { return Lines.ContainsByPredicate([](const FString& Line) { return Line.Contains(TEXT("held-warning-probe")); }); };
    Subsystem->BeginErrorCapture();
    UE_LOG(LogTemp, Warning, TEXT("held-warning-probe: logged before the call answers"));
    Subsystem->HoldCapturedWarnings(TEXT("held-probe"));
    TestTrue(TEXT("the dispatch bracket captured it"), Has(Subsystem->EndErrorCapture()));
    Subsystem->BeginErrorCapture();
    Subsystem->ReturnHeldWarnings(TEXT("held-probe"));
    TestTrue(TEXT("the bracket that answers has it back"), Has(Subsystem->EndErrorCapture()));
    Subsystem->BeginErrorCapture();
    Subsystem->ReturnHeldWarnings(TEXT("held-probe"));
    TestFalse(TEXT("once"), Has(Subsystem->EndErrorCapture()));
    return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
