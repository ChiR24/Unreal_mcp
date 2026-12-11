// Copyright (c) 2025 EngineWire Contributors
//
// test_matchmaking: one matchmaking round on the project's online subsystem, as two players run it. In Play the host
// is the game (the Play world's own subsystem instance, so its session advertises the game's listen port); in the
// editor it is an instance of its own. The searcher is a second instance (<Name>:EngineWireSearch), as a second player
// is: one instance cannot host and search at once (the LAN beacon stops hosting to search). The round's session is
// destroyed, which stops the beacon, and once it is gone and no other round runs, the instances the round made are shut
// down (with EOS or Steam they hold platform resources); the game's own instance stays. The host creates a session
// with the settings and attributes asked for; the searcher searches with the query asked for, the round's own session is picked out of the results by a round id it advertises, its
// attributes and open slots are read back and its connect string resolved, and the session is destroyed.

#include "Matchmaking/McpMatchmaking.h"
#include "Matchmaking/McpMatchmakingAsk.h"
#include "Matchmaking/McpMatchmakingJoin.h"

#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

#if MCP_HAS_ONLINE_SESSIONS
#include "Interfaces/OnlineSessionInterface.h"
#include "OnlineSessionSettings.h"
#include "OnlineSubsystem.h"
#include "OnlineSubsystemModule.h"
#include "OnlineSubsystemUtils.h"
#endif

namespace McpMatchmaking
{
#if MCP_HAS_ONLINE_SESSIONS
namespace
{
const FName MmSession(TEXT("EngineWireMatchmakingTest"));
int32 GMmRounds = 0; // rounds running: their instances are shut down only when none is

// The round's own instances shut down once its session is gone (or after 10 s), unless another round has started.
// The wait holds the host weakly: a subsystem's Shutdown ensures it is the last owner of each interface, and rounds run
// back to back left one wait holding the host while an earlier one destroyed it.
void ShutDownInstances(const IOnlineSessionPtr& Host, const TArray<FName>& Names)
{
	const double Until = FPlatformTime::Seconds() + 10.0;
	const TWeakPtr<IOnlineSession, ESPMode::ThreadSafe> WeakHost = Host;
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakHost, Names, Until](float) {
		if (FPlatformTime::Seconds() < Until)
		{
			const IOnlineSessionPtr Pinned = WeakHost.Pin();
			if (Pinned.IsValid() && Pinned->GetNamedSession(MmSession))
			{
				return true;
			}
		}
		FOnlineSubsystemModule* Module = FModuleManager::GetModulePtr<FOnlineSubsystemModule>(TEXT("OnlineSubsystem"));
		for (const FName& Name : Names)
		{
			if (Module && GMmRounds == 0)
			{
				Module->DestroyOnlineSubsystem(Name);
			}
		}
		return false;
	}), 0.1f);
}

struct FMmRun : TSharedFromThis<FMmRun>
{
	IOnlineSessionPtr Host, Sessions;
	FRound Round;
	FString RoundId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	TMap<FName, FVariantData> Query;
	TSharedPtr<FOnlineSessionSearch> Search;
	FDelegateHandle Created, Found, Destroyed;
	TWeakObjectPtr<UWorld> Game;
	TArray<FName> Instances; // the instances this round made (the searcher, and the host outside Play)
	double Started = 0.0, Deadline = 0.0, JoinSeconds = 0.0;
	bool bDone = false;
	TFunction<void(const FRound&)> Finish;

	void End()
	{
		if (bDone)
		{
			return;
		}
		bDone = true;
		Host->ClearOnCreateSessionCompleteDelegate_Handle(Created);
		Sessions->ClearOnFindSessionsCompleteDelegate_Handle(Found);
		if (Search.IsValid() && Search->SearchState == EOnlineAsyncTaskState::InProgress)
		{
			Sessions->CancelFindSessions();
		}
		if (Host->GetNamedSession(MmSession))
		{
			Host->DestroySession(MmSession);
		}
		--GMmRounds;
		ShutDownInstances(Host, Instances);
		Host.Reset();
		Sessions.Reset();
		Finish(Round);
	}

