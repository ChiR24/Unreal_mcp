// McpPathGateLogReachTests.cpp — the editor's log where it reaches a caller other than through read_log: the live log on
// both doors, the lines a call quotes from its own run (console_command's `log`, an import's or a level save's reason),
// and the Blueprint runtime errors a playtest quotes. Team A is held to its folder, Team B to its own, the owner to none.

#include "Core/Requests/McpLogCapture.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Async/Async.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Domains/ConsoleCommand/McpConsoleNamedSetting.h"
#include "Domains/Log/McpLogHistory.h"
#include "Domains/Log/McpLogReaders.h"
#include "Domains/Log/McpScriptErrors.h"
#include "Domains/Ui/McpUiPrivate.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "EngineWireSettings.h"
#include "HAL/IConsoleManager.h"
#include "MCP/Transport/McpNativeTransport.h"
#include "McpConnectionManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Tests/PathGate/McpPathGateFixture.h"
#include "Transport/WebSocket/McpBridgeWebSocket.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateLogReachTest, "EngineWire.PathGate.LogReach",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateLogReach // named: a unity blob merges files, and anonymous helper names collide
{
// Signed in as a transport signs a caller in now, so its authority is current.
FMcpCapabilityPrincipal SignedIn(const FMcpCapabilityPrincipal& Principal)
{
	FMcpCapabilityPrincipal Made = Principal;
	Made.bAuthenticated = true;
	Made.AuthorityRevision = McpCapabilityPrincipal::AuthorityRevision(*GetDefault<UEngineWireSettings>());
	return Made;
}

FMcpCapabilityPrincipal Owner()
{
	FMcpCapabilityPrincipal Made;
	Made.Identity = TEXT("loopback");
	Made.Scopes = {EMcpCapabilityScope::Admin};
	return SignedIn(Made);
}

// console_command Command as Caller (none: the owner's in-process call): whether it ran, and the `log` its reply carries.
bool ConsoleLog(UEngineWireSubsystem& Subsystem, const FMcpCapabilityPrincipal* Caller, const FString& Command, const FString& RequestId, FString& OutLog)
{
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("command"), Command);
	const FMcpCapturedResponse Reply = McpCaptureResponse(RequestId,
		[&]() { FMcpUiHandlerAccess::ConsoleCommand(Subsystem, RequestId, Payload, nullptr); }, false);
	if (Reply.Result.IsValid()) { Reply.Result->TryGetStringField(TEXT("log"), OutLog); }
	return Reply.bCaptured && Reply.bSuccess;
}

int32 LinesHolding(const TArray<FMcpLogCapture::FLine>& Lines, const FString& Text)
{
	return Lines.FilterByPredicate([&Text](const FMcpLogCapture::FLine& Line) { return Line.Text.Contains(Text); }).Num();
}
} // namespace McpPathGateLogReach

