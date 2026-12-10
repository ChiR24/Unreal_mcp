// Copyright (c) 2025 EngineWire Contributors
//
// The ask of a matchmaking round: the session a host creates and the query a searcher sends, read from the payload.

#include "Matchmaking/McpMatchmakingAsk.h"

#if MCP_HAS_ONLINE_SESSIONS
#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

namespace McpMatchmaking
{
const FName RoundKey(TEXT("ENGINEWIRE_ROUND"));

namespace
{
// A whole number that fits is an int32 setting (as games advertise counts and modes), else a double, bool or string.
FVariantData MmValue(const TSharedPtr<FJsonValue>& Json)
{
	FVariantData Out;
	double Number = 0.0;
	if (Json->Type == EJson::Number && Json->TryGetNumber(Number) && Number == FMath::FloorToDouble(Number) && FMath::Abs(Number) < 2147483647.0)
	{
		Out.SetValue(static_cast<int32>(Number));
	}
	else if (Json->Type == EJson::Number)
	{
		Out.SetValue(Json->AsNumber());
	}
	else if (Json->Type == EJson::Boolean)
	{
		Out.SetValue(Json->AsBool());
	}
	else
	{
		Out.SetValue(Json->AsString());
	}
	return Out;
}
} // namespace

void AskRound(const TSharedPtr<FJsonObject>& Payload, const FString& RoundId, FRound& Round, FOnlineSessionSettings& Settings, TMap<FName, FVariantData>& Query)
{
	Round.MaxPlayers = static_cast<int32>(GetJsonNumberField(Payload, TEXT("maxPlayers"), 4));
	Round.bLan = GetJsonBoolField(Payload, TEXT("lan"), Round.Subsystem == TEXT("NULL"));
	Round.bAdvertise = GetJsonBoolField(Payload, TEXT("advertise"), true);
	Round.bJoinInProgress = GetJsonBoolField(Payload, TEXT("joinInProgress"), true);
	Payload->TryGetStringArrayField(TEXT("hiddenAttributes"), Round.Hidden);

	Settings.NumPublicConnections = FMath::Max(Round.MaxPlayers, 0);
	Settings.bShouldAdvertise = Round.bAdvertise;
	Settings.bIsLANMatch = Round.bLan;
	Settings.bAllowJoinInProgress = Round.bJoinInProgress;
	Settings.bUsesPresence = false;
	Settings.Set(RoundKey, RoundId, EOnlineDataAdvertisementType::ViaOnlineServiceAndPing);
	const TSharedPtr<FJsonObject>* Attributes = nullptr;
	if (Payload->TryGetObjectField(TEXT("attributes"), Attributes))
	{
		for (const auto& Each : (*Attributes)->Values)
		{
			const FString Key(*Each.Key);
			const FVariantData Value = MmValue(Each.Value);
			Settings.Settings.Add(FName(*Key), FOnlineSessionSetting(Value, Round.Hidden.Contains(Key) ? EOnlineDataAdvertisementType::DontAdvertise : EOnlineDataAdvertisementType::ViaOnlineServiceAndPing));
			Round.Attributes.Add(Key, Value.ToString());
			Query.Add(FName(*Key), Value);
		}
	}
	const TSharedPtr<FJsonObject>* Asked = nullptr;
	if (Payload->TryGetObjectField(TEXT("query"), Asked))
	{
		Query.Reset();
		for (const auto& Each : (*Asked)->Values)
		{
			Query.Add(FName(*FString(*Each.Key)), MmValue(Each.Value));
		}
	}
}
} // namespace McpMatchmaking
#endif