	void Read(const FOnlineSessionSearchResult& Result)
	{
		Round.bFound = true;
		Round.PingMs = Result.PingInMs;
		Round.OpenSlots = Result.Session.NumOpenPublicConnections;
		for (const TPair<FString, FString>& Each : Round.Attributes)
		{
			const FOnlineSessionSetting* Got = Result.Session.SessionSettings.Settings.Find(FName(*Each.Key));
			if (!Got)
			{
				Round.Missing.Add(Each.Key);
			}
			else if (Got->Data.ToString() != Each.Value)
			{
				Round.Mismatched.Add(FString::Printf(TEXT("%s: %s, came back %s"), *Each.Key, *Each.Value, *Got->Data.ToString()));
			}
		}
		Round.bConnect = Sessions->GetResolvedConnectString(Result, NAME_GamePort, Round.ConnectString) && !Round.ConnectString.IsEmpty();
		FString Port;
		Round.bGamePort = Round.bConnect && Round.ConnectString.Split(TEXT(":"), nullptr, &Port, ESearchCase::IgnoreCase, ESearchDir::FromEnd) && FCString::Atoi(*Port) > 0;
	}

	void OnFound(bool bOk)
	{
		Round.SearchMs = (FPlatformTime::Seconds() - Started) * 1000.0;
		Round.bSearched = bOk;
		const FOnlineSessionSearchResult* Own = nullptr;
		for (const FOnlineSessionSearchResult& Result : Search->SearchResults)
		{
			++Round.Results;
			bool bMatches = true;
			for (const TPair<FName, FVariantData>& Each : Query)
			{
				const FOnlineSessionSetting* Got = Result.Session.SessionSettings.Settings.Find(Each.Key);
				bMatches &= Got && Got->Data == Each.Value;
			}
			Round.ResultsOffQuery += bMatches ? 0 : 1;
			const FOnlineSessionSetting* Id = Result.Session.SessionSettings.Settings.Find(RoundKey);
			if (Id && Id->Data.ToString() == RoundId)
			{
				Read(*(Own = &Result));
			}
		}
		if (!Own || !Round.Join.bAsked || !Round.Join.Error.IsEmpty() || !Round.bGamePort)
		{
			return End();
		}
		// A second player joins the round's own session; the round ends when the join does.
		Deadline = FPlatformTime::Seconds() + JoinSeconds + 5.0;
		RunJoin(Sessions, *Own, Game.Get(), JoinSeconds, Round.Join, [Self = AsShared()] { Self->End(); });
	}

	void OnCreated(FName Name, bool bOk)
	{
		if (Name != MmSession)
		{
			return;
		}
		Round.CreateMs = (FPlatformTime::Seconds() - Started) * 1000.0;
		Round.bCreated = bOk;
		const FNamedOnlineSession* Session = bOk ? Host->GetNamedSession(MmSession) : nullptr;
		Round.OpenSlots = Session ? Session->NumOpenPublicConnections : Round.OpenSlots;
		if (!bOk)
		{
			return End();
		}
		Search = MakeShared<FOnlineSessionSearch>();
		Search->bIsLanQuery = Round.bLan;
		Search->MaxSearchResults = 100;
		for (const TPair<FName, FVariantData>& Each : Query)
		{
			Search->QuerySettings.SearchParams.Add(Each.Key, FOnlineSessionSearchParam(FVariantData(Each.Value), EOnlineComparisonOp::Equals));
		}
		Started = FPlatformTime::Seconds();
		const TWeakPtr<FMmRun> Weak = AsShared();
		Found = Sessions->AddOnFindSessionsCompleteDelegate_Handle(FOnFindSessionsCompleteDelegate::CreateLambda([Weak](bool bFoundOk) {
			if (const TSharedPtr<FMmRun> Run = Weak.Pin())
			{
				Run->OnFound(bFoundOk);
			}
		}));
		if (!Sessions->FindSessions(0, Search.ToSharedRef()))
		{
			Round.bSearched = false;
			End();
		}
	}
};
} // namespace
#endif