// The live log goes, on each door, to a subscriber with a principal on record that may read the line: Team A its own
// line, not Team B's nor one no request logged; the owner every line; a subscriber with no principal on record nothing
// (it was taken for one held to no path), nor one whose authority changed since it signed in: a bridge socket's
// subscription then ends, as the refusal of its next request ends it, and a native session's resumes with its next
// request. A call's own log (console_command's `log`) gives Team A neither another thread's lines nor its own naming
// Team B's content, and the owner all of them. Team A is told of a Blueprint runtime error only when its Blueprint is its
// own (or the engine's), an object in its own level raised it and its message names nothing of Team B's by a bare name,
// and then only of its own hits and objects, with the variables and cause read at the first hit only when that hit was
// its own.
bool FMcpPathGateLogReachTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateLogReach;
	FMcpPathGateFixture Fixture;
	const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FMcpCapabilityPrincipal HeldA = SignedIn(Fixture.A);
	const FMcpCapabilityPrincipal Unheld = Owner();
	const FString ByA = McpLogReaders::OwnerOf(Fixture.A);
	const FString ByB = McpLogReaders::OwnerOf(Fixture.B);
	const auto LoggedBy = [](const FString& Caller)
	{
		return [Caller](const FMcpCapabilityPrincipal& Viewer) { return McpLogReaders::MayRead(Viewer, Caller, TEXT("a line"), FString()); };
	};

	// The bridge: Team A's socket, the owner's, and one subscribed with no principal on record.
	{
		FMcpConnectionManager Manager;
		const TSharedPtr<FMcpBridgeWebSocket> SocketA = MakeShared<FMcpBridgeWebSocket>(0);
		const TSharedPtr<FMcpBridgeWebSocket> SocketOwner = MakeShared<FMcpBridgeWebSocket>(0);
		const TSharedPtr<FMcpBridgeWebSocket> SocketNone = MakeShared<FMcpBridgeWebSocket>(0);
		for (const TSharedPtr<FMcpBridgeWebSocket>& Socket : {SocketA, SocketOwner, SocketNone})
		{
			Manager.ActiveSockets.Add(Socket);
			Manager.AuthenticatedSockets.Add(Socket.Get());
			Manager.LogSubscriberSockets.Add(Socket.Get());
		}
		Manager.SocketPrincipals.Add(SocketA.Get(), HeldA);
		Manager.SocketPrincipals.Add(SocketOwner.Get(), Unheld);
		const auto SentTo = [&Manager, &LoggedBy](const FString& Caller, const TSharedPtr<FMcpBridgeWebSocket>& Socket)
		{
			return Manager.LogRecipients(LoggedBy(Caller)).Contains(Socket);
		};
		TestTrue(TEXT("bridge: Team A's socket is sent its own line"), SentTo(ByA, SocketA));
		TestFalse(TEXT("bridge: not Team B's"), SentTo(ByB, SocketA));
		TestFalse(TEXT("bridge: nor one no request logged"), SentTo(FString(), SocketA));
		TestTrue(TEXT("bridge: the owner's socket is sent Team B's line and one no request logged"), SentTo(ByB, SocketOwner) && SentTo(FString(), SocketOwner));
		TestFalse(TEXT("bridge: a socket with no principal on record is sent no line"),
			SentTo(ByB, SocketNone) || SentTo(FString(), SocketNone) || SentTo(ByA, SocketNone));

		// Its authority changed since it authenticated (a narrowed profile, a replaced token file): it is sent no line,
		// its own included, before it sends another request, and the subscription it was granted under ends.
		FMcpCapabilityPrincipal Stale = HeldA;
		Stale.AuthorityRevision += 1;
		Manager.SocketPrincipals.Add(SocketA.Get(), Stale);
		TestFalse(TEXT("bridge: a stale socket is sent no line, its own included"), SentTo(ByA, SocketA));
		TestFalse(TEXT("bridge: and is no longer subscribed"), Manager.LogSubscriberSockets.Contains(SocketA.Get()));
		TestTrue(TEXT("bridge: the owner's current socket still is sent every line"), SentTo(ByB, SocketOwner));

		// Its request is refused, its principal forgotten and with it the subscription.
		Manager.LogSubscriberSockets.Add(SocketA.Get());
		const TSharedPtr<FJsonObject> Request = MakeShared<FJsonObject>();
		Request->SetStringField(TEXT("requestId"), TEXT("pathgate-logreach-reauth-") + Id);
		Request->SetStringField(TEXT("action"), TEXT("inspect"));
		AddExpectedError(TEXT("Failed to deliver automation_response"), EAutomationExpectedErrorFlags::Contains, 1);
		TestFalse(TEXT("bridge: a stale socket's request is refused"), Manager.AuthorizeAutomationRequest(SocketA, Request));
		TestFalse(TEXT("bridge: and it is no longer subscribed"), Manager.LogSubscriberSockets.Contains(SocketA.Get()));
		TestFalse(TEXT("bridge: so it is sent no line, its own included"),
			SentTo(ByA, SocketA) || SentTo(FString(), SocketA) || SentTo(ByB, SocketA));
	}

	// The native door: Team A's session, the owner's, and one subscribed with no principal on record.
	{
		FMcpNativeTransport Transport(nullptr);
		const FString SessionA = TEXT("pathgate-logreach-a-") + Id;
		const FString SessionOwner = TEXT("pathgate-logreach-owner-") + Id;
		const FString SessionNone = TEXT("pathgate-logreach-none-") + Id;
		for (const FString& Session : {SessionA, SessionOwner, SessionNone}) { Transport.LogEventSubscribedSessions.Add(Session); }
		Transport.SessionPrincipals.Add(SessionA, HeldA);
		Transport.SessionPrincipals.Add(SessionOwner, Unheld);
		const TSet<FString> ToA = Transport.LogEventRecipients(LoggedBy(ByA));
		const TSet<FString> ToB = Transport.LogEventRecipients(LoggedBy(ByB));
		const TSet<FString> ToNobody = Transport.LogEventRecipients(LoggedBy(FString()));
		TestTrue(TEXT("/mcp: Team A's session is sent its own line"), ToA.Contains(SessionA));
		TestFalse(TEXT("/mcp: not Team B's, nor one no request logged"), ToB.Contains(SessionA) || ToNobody.Contains(SessionA));
		TestTrue(TEXT("/mcp: the owner's session is sent every line"),
			ToA.Contains(SessionOwner) && ToB.Contains(SessionOwner) && ToNobody.Contains(SessionOwner));
		TestFalse(TEXT("/mcp: a session with no principal on record is sent no line"),
			ToA.Contains(SessionNone) || ToB.Contains(SessionNone) || ToNobody.Contains(SessionNone));

		// Its authority changed since its last request: it is sent no line, its own included, until its next request
		// takes its authority as it is now; it stays subscribed for that request to resume.
		FMcpCapabilityPrincipal Stale = HeldA;
		Stale.AuthorityRevision += 1;
		Transport.SessionPrincipals.Add(SessionA, Stale);
		TestFalse(TEXT("/mcp: a stale session is sent no line, its own included"), Transport.LogEventRecipients(LoggedBy(ByA)).Contains(SessionA));
		TestTrue(TEXT("/mcp: and stays subscribed"), Transport.LogEventSubscribedSessions.Contains(SessionA));
		TestTrue(TEXT("/mcp: its next request takes its authority as it is now"), Transport.VerifySessionPrincipal(SessionA, HeldA));
		TestTrue(TEXT("/mcp: and is sent its own line again"), Transport.LogEventRecipients(LoggedBy(ByA)).Contains(SessionA));
	}

	// A call's own log, as console_command, an import and a level save keep it: its caller's lines that name nothing
	// outside its paths. Team B's material, named by its bare name only.
	const FString SecretName = TEXT("PM_ReachSecret") + Id;
	Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, SecretName);
	const FString Tag = TEXT("McpLogReach") + Id;
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
		FMcpLogCapture Capture;
		UE_LOG(LogTemp, Warning, TEXT("%s A's own"), *Tag);
		UE_LOG(LogTemp, Warning, TEXT("%s A's, closing %s"), *Tag, *SecretName);
		Async(EAsyncExecution::Thread, [&Tag]() { UE_LOG(LogTemp, Warning, TEXT("%s another thread's"), *Tag); }).Wait();
		const TArray<FMcpLogCapture::FLine> Shown = Capture.TakeShown();
		TestEqual(TEXT("Team A's capture keeps its own line"), LinesHolding(Shown, TEXT("A's own")), 1);
		TestEqual(TEXT("not its own naming Team B's material, nor another thread's"),
			LinesHolding(Shown, SecretName) + LinesHolding(Shown, TEXT("another thread's")), 0);
	}
	UEngineWireSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("the EngineWire subsystem"), Subsystem))
	{
		return false;
	}
	// Another team's work logs on a worker thread while each caller's console_command runs. The command sets this
	// variable, and its change callback runs inside the call: after the call's capture opened and before the call reads
	// it. The callback has a worker thread log a line of its own, named for the value the call set, and waits until the
	// worker is done, so each call gets exactly one such line while its capture is open. The capture can be used on
	// several threads, so GLog hands it the line on the worker, before UE_LOG returns, and never queues it for another
	// thread: once the worker is done the line is in the capture, and nothing is left to flush.
	const FString Name = TEXT("McpPathGateLogReachWorker") + Id, WorkerLine = TEXT("McpWorkerLine") + Id;
	IConsoleVariable* Variable = IConsoleManager::Get().RegisterConsoleVariable(*Name, FString(), TEXT("A path gate test's worker line."), ECVF_Default);
	if (!TestNotNull(TEXT("the test's console variable is registered"), Variable))
	{
		return false;
	}
	TArray<FString> Logged;
	Variable->SetOnChangedCallback(FConsoleVariableDelegate::CreateLambda([&WorkerLine, &Logged](IConsoleVariable* Changed)
	{
		const FString Marker = WorkerLine + Changed->GetString();
		Async(EAsyncExecution::Thread, [Marker]() { UE_LOG(LogTemp, Display, TEXT("%s"), *Marker); }).Wait();
		Logged.Add(Marker);
	}));
	// Team A is given the level open in the editor (its package, not its folder, which could hold Team B's), as a console
	// command runs in a world.
	const UWorld* Open = McpHandlerUtils::GetEditorWorldUnheld();
	FMcpCapabilityPrincipal OpenToA = Fixture.A;
	if (Open) { OpenToA.AllowedPathPrefixes.Add(Open->GetOutermost()->GetName()); }
	FString ForA, ForOwner;
	// Team A sets a variable only as a display setting an action names (McpConsoleNamedSetting.h): this one stands in.
	const FMcpConsoleNamedSetting Named(Name + TEXT(" ForA"));
	const bool bRanForA = ConsoleLog(*Subsystem, &OpenToA, Name + TEXT(" ForA"), TEXT("pathgate-logreach-console-a-") + Id, ForA);
	const bool bRanForOwner = ConsoleLog(*Subsystem, nullptr, Name + TEXT(" ForOwner"), TEXT("pathgate-logreach-console-owner-") + Id, ForOwner);
	IConsoleManager::Get().UnregisterConsoleObject(Variable, false);
	// The command text never holds WorkerLine, so a call's log holds it only if the capture kept the worker's line.
	TestTrue(TEXT("console_command runs for Team A and the owner, a worker logging its own line inside each call"),
		bRanForA && bRanForOwner && Logged == TArray<FString>{WorkerLine + TEXT("ForA"), WorkerLine + TEXT("ForOwner")});
	TestFalse(TEXT("Team A's console log holds no line another thread logged while its command ran"), ForA.Contains(WorkerLine));
	TestTrue(TEXT("the owner's holds the one logged while its command ran"), ForOwner.Contains(WorkerLine + TEXT("ForOwner")));

	// Blueprint runtime errors of one Play: Team B's Blueprint in its level, Team A's in Team B's level, Team A's in its own,
	// and two more of Team A's in its own whose messages it built: one naming Team B's material by its bare name, one its own.
	const FString MineName = TEXT("PM_ReachMine") + Id;
	Fixture.Make<UPhysicalMaterial>(Fixture.TeamA, MineName);
	FMcpScriptErrors Store;
	const double Since = FMcpLogHistory::Now();
	const TCHAR* const Nodes[] = {TEXT("Fire Laser"), TEXT("Open Door"), TEXT("Spawn Wave"), TEXT("Hit Check"), TEXT("Mine Check")};
	const FString Blueprints[] = {Fixture.TeamB / TEXT("BP_PG") + Id, Fixture.TeamA / TEXT("BP_PGDoor") + Id, Fixture.TeamA / TEXT("BP_PGWave") + Id,
		Fixture.TeamA / TEXT("BP_PGHit") + Id, Fixture.TeamA / TEXT("BP_PGMine") + Id};
	const FString Levels[] = {Fixture.TeamB / TEXT("L_PG"), Fixture.TeamB / TEXT("L_PG"), Fixture.TeamA / TEXT("L_PG"), Fixture.TeamA / TEXT("L_PG"),
		Fixture.TeamA / TEXT("L_PG")};
	const FString Messages[] = {TEXT("Accessed None trying to read property Target"), TEXT("Accessed None trying to read property Target"),
		TEXT("Accessed None trying to read property Target"), TEXT("Hit ") + SecretName, TEXT("Hit ") + MineName};
	for (int32 Index = 0; Index < 5; ++Index)
	{
		FMcpScriptErrors::FError& Error = Store.Errors.AddDefaulted_GetRef();
		Error.BlueprintPath = Blueprints[Index];
		Error.Graph = TEXT("EventGraph");
		Error.Node = Nodes[Index];
		Error.NodeId = FGuid::NewGuid().ToString();
		const FString& Text = Messages[Index]; // read, its bare names looked up, as the store does at a level's first hit
		FMcpScriptErrors::AddHit(Error, Levels[Index], TEXT("BP_PG_C_0"), 1.0, [&Text]() { return FMcpScriptErrors::MakeSaid(Text, nullptr, nullptr); });
	}
	// And an engine Blueprint each team's level runs, raised first by Team B's object, then by Team A's.
	const FString Cause = TEXT("McpCause") + Id;
	{
		FMcpScriptErrors::FError& Error = Store.Errors.AddDefaulted_GetRef();
		Error.BlueprintPath = TEXT("/Engine/McpPathGate/BP_PGShared") + Id;
		Error.Graph = TEXT("EventGraph");
		Error.Node = TEXT("Shared Check");
		Error.NodeId = FGuid::NewGuid().ToString();
		const TSharedPtr<FJsonObject> Values = MakeShared<FJsonObject>(), Why = MakeShared<FJsonObject>();
		Values->SetStringField(TEXT("Secret"), TEXT("TeamB's value"));
		Why->SetStringField(TEXT("detail"), Cause);
		FMcpScriptErrors::AddHit(Error, Levels[0], TEXT("BP_PGShared_B"), 3.0, [&]() { return FMcpScriptErrors::MakeSaid(Messages[0], Values, Why); });
		FMcpScriptErrors::AddHit(Error, Levels[2], TEXT("BP_PGShared_A"), 7.0, [&]() { return FMcpScriptErrors::MakeSaid(Messages[0], nullptr, nullptr); });
	}
	const auto LinesFor = [&Store, Since](const FMcpCapabilityPrincipal* Reader, TArray<FString>& OutMessages)
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(Reader);
		return FString::Join(Store.LinesSince(Since, OutMessages), TEXT("\n"));
	};
	TArray<FString> MessagesA, MessagesB, MessagesOwner;
	const FString LinesA = LinesFor(&Fixture.A, MessagesA);
	TestTrue(TEXT("Team A is told of the errors in its own Blueprints and level"), LinesA.Contains(TEXT("Spawn Wave")) && LinesA.Contains(TEXT("Mine Check")));
	TestFalse(TEXT("not of Team B's, nor of its own Blueprint raised in Team B's level"),
		LinesA.Contains(TEXT("Fire Laser")) || LinesA.Contains(TEXT("Open Door")));
	TestFalse(TEXT("nor of its own whose message names Team B's material by its bare name"), LinesA.Contains(TEXT("Hit Check")) || LinesA.Contains(SecretName));
	TestEqual(TEXT("and only the text of the errors it is told of is left out of its warnings"), MessagesA.Num(), 3);
	// The shared Blueprint's error: each team is told of its own hit and object, not the other's, and the values and cause
	// read at Team B's hit only Team B is told.
	const auto SharedLine = [](const FString& Lines)
	{
		TArray<FString> Each;
		Lines.ParseIntoArrayLines(Each);
		const FString* Line = Each.FindByPredicate([](const FString& One) { return One.Contains(TEXT("Shared Check")); });
		return Line ? *Line : FString();
	};
	const FString SharedA = SharedLine(LinesA);
	TestTrue(TEXT("Team A is told of the shared Blueprint's error once, on its own object"),
		SharedA.StartsWith(TEXT("Blueprint runtime error: ")) && SharedA.Contains(TEXT("BP_PGShared_A")));
	TestFalse(TEXT("not on Team B's, nor with the cause read at Team B's hit"), SharedA.Contains(TEXT("BP_PGShared_B")) || SharedA.Contains(Cause));
	const FString LinesB = LinesFor(&Fixture.B, MessagesB);
	TestTrue(TEXT("Team B is told of its own"), LinesB.Contains(TEXT("Fire Laser")) && !LinesB.Contains(TEXT("Spawn Wave")));
	const FString SharedB = SharedLine(LinesB);
	TestTrue(TEXT("and of the shared one once, on its own object, with the cause read at its hit"),
		SharedB.StartsWith(TEXT("Blueprint runtime error: ")) && SharedB.Contains(TEXT("BP_PGShared_B")) && SharedB.Contains(Cause));
	TestFalse(TEXT("not on Team A's"), SharedB.Contains(TEXT("BP_PGShared_A")));
	const FString SharedOwner = SharedLine(LinesFor(nullptr, MessagesOwner));
	TestEqual(TEXT("the owner is told of all six"), MessagesOwner.Num(), 6);
	TestTrue(TEXT("the shared one twice, on both objects, with its cause"), SharedOwner.StartsWith(TEXT("Blueprint runtime error (2x): ")) &&
		SharedOwner.Contains(TEXT("BP_PGShared_B, BP_PGShared_A")) && SharedOwner.Contains(Cause));
	// runtime_report as each reads it.
	const auto ReportFor = [&Store](const FMcpCapabilityPrincipal* Reader, int32& OutErrors)
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(Reader);
		const TArray<TSharedPtr<FJsonValue>> Reported = Store.ToJson();
		OutErrors = Reported.Num();
		const TSharedPtr<FJsonValue>* Entry = Reported.FindByPredicate([](const TSharedPtr<FJsonValue>& Each)
			{ FString Node; return Each->AsObject()->TryGetStringField(TEXT("node"), Node) && Node == TEXT("Shared Check"); });
		return Entry ? (*Entry)->AsObject() : TSharedPtr<FJsonObject>();
	};
	int32 ErrorsA = 0, ErrorsB = 0, ErrorsOwner = 0;
	const TSharedPtr<FJsonObject> ReportA = ReportFor(&Fixture.A, ErrorsA), ReportB = ReportFor(&Fixture.B, ErrorsB), ReportOwner = ReportFor(nullptr, ErrorsOwner);
	TestEqual(TEXT("runtime_report gives Team A its own errors only"), ErrorsA, 3);
	TestTrue(TEXT("with the shared one as its own hit: one, its object, its first game second, no values or cause"), ReportA.IsValid() &&
		ReportA->GetNumberField(TEXT("count")) == 1 && ReportA->GetArrayField(TEXT("objects")).Num() == 1 &&
		ReportA->GetArrayField(TEXT("objects"))[0]->AsString() == TEXT("BP_PGShared_A") && ReportA->GetNumberField(TEXT("firstGameSeconds")) == 7.0 &&
		!ReportA->HasField(TEXT("values")) && !ReportA->HasField(TEXT("cause")));
	TestTrue(TEXT("Team B its own hit, with the values and cause read at it"), ErrorsB == 2 && ReportB.IsValid() &&
		ReportB->GetNumberField(TEXT("count")) == 1 && ReportB->GetArrayField(TEXT("objects")).Num() == 1 &&
		ReportB->GetArrayField(TEXT("objects"))[0]->AsString() == TEXT("BP_PGShared_B") && ReportB->GetNumberField(TEXT("firstGameSeconds")) == 3.0 &&
		ReportB->HasField(TEXT("values")) && ReportB->HasField(TEXT("cause")));
	TestTrue(TEXT("the owner both hits and objects, values and cause"), ErrorsOwner == 6 && ReportOwner.IsValid() &&
		ReportOwner->GetNumberField(TEXT("count")) == 2 && ReportOwner->GetArrayField(TEXT("objects")).Num() == 2 &&
		ReportOwner->GetNumberField(TEXT("firstGameSeconds")) == 3.0 && ReportOwner->HasField(TEXT("values")) && ReportOwner->HasField(TEXT("cause")));
	return true;
}
#endif
