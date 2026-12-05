// Copyright (c) 2025 EngineWire Contributors
//
// verify_lag_compensation: the request, and the payload reading it shares with configure_lag_compensation
// (McpLagCompConfigure.cpp).

#include "LagComp/McpLagComp.h"

#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

namespace McpLagComp
{
TArray<FString> LagStrings(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field)
{
	TArray<FString> Out;
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (Payload->TryGetArrayField(Field, Values))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Values)
		{
			Out.Add(Value->AsString());
		}
	}
	return Out;
}

FFacts LagRead(const TSharedPtr<FJsonObject>& Payload)
{
	const TArray<FString> Paths = Payload->HasField(TEXT("paths")) ? LagStrings(Payload, TEXT("paths")) : TArray<FString>{TEXT("/Game")};
	FFacts Facts = ReadFacts(Paths, LagStrings(Payload, TEXT("classPaths")), GetJsonNumberField(Payload, TEXT("targetLatencyMs"), -1.0));
	Facts.JitterMs = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("jitterMs"), 0.0));
	Facts.LossBurst = FMath::Max(0, static_cast<int32>(GetJsonNumberField(Payload, TEXT("lossBurst"), 0.0)));
	Facts.bInOrder = GetJsonBoolField(Payload, TEXT("inOrder"), false);
	return Facts;
}

bool HandleVerifyLagCompensation(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const TSharedPtr<FJsonObject> Result = Verify(LagRead(Payload));
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Lag compensation checked (prediction %s, %d frames of history, %d replicated physics actors): %s."),
		Result->GetBoolField(TEXT("physicsPrediction")) ? TEXT("on") : TEXT("off"), static_cast<int32>(Result->GetNumberField(TEXT("historyFrames"))),
		Result->GetArrayField(TEXT("physicsActors")).Num(), *Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
} // namespace McpLagComp
