// Copyright (c) 2025 EngineWire Contributors
//
// The join half of a matchmaking round: the session joined through the online subsystem, then a real client process
// travelling to the address it resolves, watched from the host game's net driver.

#include "Matchmaking/McpMatchmakingJoin.h"

#if MCP_HAS_ONLINE_SESSIONS
#include "Containers/Ticker.h"
#include "Algo/AllOf.h"
#include "Dom/JsonObject.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "OnlineSessionSettings.h"

namespace McpMatchmaking
{
namespace
{
const FName MmJoinName(TEXT("EngineWireMatchmakingJoin"));
// How long a logged-in client is watched before replication is judged.
constexpr double MmSettleSeconds = 3.0;

struct FMmJoin : TSharedFromThis<FMmJoin>
{
	IOnlineSessionPtr Sessions;
	TWeakObjectPtr<UWorld> Game;
	FJoin* Out = nullptr;
	TFunction<void()> Done;
	FDelegateHandle Joined;
	FProcHandle Client;
	FString LogPath;
	TSet<TWeakObjectPtr<UNetConnection>> Before;
	TWeakObjectPtr<UNetConnection> Connection;
	double Started = 0.0, Deadline = 0.0, LoggedInAt = 0.0;
	int32 PacketsAtLogin = 0;
	bool bEnded = false;

	void End()
	{
		if (bEnded)
		{
			return;
		}
		bEnded = true;
		Sessions->ClearOnJoinSessionCompleteDelegate_Handle(Joined);
		if (Client.IsValid())
		{
			if (FPlatformProcess::IsProcRunning(Client))
			{
				FPlatformProcess::TerminateProc(Client, true);
			}
			FPlatformProcess::CloseProc(Client);
		}
		// What the client's net and online logs said about its connection, for a failure's reason (or the welcome when it worked).
		TArray<FString> Lines;
		if (!LogPath.IsEmpty() && FFileHelper::LoadFileToStringArray(Lines, *LogPath))
		{
			for (const FString& Line : Lines)
			{
				const bool bNet = Line.Contains(TEXT("LogNet:")) || Line.Contains(TEXT("LogOnline"));
				if (Out->ClientLog.Num() < 8 && bNet && (Line.Contains(TEXT("Welcomed by server")) || Line.Contains(TEXT("Failure")) || Line.Contains(TEXT("Browse:")) || Line.Contains(TEXT("Error"))))
				{
					Out->ClientLog.Add(Line.Right(240));
				}
			}
		}
		if (Sessions->GetNamedSession(MmJoinName))
		{
			Sessions->DestroySession(MmJoinName);
		}
		// Done ends the round, which shuts the searcher instance down; its Shutdown ensures it holds the last reference
		// to its session interface, and this join lives on in its ticker until that ticker's next fire.
		Sessions.Reset();
		Done();
	}

	void Launch()
	{
		const FString Project = FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath());
		LogPath = FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir() / TEXT("EngineWireMatchClient.log"));
		// The connect string comes from the online service: only an address (host:port, an IPv6 [..]:port, or a
		// subsystem address such as EOS:<id>:GameNetDriver:<channel>) goes on the client's command line, quoted.
		const bool bAddress = !Out->ConnectString.IsEmpty() && Out->ConnectString.Len() < 512 && !Out->ConnectString.StartsWith(TEXT("-"))
			&& Algo::AllOf(Out->ConnectString, [](TCHAR Each) { return FChar::IsAlnum(Each) || Each == TEXT('.') || Each == TEXT(':') || Each == TEXT('-') || Each == TEXT('_') || Each == TEXT('[') || Each == TEXT(']'); });
		if (!bAddress)
		{
			Out->Error = FString::Printf(TEXT("the session's connect string '%s' is no address, so no client was started"), *Out->ConnectString.Left(128));
			End();
			return;
		}
		const FString Params = FString::Printf(TEXT("\"%s\" \"%s\" -game -nullrhi -nosound -nosplash -unattended -log -abslog=\"%s\""), *Project, *Out->ConnectString, *LogPath);
		Client = FPlatformProcess::CreateProc(FPlatformProcess::ExecutablePath(), *Params, true, true, true, nullptr, 0, nullptr, nullptr);
		Out->bLaunched = Client.IsValid();
		if (!Out->bLaunched)
		{
			Out->Error = TEXT("the client process did not start");
			End();
		}
	}

	void OnJoined(FName Name, EOnJoinSessionCompleteResult::Type Result)
	{
		if (Name != MmJoinName || bEnded)
		{
			return;
		}
		Out->JoinResult = LexToString(Result);
		Out->bJoined = Result == EOnJoinSessionCompleteResult::Success;
		if (!Out->bJoined || !Sessions->GetResolvedConnectString(MmJoinName, Out->ConnectString, NAME_GamePort) || Out->ConnectString.IsEmpty())
		{
			Out->Error = Out->bJoined ? TEXT("the joined session resolves to no address") : TEXT("the join was refused");
			return End();
		}
		Launch();
	}

