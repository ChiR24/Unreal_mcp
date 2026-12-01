// Copyright (c) 2025 EngineWire Contributors
//
// build_environment verify_water: the level's water read (McpWaterScene) and judged (McpWaterChecks, McpWaterFloaters).

#include "Water/McpWaterVerify.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"
#include "HAL/PlatformTime.h"

namespace McpWaterVerify
{
bool HandleVerifyWater(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const double Began = FPlatformTime::Seconds();
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	McpWater::FScene Scene;
	if (!World)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("No editor level is open."), TEXT("NO_WORLD"));
		return true;
	}
	McpWater::Read(World, Scene);
	FOptions Options;
	Options.SampleCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("sampleCm"), 200.0), 25.0, 5000.0);
	Options.UphillToleranceCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("uphillToleranceCm"), 5.0), 0.0, 1000.0);
	const TArray<TSharedPtr<FJsonValue>>* Names = nullptr;
	if (Payload->TryGetArrayField(TEXT("actors"), Names))
	{
		for (const TSharedPtr<FJsonValue>& Name : *Names)
		{
			AActor* Actor = FindActorByNameInWorldForMcp(World, Name->AsString(), false);
			if (!Actor)
			{
				Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("actors names '%s', which is no actor in the level."), *Name->AsString()), TEXT("ACTOR_NOT_FOUND"));
				return true;
			}
			Options.Only.Add(Actor);
		}
	}
	const FVerdict Verdict = Judge(World, Scene, Options);
	const TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
	const TCHAR* Word = Verdict.Checked == 0 ? TEXT("no_water") : Verdict.Problems ? TEXT("problems") : TEXT("ok");
	Result->SetStringField(TEXT("verdict"), Word);
	Result->SetNumberField(TEXT("problems"), Verdict.Problems);
	Result->SetArrayField(TEXT("bodies"), Verdict.Bodies);
	Result->SetArrayField(TEXT("floaters"), Verdict.Floaters);
	Result->SetNumberField(TEXT("zones"), Scene.Zones.Num());
	Result->SetNumberField(TEXT("ms"), FMath::RoundToDouble((FPlatformTime::Seconds() - Began) * 1000.0));
	FString Message;
	if (Verdict.Checked == 0)
	{
		Message = Options.Only.Num() ? TEXT("None of the actors named is a water body or has a buoyancy component.")
			: TEXT("The level has no water bodies and nothing floated by buoyancy.");
	}
	else if (Verdict.Problems == 0)
	{
		Message = FString::Printf(TEXT("%d water bod%s and %d floater(s) checked: no problems."), Verdict.Bodies.Num(), Verdict.Bodies.Num() == 1 ? TEXT("y") : TEXT("ies"), Verdict.Floaters.Num());
	}
	else
	{
		Message = FString::Printf(TEXT("%d problem(s) in %d water bod%s and %d floater(s): %s."), Verdict.Problems, Verdict.Bodies.Num(), Verdict.Bodies.Num() == 1 ? TEXT("y") : TEXT("ies"),
			Verdict.Floaters.Num(), *FString::Join(Verdict.Summary, TEXT(", ")));
	}
	Bridge.SendAutomationResponse(Socket, RequestId, true, Message, Result);
	return true;
}
} // namespace McpWaterVerify
