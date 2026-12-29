// Copyright (c) 2025 EngineWire Contributors
#pragma once

// The facial actions' shared request handling: the payload's limits, voice and rig, the new sequence an edit writes
// (beside its source, never over it, made unique), and the answer with the checks run on what was written.

#include "Facial/McpFacial.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "AssetToolsModule.h"
#include "Dom/JsonObject.h"
#include "Domains/Animation/Assets/McpAnimProceduralTracks.h"
#include "Editor.h"
#include "EditorAssetLibrary.h"
#include "Safety/McpSafeOperations.h"
#include "EngineWireSubsystem.h"
#include "Engine/SkeletalMesh.h"
#include "Factories/AnimSequenceFactory.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Misc/PackageName.h"
#include "Sound/SoundWave.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetToolsCreate.h"

namespace McpFacial
{
// Stands for one request: the error it was refused with, else what it built.
struct FRequest
{
	UEngineWireSubsystem& Bridge;
	const FString& RequestId;
	const TSharedPtr<FJsonObject>& Payload;
	TSharedPtr<FMcpBridgeWebSocket> Socket;

	bool Fail(const FString& Text, const TCHAR* Code) const
	{
		Bridge.SendAutomationError(Socket, RequestId, Text, Code);
		return true;
	}
	TArray<FString> Strings(const TCHAR* Field) const
	{
		TArray<FString> Out;
		for (const TSharedPtr<FJsonValue>& Value : Payload->HasTypedField<EJson::Array>(Field) ? Payload->GetArrayField(Field) : TArray<TSharedPtr<FJsonValue>>())
		{
			Out.Add(Value->AsString());
		}
		return Out;
	}
	FLimits Limits() const
	{
		FLimits Out;
		Out.Min = static_cast<float>(GetJsonNumberField(Payload, TEXT("minWeight"), Out.Min));
		Out.Max = static_cast<float>(GetJsonNumberField(Payload, TEXT("maxWeight"), Out.Max));
		Out.SpikeJump = FMath::Max(1e-3f, static_cast<float>(GetJsonNumberField(Payload, TEXT("spikeJump"), Out.SpikeJump))); // 0 or less made every extremum a spike
		Out.DropoutFrames = FMath::Max(1, static_cast<int32>(GetJsonNumberField(Payload, TEXT("dropoutFrames"), Out.DropoutFrames)));
		Out.MaxLagMs = GetJsonNumberField(Payload, TEXT("maxLagMs"), Out.MaxLagMs);
		Out.MouthCurves = Strings(TEXT("mouthCurves"));
		return Out;
	}
	// The voice at soundPath heard over Frames frames; false (answered) when it was asked for and cannot be heard.
	bool Voice(double FrameRate, int32 Frames, FVoice& Out, bool& bHas) const
	{
		const FString Path = GetJsonStringField(Payload, TEXT("soundPath"));
		bHas = !Path.IsEmpty();
		const USoundWave* Sound = bHas ? Cast<USoundWave>(McpLoadAsset(Path)) : nullptr;
		const FString Error = Sound ? ReadVoice(*Sound, FrameRate, Frames, Out) : FString();
		if (bHas && (!Sound || !Error.IsEmpty()))
		{
			Fail(Sound ? Error : FString::Printf(TEXT("No sound wave at '%s'."), *Path), Sound ? TEXT("INVALID_ARGUMENT") : TEXT("ASSET_NOT_FOUND"));
			return false;
		}
		return true;
	}
	// The rig at meshPath, null when none was named; false (answered) when it was named and does not load.
	bool Rig(USkeletalMesh*& Out) const
	{
		const FString Path = GetJsonStringField(Payload, TEXT("meshPath"));
		Out = Path.IsEmpty() ? nullptr : Cast<USkeletalMesh>(McpLoadAsset(Path));
		return Path.IsEmpty() || Out || !Fail(FString::Printf(TEXT("No skeletal mesh at '%s'."), *Path), TEXT("ASSET_NOT_FOUND"));
	}
	// A new sequence at outputPath (default Fallback), made unique: a copy of From, or empty on Skeleton.
	UAnimSequence* Output(const FString& Fallback, UAnimSequence* From, USkeleton* Skeleton) const
	{
		FString Package = GetJsonStringField(Payload, TEXT("outputPath"), Fallback), Name;
		if (!FPackageName::IsValidLongPackageName(Package) || Package.StartsWith(TEXT("/Engine/")))
		{
			Fail(FString::Printf(TEXT("'%s' is no project asset path (/Game/...): give outputPath."), *Package), TEXT("INVALID_ARGUMENT"));
			return nullptr;
		}
		IAssetTools& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
		Tools.CreateUniqueAssetName(Package, TEXT(""), Package, Name);
		UAnimSequenceFactory* Factory = NewObject<UAnimSequenceFactory>();
		Factory->TargetSkeleton = Skeleton;
		FString MakeError, MakeCode;
		UObject* Made = From ? McpDuplicateAssetChecked(Name, FPackageName::GetLongPackagePath(Package), From, MakeError, MakeCode)
			: McpCreateAssetChecked(Name, FPackageName::GetLongPackagePath(Package), UAnimSequence::StaticClass(), Factory, MakeError, MakeCode);
		UAnimSequence* Sequence = Cast<UAnimSequence>(Made);
		if (!Sequence)
		{
			Fail(Made ? FString::Printf(TEXT("The sequence %s could not be made."), *Package) : MakeError, Made ? TEXT("BUILD_FAILED") : *MakeCode);
		}
		return Sequence;
	}
	bool Answer(UAnimSequence& Sequence, const FTake& Take, const TSharedPtr<FJsonObject>& Result, const FString& Did, bool bSave) const
	{
		Result->SetStringField(TEXT("animationPath"), Sequence.GetPathName());
		if (bSave)
		{
			Result->SetBoolField(TEXT("saved"), McpSafeAssetSave(&Sequence));
		}
		Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s%s: %d curves over %d frames; %s."), *Did, *Sequence.GetName(), Take.Tracks.Num(), Take.Frames,
			*Result->GetStringField(TEXT("verdict"))), Result);
		return true;
	}
};

inline TSharedPtr<FJsonObject> Summary(const TSharedPtr<FJsonObject>& Verified)
{
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("verdict"), Verified->GetStringField(TEXT("verdict")));
	Out->SetArrayField(TEXT("problems"), Verified->GetArrayField(TEXT("problems")));
	if (Verified->HasField(TEXT("lipSync")))
	{
		Out->SetObjectField(TEXT("lipSync"), Verified->GetObjectField(TEXT("lipSync")));
	}
	return Out;
}

inline UAnimSequence* Source(const FRequest& Request, FTake& Take)
{
	const FString Path = GetJsonStringField(Request.Payload, TEXT("animationPath"));
	UAnimSequence* Sequence = Cast<UAnimSequence>(McpLoadAsset(Path));
	if (!Sequence || !ReadTake(*Sequence, Take))
	{
		Request.Fail(FString::Printf(TEXT("No animation sequence at '%s'."), *Path), TEXT("ASSET_NOT_FOUND"));
		return nullptr;
	}
	return Sequence;
}

inline bool InPlay(const FRequest& Request)
{
	return (!GEditor || McpHandlerUtils::IsPlaySessionRunning()) && Request.Fail(GEditor ? TEXT("Facial animation is written in the editor, not during Play: stop Play first.") : TEXT("Facial animation is written in the editor, and no editor is running."), GEditor ? TEXT("PIE_ACTIVE") : TEXT("EDITOR_UNAVAILABLE"));
}
} // namespace McpFacial
