// Copyright (c) 2025 EngineWire Contributors
//
// A matchmaking round turned into problems and notes.

#include "Matchmaking/McpMatchmaking.h"

#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"

namespace McpMatchmaking
{
FString NotJoinableReason(const FRound& Round)
{
	if (!Round.bAdvertise && !Round.bLan)
	{
		return TEXT("not advertised (bShouldAdvertise off, not a LAN match)");
	}
	if (Round.OpenSlots == 0 || Round.MaxPlayers <= 0)
	{
		return TEXT("no open public slot (NumPublicConnections is 0)");
	}
	return FString();
}

TSharedPtr<FJsonObject> Verify(const FRound& Round)
{
	TArray<TSharedPtr<FJsonValue>> Problems, Notes;
	const FString Reason = NotJoinableReason(Round);
	McpFindings::Finding(Problems, TEXT("create_failed"), Round.bCreated ? 0 : 1, TEXT("The subsystem refused to create the session: no player can find it."));
	McpFindings::Finding(Problems, TEXT("search_failed"), Round.bCreated && !Round.bSearched ? 1 : 0, TEXT("The search failed or did not finish: players get no results."));
	McpFindings::Finding(Problems, TEXT("not_joinable"), Round.bCreated && !Reason.IsEmpty() ? 1 : 0, TEXT("The session is not listed to searchers: ") + Reason + TEXT("."));
	McpFindings::Finding(Problems, TEXT("not_found"), Round.bSearched && Reason.IsEmpty() && !Round.bFound ? 1 : 0,
		TEXT("A search for the session's own attributes did not return it: players matching it never see it."));
	McpFindings::Finding(Problems, TEXT("attribute_not_advertised"), Round.bFound ? Round.Missing.Num() : 0,
		TEXT("Attributes that do not reach searchers (DontAdvertise, or dropped by the subsystem): a search cannot match on them."), Round.Missing);
	McpFindings::Finding(Problems, TEXT("attribute_mismatch"), Round.bFound ? Round.Mismatched.Num() : 0, TEXT("Attributes that came back with another value than the host set."), Round.Mismatched);
	McpFindings::Finding(Problems, TEXT("no_connect_string"), Round.bFound && !Round.bConnect ? 1 : 0, TEXT("The found session gives no address to travel to: a player cannot join it."));
	McpFindings::Finding(Problems, TEXT("no_game_port"), Round.bConnect && !Round.bGamePort ? 1 : 0, Round.bInGame
		? TEXT("The session advertises no game port: the game hosting it runs no listen or dedicated server, so a player resolving it has nowhere to connect. Host as a listen server (open the map with ?listen).")
		: TEXT("The session advertises no game port: no game is running to listen (the editor hosted it). Run the round in Play with the game hosting as a listen server."));
	const FJoin& Join = Round.Join;
	TArray<FString> Why = Join.ClientLog;
	Why.Insert(Join.Error, 0);
	Why.Remove(FString());
	McpFindings::Finding(Problems, TEXT("join_failed"), Join.bAsked && !Join.bLaunched && (!Join.Error.IsEmpty() || (Round.bGamePort && !Join.bJoined)) ? 1 : 0,
		TEXT("The second player could not join: the session interface refused the join, resolved no address, or the client did not start."), Why);
	McpFindings::Finding(Problems, TEXT("client_not_connected"), Join.bLaunched && !Join.bConnected ? 1 : 0,
		TEXT("The client travelled to the session's address but the host's net driver never saw its connection: the address or port is not the listen server's, or a firewall drops it."), Why);
	McpFindings::Finding(Problems, TEXT("client_not_logged_in"), Join.bConnected && !Join.bLoggedIn ? 1 : 0,
		TEXT("The client connected but never logged in (no PlayerController): the game mode refused it (PreLogin, a full server) or the handshake failed."), Why);
	McpFindings::Finding(Problems, TEXT("not_replicating"), Join.bLoggedIn && (Join.ActorChannels == 0 || Join.PacketsFromClient == 0 || (Join.bPawnGiven && !Join.bPawnAcknowledged)) ? 1 : 0,
		TEXT("The client logged in but replication did not make the round trip: no actor channels open to it, no packets from it, or it never acknowledged the pawn the server gave it (a game mode that gives no pawn is judged on channels and packets)."), Why);
	McpFindings::Finding(Notes, TEXT("query_filters_ignored"), Round.ResultsOffQuery > 0 ? Round.ResultsOffQuery : 0,
		TEXT("Results that do not match the query came back: this subsystem does not apply query settings, so the game must filter results itself."));
	McpFindings::Finding(Notes, TEXT("lan_only"), Round.Subsystem == TEXT("NULL") ? 1 : 0, TEXT("The Null subsystem finds LAN sessions only (a broadcast beacon); online matchmaking needs a platform service (EOS, Steam)."));
	McpFindings::Finding(Notes, TEXT("timed_out"), Round.bTimedOut ? 1 : 0, TEXT("The round stopped at its time limit."));
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	Out->SetStringField(TEXT("subsystem"), Round.Subsystem);
	Out->SetBoolField(TEXT("created"), Round.bCreated);
	Out->SetBoolField(TEXT("found"), Round.bFound);
	Out->SetNumberField(TEXT("results"), Round.Results);
	Out->SetNumberField(TEXT("openSlots"), Round.OpenSlots);
	Out->SetNumberField(TEXT("pingMs"), Round.PingMs);
	Out->SetNumberField(TEXT("createMs"), McpFindings::Round(Round.CreateMs, 0.1));
	Out->SetNumberField(TEXT("searchMs"), McpFindings::Round(Round.SearchMs, 0.1));
	Out->SetStringField(TEXT("connectString"), Round.ConnectString);
	Out->SetBoolField(TEXT("hostedByGame"), Round.bInGame);
	if (Join.bAsked || !Join.Error.IsEmpty())
	{
		const TSharedPtr<FJsonObject> J = MakeShared<FJsonObject>();
		J->SetBoolField(TEXT("joined"), Join.bJoined);
		J->SetStringField(TEXT("joinResult"), Join.JoinResult);
		J->SetStringField(TEXT("connectString"), Join.ConnectString);
		J->SetBoolField(TEXT("clientLaunched"), Join.bLaunched);
		J->SetBoolField(TEXT("connected"), Join.bConnected);
		J->SetStringField(TEXT("clientAddress"), Join.ClientAddress);
		J->SetBoolField(TEXT("loggedIn"), Join.bLoggedIn);
		J->SetNumberField(TEXT("loginMs"), McpFindings::Round(Join.LoginMs, 1.0));
		J->SetNumberField(TEXT("actorChannels"), Join.ActorChannels);
		J->SetNumberField(TEXT("packetsFromClient"), Join.PacketsFromClient);
		J->SetBoolField(TEXT("pawnGiven"), Join.bPawnGiven);
		J->SetBoolField(TEXT("pawnAcknowledged"), Join.bPawnAcknowledged);
		J->SetStringField(TEXT("error"), Join.Error);
		TArray<TSharedPtr<FJsonValue>> Log;
		for (const FString& Line : Join.ClientLog)
		{
			Log.Add(MakeShared<FJsonValueString>(Line));
		}
		J->SetArrayField(TEXT("clientLog"), Log);
		Out->SetObjectField(TEXT("join"), J);
	}
	return Out;
}
} // namespace McpMatchmaking