	// The host's view of the client, each tick: its connection, its login, then replication.
	bool Tick()
	{
		if (bEnded)
		{
			return false;
		}
		UNetDriver* Driver = Game.IsValid() ? Game->GetNetDriver() : nullptr;
		if (!Driver)
		{
			Out->Error = TEXT("the host game has no net driver: it is not a listen server");
			End();
			return false;
		}
		for (UNetConnection* Each : Driver->ClientConnections)
		{
			if (Each && !Connection.IsValid() && !Before.Contains(Each))
			{
				Connection = Each;
				Out->bConnected = true;
				Out->ClientAddress = Each->LowLevelGetRemoteAddress(true);
			}
		}
		UNetConnection* Conn = Connection.Get();
		if (Conn && !Out->bLoggedIn && Conn->PlayerController)
		{
			Out->bLoggedIn = true;
			Out->LoginMs = (FPlatformTime::Seconds() - Started) * 1000.0;
			LoggedInAt = FPlatformTime::Seconds();
			PacketsAtLogin = Conn->InTotalPackets;
		}
		if (Conn && Out->bLoggedIn && FPlatformTime::Seconds() - LoggedInAt >= MmSettleSeconds)
		{
			Out->ActorChannels = Conn->ActorChannelsNum();
			Out->PacketsFromClient = Conn->InTotalPackets - PacketsAtLogin;
			const APlayerController* Controller = Conn->PlayerController;
			// A game mode may give the player no pawn (a spectator start, a menu map): the acknowledgement is then not
			// asked for, and replication is judged on channels and packets.
			Out->bPawnGiven = Controller && Controller->GetPawn();
			Out->bPawnAcknowledged = Out->bPawnGiven && Controller->AcknowledgedPawn == Controller->GetPawn();
			if (Out->bPawnAcknowledged || FPlatformTime::Seconds() - LoggedInAt >= MmSettleSeconds * 3.0)
			{
				End();
				return false;
			}
		}
		if (Client.IsValid() && !FPlatformProcess::IsProcRunning(Client))
		{
			int32 Code = 0;
			FPlatformProcess::GetProcReturnCode(Client, &Code);
			Out->Error = FString::Printf(TEXT("the client process exited (code %d)"), Code);
			End();
			return false;
		}
		if (FPlatformTime::Seconds() > Deadline)
		{
			Out->Error = Out->bLaunched ? TEXT("the client did not get in before the time limit") : TEXT("the join did not finish before the time limit");
			End();
			return false;
		}
		return true;
	}
};
} // namespace

double AskJoin(const TSharedPtr<FJsonObject>& Payload, bool bInGame, FJoin& Out)
{
	Out.bAsked = GetJsonBoolField(Payload, TEXT("join"), false);
	Out.Error = Out.bAsked && !bInGame ? TEXT("a join needs Play, with the game hosting as a listen server") : FString();
	return FMath::Clamp(GetJsonNumberField(Payload, TEXT("joinTimeoutSeconds"), 240.0), 10.0, 600.0);
}

void RunJoin(IOnlineSessionPtr Sessions, const FOnlineSessionSearchResult& Result, UWorld* Game, double Seconds, FJoin& Out, TFunction<void()> Done)
{
	const TSharedRef<FMmJoin> Join = MakeShared<FMmJoin>();
	Join->Sessions = Sessions;
	Join->Game = Game;
	Join->Out = &Out;
	Join->Done = MoveTemp(Done);
	Join->Started = FPlatformTime::Seconds();
	Join->Deadline = Join->Started + Seconds;
	if (UNetDriver* Driver = Game ? Game->GetNetDriver() : nullptr)
	{
		for (UNetConnection* Each : Driver->ClientConnections)
		{
			Join->Before.Add(Each);
		}
	}
	if (Sessions->GetNamedSession(MmJoinName))
	{
		Sessions->DestroySession(MmJoinName);
	}
	const TWeakPtr<FMmJoin> Weak = Join;
	Join->Joined = Sessions->AddOnJoinSessionCompleteDelegate_Handle(FOnJoinSessionCompleteDelegate::CreateLambda([Weak](FName Name, EOnJoinSessionCompleteResult::Type Joined) {
		if (const TSharedPtr<FMmJoin> Pinned = Weak.Pin())
		{
			Pinned->OnJoined(Name, Joined);
		}
	}));
	// The join lives until it ends: the ticker holds it.
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Join](float) { return Join->Tick(); }), 0.1f);
	if (!Sessions->JoinSession(0, MmJoinName, Result) && !Join->bEnded)
	{
		Out.JoinResult = TEXT("UnknownError");
		Out.Error = TEXT("JoinSession refused to start");
		Join->End();
	}
}
} // namespace McpMatchmaking
#endif