bool HandleTestMatchmaking(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
#if MCP_HAS_ONLINE_SESSIONS && !MCP_HAS_ONLINE_WORLD_LOOKUP_CHECKED
	UWorld* Game = nullptr;
	// The engine's own list, walked in place (it used to be copied whole on each call).
	for (int32 Index = 0; GEngine && Index < GEngine->GetWorldContexts().Num(); ++Index)
	{
		const FWorldContext& Context = GEngine->GetWorldContexts()[Index];
		Game = !Game && (Context.WorldType == EWorldType::PIE || Context.WorldType == EWorldType::Game) ? Context.World() : Game;
	}
	IOnlineSubsystem* Subsystem = IOnlineSubsystem::Get();
	if (!Subsystem || !Subsystem->GetSessionInterface().IsValid())
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("No online subsystem with sessions is running (OnlineSubsystem off, or the default service failed to start)."), TEXT("ONLINE_SUBSYSTEM_UNAVAILABLE"));
		return true;
	}
	const TSharedRef<FMmRun> Run = MakeShared<FMmRun>();
	const FString Service = Subsystem->GetSubsystemName().ToString();
	const FName SearchName(*(Service + TEXT(":EngineWireSearch")));
	const FName HostName(*(Service + TEXT(":EngineWireHost")));
	IOnlineSubsystem* HostSubsystem = Game ? Online::GetSubsystem(Game) : IOnlineSubsystem::Get(HostName);
	IOnlineSubsystem* SearchSubsystem = IOnlineSubsystem::Get(SearchName);
	Run->Host = HostSubsystem ? HostSubsystem->GetSessionInterface() : nullptr;
	Run->Sessions = SearchSubsystem ? SearchSubsystem->GetSessionInterface() : nullptr;
	Run->Round.bInGame = Game != nullptr;
	Run->Instances = Game ? TArray<FName>{SearchName} : TArray<FName>{SearchName, HostName};
	if (!Run->Host.IsValid() || !Run->Sessions.IsValid())
	{
		if (GMmRounds == 0)
		{
			ShutDownInstances(nullptr, Run->Instances);
		}
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("A second %s instance (host or searcher) did not start."), *Service), TEXT("ONLINE_SUBSYSTEM_UNAVAILABLE"));
		return true;
	}
	if (Run->Host->GetNamedSession(MmSession))
	{
		Run->Host->DestroySession(MmSession);
	}
	++GMmRounds;
	FRound& Round = Run->Round;
	Round.Subsystem = Subsystem->GetSubsystemName().ToString();
	Run->Game = Game;
	Run->JoinSeconds = AskJoin(Payload, Game != nullptr, Round.Join);
	FOnlineSessionSettings Settings;
	AskRound(Payload, Run->RoundId, Round, Settings, Run->Query);
	TWeakObjectPtr<UEngineWireSubsystem> Owner(&Bridge);
	Run->Finish = [Owner, Socket, RequestId](const FRound& Done) {
		if (UEngineWireSubsystem* Self = Owner.Get())
		{
			// The round ends in an online delegate or the ticker, after the dispatch: answered inside the request's brackets
			// again (principal, change watch, undo block, journal), which a reply sent straight from there would skip.
			Self->RunLatentReply(RequestId, TEXT("manage_networking test_matchmaking"), [Self, Socket, RequestId, Done]() {
				const TSharedPtr<FJsonObject> Result = Verify(Done);
				Self->SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Matchmaking round on %s (%s, %d results): %s."), *Done.Subsystem,
					Done.bFound ? TEXT("found") : TEXT("not found"), Done.Results, *Result->GetStringField(TEXT("verdict"))), Result);
			});
		}
	};
	Run->Deadline = FPlatformTime::Seconds() + FMath::Clamp(GetJsonNumberField(Payload, TEXT("timeoutSeconds"), 15.0), 1.0, 120.0);
	const TWeakPtr<FMmRun> Weak = Run;
	Run->Created = Run->Host->AddOnCreateSessionCompleteDelegate_Handle(FOnCreateSessionCompleteDelegate::CreateLambda([Weak](FName Name, bool bOk) {
		if (const TSharedPtr<FMmRun> Pinned = Weak.Pin())
		{
			Pinned->OnCreated(Name, bOk);
		}
	}));
	// The run lives until it ends or times out: the ticker holds it.
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Run](float) {
		if (!Run->bDone && FPlatformTime::Seconds() > Run->Deadline)
		{
			Run->Round.bTimedOut = true;
			Run->End();
		}
		return !Run->bDone;
	}), 0.1f);
	Run->Started = FPlatformTime::Seconds();
	if (!Run->Host->CreateSession(0, MmSession, Settings) && !Run->bDone)
	{
		Run->End();
	}
	return true;
#else
	// An older engine takes every named online instance in the editor for a Play world's context, and the first port
	// lookup asserts (GetWorldForOnline): the searcher instance beside the host cannot run in that editor.
	Bridge.SendAutomationError(Socket, RequestId, MCP_HAS_ONLINE_SESSIONS ? TEXT("This engine's online subsystem takes every named instance in the editor for a Play world, so a host and a searcher cannot run side by side here: test matchmaking on a newer engine or between two standalone games.") : TEXT("EngineWire was built without the OnlineSubsystem plugin (off in this project): enable it and rebuild."), MCP_HAS_ONLINE_SESSIONS ? TEXT("ONLINE_INSTANCES_UNSUPPORTED") : TEXT("ONLINE_SUBSYSTEM_UNAVAILABLE"));
	return true;
#endif
}
} // namespace McpMatchmaking
