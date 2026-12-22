#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Domains/AudioAuthoring/McpAudioAuthoringPrivate.h"
#include "Domains/AudioAuthoring/MetaSound/McpMetaSoundRegister.h"
#include "Foundation/McpOwnTransaction.h"

// The asset a call edits when its handler records no undo step: a MetaSound (its whole graph is one property of it), a
// Sound Cue, a mix, an attenuation, a dialogue wave or an effect chain. Undo took back the call before such an edit.
// Not one still to be made, a read, or the edits that keep a step of their own (a sound class's, and those that name
// their sounds with soundPath).
static UObject* SubjectOfHandedStep(const FString& SubAction, const TSharedPtr<FJsonObject>& Params)
{
	for (const TCHAR* Prefix : {TEXT("create_"), TEXT("get_"), TEXT("list_"), TEXT("measure_"), TEXT("set_class_")})
	{
		if (SubAction.StartsWith(Prefix)) { return nullptr; }
	}
	const FString AssetPath = GetJsonStringField(Params, TEXT("assetPath"), TEXT(""));
	return AssetPath.IsEmpty() ? nullptr
		: LoadObject<UObject>(nullptr, *McpAudioAuthoring::NormalizeAudioPath(AssetPath), nullptr, LOAD_NoWarn | LOAD_Quiet);
}

static TSharedPtr<FJsonObject> HandleAudioAuthoringRequest(const TSharedPtr<FJsonObject>& Params)
{
	TSharedPtr<FJsonObject> Response = McpHandlerUtils::CreateResultObject();
	FString SubAction = GetJsonStringField(Params, TEXT("subAction"), TEXT(""));

	using namespace McpAudioAuthoring;
	const FMcpOwnTransaction::FHandOver Step(FText::FromString(TEXT("Audio: ") + SubAction), SubjectOfHandedStep(SubAction, Params));
	if (TSharedPtr<FJsonObject> Result = HandleSoundCueAssetActions(SubAction, Params, Response)) { return Result; }
	if (TSharedPtr<FJsonObject> Result = HandleSoundCueNodeActions(SubAction, Params, Response)) { return Result; }
	if (TSharedPtr<FJsonObject> Result = HandleSoundCueDopplerAction(SubAction, Params, Response)) { return Result; }
	if (TSharedPtr<FJsonObject> Result = HandleMetaSoundAssetActions(SubAction, Params, Response)) { return Result; }
	// Graph edits: a batch, nodes and links, inputs, outputs and literals, removals.
	TSharedPtr<FJsonObject> Edited = HandleMetaSoundBatchAction(SubAction, Params, Response);
	if (!Edited) { Edited = HandleMetaSoundNodeActions(SubAction, Params, Response); }
	if (!Edited) { Edited = HandleMetaSoundInterfaceActions(SubAction, Params, Response); }
	if (!Edited) { Edited = HandleMetaSoundGraphEditActions(SubAction, Params, Response); }
	if (Edited)
	{
		FMcpOwnTransaction::EndHanded(); // what registering changes in the sound is no part of the edit
		const FString AssetPath = NormalizeAudioPath(GetJsonStringField(Params, TEXT("assetPath"), TEXT("")));
		RegisterMetaSoundGraph(AssetPath.IsEmpty() ? nullptr : FindObject<UObject>(nullptr, *AssetPath));
		return Edited;
	}
	if (TSharedPtr<FJsonObject> Result = HandleMetaSoundGraphReadAction(SubAction, Params, Response)) { return Result; }
	if (TSharedPtr<FJsonObject> Result = HandleSoundClassActions(SubAction, Params, Response)) { return Result; }
	if (TSharedPtr<FJsonObject> Result = HandleSoundMixActions(SubAction, Params, Response)) { return Result; }
	if (TSharedPtr<FJsonObject> Result = HandleSoundMixEqActions(SubAction, Params, Response)) { return Result; }
	if (TSharedPtr<FJsonObject> Result = HandleAttenuationActions(SubAction, Params, Response)) { return Result; }
	if (TSharedPtr<FJsonObject> Result = HandleDialogueActions(SubAction, Params, Response)) { return Result; }
	if (TSharedPtr<FJsonObject> Result = HandleEffectActions(SubAction, Params, Response)) { return Result; }
	if (TSharedPtr<FJsonObject> Result = HandleAudioInfoActions(SubAction, Params, Response)) { return Result; }
	if (TSharedPtr<FJsonObject> Result = HandleLoudnessActions(SubAction, Params, Response)) { return Result; }
	if (TSharedPtr<FJsonObject> Result = HandleSubtitleActions(SubAction, Params, Response)) { return Result; }
	if (TSharedPtr<FJsonObject> Result = HandleLoopingActions(SubAction, Params, Response)) { return Result; }

	return McpHandlerUtils::BuildErrorResponse(TEXT("UNKNOWN_ACTION"), FString::Printf(TEXT("Unknown audio authoring action: %s"), *SubAction));
}

bool UEngineWireSubsystem::HandleManageAudioAuthoringAction(
	const FString& RequestId,
	const FString& Action,
	const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
	FString LowerAction = Action.ToLower();
	if (!LowerAction.StartsWith(TEXT("manage_audio_authoring")))
	{
		return false;
	}

	if (!Payload.IsValid())
	{
		SendAutomationError(RequestingSocket, RequestId, TEXT("Audio authoring payload missing"), TEXT("INVALID_PAYLOAD"));
		return true;
	}

	TSharedPtr<FJsonObject> Response = HandleAudioAuthoringRequest(Payload);

	if (Response.IsValid())
	{
		bool bSuccess = Response->HasField(TEXT("success")) && GetJsonBoolField(Response, TEXT("success"));
		FString Message = GetJsonStringField(Response, TEXT("message"), TEXT("Operation complete"));
		FString ErrorCode = GetJsonStringField(Response, TEXT("code"), TEXT(""));

		if (bSuccess)
		{
			SendAutomationResponse(RequestingSocket, RequestId, true, Message, Response);
		}
		else
		{
			FString ErrorMsg = Response->HasField(TEXT("error")) ? GetJsonStringField(Response, TEXT("error")) : Message.Len() > 0 ? Message : TEXT("Unknown error");
			// Preserve diagnostic payload fields handlers attach to failures
			// (e.g. availableNodes/availableInputs); SendAutomationError would
			// discard the whole response object. Envelope fields keep the same
			// shape: message = human text, error = code.
			TSharedPtr<FJsonObject> Details = MakeShared<FJsonObject>();
			for (const auto& Pair : Response->Values)
			{
				const FString Key = McpJsonKey(Pair.Key);
				if (Key == TEXT("success") || Key == TEXT("error") ||
					Key == TEXT("code") || Key == TEXT("message") || Key == TEXT("type") ||
					Key == TEXT("requestId") || Key == TEXT("data") || Key == TEXT("result"))
				{
					continue;
				}
				Details->SetField(Key, Pair.Value);
			}
			if (Details->Values.Num() > 0)
			{
				SendAutomationResponse(RequestingSocket, RequestId, false, ErrorMsg, Details,
					ErrorCode.IsEmpty() ? TEXT("AUTOMATION_ERROR") : ErrorCode);
			}
			else
			{
				SendAutomationError(RequestingSocket, RequestId, ErrorMsg, ErrorCode);
			}
		}
	}
	else
	{
		SendAutomationError(RequestingSocket, RequestId, TEXT("Failed to process audio authoring request"), TEXT("PROCESS_FAILED"));
	}

	return true;
}
