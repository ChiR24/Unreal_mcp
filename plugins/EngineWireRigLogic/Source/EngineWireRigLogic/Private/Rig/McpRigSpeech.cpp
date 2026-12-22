// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpRigActions.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "HAL/PlatformTime.h"
#include "Misc/PackageName.h"
#include "Safety/McpSafeOperationsAssetDelete.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "Sound/SoundWave.h"
#include "UObject/UnrealType.h"

namespace McpRig
{
namespace
{
/** One UFUNCTION of Target called through reflection: Set fills each parameter (not the return value), Get reads the
 *  return value. MetaHuman Animator's performance is reached this way so the bridge builds whether or not its plugin
 *  is on, and only this action asks for it. */
bool CallReflected(UObject* Target, const TCHAR* Name, TFunctionRef<void(FProperty*, void*)> Set, TFunctionRef<void(FProperty*, void*)> Get)
{
	UFunction* Fn = Target->FindFunction(Name);
	if (!Fn) return false;
	uint8* Params = static_cast<uint8*>(FMemory::Malloc(FMath::Max<int32>(Fn->ParmsSize, 1), Fn->GetMinAlignment()));
	FMemory::Memzero(Params, Fn->ParmsSize);
	Fn->InitializeStruct(Params);
	for (TFieldIterator<FProperty> It(Fn); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
		if (!It->HasAnyPropertyFlags(CPF_ReturnParm)) Set(*It, It->ContainerPtrToValuePtr<void>(Params));
	Target->ProcessEvent(Fn, Params);
	if (FProperty* Return = Fn->GetReturnProperty()) Get(Return, Return->ContainerPtrToValuePtr<void>(Params));
	Fn->DestroyStruct(Params);
	FMemory::Free(Params);
	return true;
}

/** An enum-typed property (enum class or byte enum) set to the named entry; false when it has no such entry. */
bool SetEnum(FProperty* Property, void* Value, const TCHAR* Entry)
{
	if (FEnumProperty* E = CastField<FEnumProperty>(Property))
	{
		const int64 V = E->GetEnum()->GetValueByNameString(Entry);
		if (V == INDEX_NONE) return false;
		E->GetUnderlyingProperty()->SetIntPropertyValue(Value, V);
		return true;
	}
	if (FByteProperty* B = CastField<FByteProperty>(Property); B && B->Enum)
	{
		const int64 V = B->Enum->GetValueByNameString(Entry);
		if (V == INDEX_NONE) return false;
		B->SetIntPropertyValue(Value, V);
		return true;
	}
	return false;
}

FString EnumName(FProperty* Property, const void* Value)
{
	if (FEnumProperty* E = CastField<FEnumProperty>(Property)) return E->GetEnum()->GetNameStringByValue(E->GetUnderlyingProperty()->GetSignedIntPropertyValue(Value));
	if (FByteProperty* B = CastField<FByteProperty>(Property); B && B->Enum) return B->Enum->GetNameStringByValue(B->GetPropertyValue(Value));
	return FString();
}

bool SetBool(UObject* Target, const TCHAR* Name, bool bValue)
{
	FBoolProperty* P = CastField<FBoolProperty>(Target->GetClass()->FindPropertyByName(Name));
	if (P) P->SetPropertyValue_InContainer(Target, bValue);
	return P != nullptr;
}

/** What this engine's MetaHuman Performance lacks of what the action calls, asked of its class before any performance
 *  is touched: a function, an Audio input type, or frames of animation curves to read. Empty when it has it all. */
FString PerformanceClassLacks(UClass* Class)
{
	for (const TCHAR* Name : {TEXT("SetInputType"), TEXT("SetAudio"), TEXT("SetBlockingProcessing"), TEXT("IsProcessing"), TEXT("CanProcess"), TEXT("StartPipeline"), TEXT("GetAnimationData")})
		if (!Class->FindFunctionByName(Name)) return FString::Printf(TEXT("no %s function"), Name);
	bool bAudio = false;
	for (TFieldIterator<FProperty> It(Class->FindFunctionByName(TEXT("SetInputType"))); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
	{
		const UEnum* Enum = nullptr;
		if (const FEnumProperty* E = CastField<FEnumProperty>(*It)) Enum = E->GetEnum();
		else if (const FByteProperty* B = CastField<FByteProperty>(*It)) Enum = B->Enum;
		bAudio |= Enum && Enum->GetValueByNameString(TEXT("Audio")) != INDEX_NONE;
	}
	if (!bAudio) return TEXT("no Audio input type");
	const FArrayProperty* Return = CastField<FArrayProperty>(Class->FindFunctionByName(TEXT("GetAnimationData"))->GetReturnProperty());
	const FStructProperty* Inner = Return ? CastField<FStructProperty>(Return->Inner) : nullptr;
	return Inner && CastField<FMapProperty>(Inner->Struct->FindPropertyByName(TEXT("AnimationData"))) ? FString() : TEXT("no frames of animation curves to read");
}
} // namespace

bool HandleProcessFacePerformance(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const double Start = FPlatformTime::Seconds();
	auto Fail = [&](const FString& Message, const FString& ErrorCode)
	{
		Self.SendAutomationError(Socket, RequestId, Message, ErrorCode);
		return true;
	};
	FString AudioPath, OutputPath;
	Payload->TryGetStringField(TEXT("audioPath"), AudioPath);
	Payload->TryGetStringField(TEXT("outputPath"), OutputPath);
	if (AudioPath.IsEmpty()) return Fail(TEXT("audioPath names the sound wave to animate from"), TEXT("INVALID_ARGUMENT"));
	OutputPath.RemoveFromEnd(TEXT("/"));
	if (OutputPath.Contains(TEXT("."))) OutputPath = OutputPath.Left(OutputPath.Find(TEXT(".")));
	if (!OutputPath.StartsWith(TEXT("/Game/")) || !FPackageName::IsValidLongPackageName(OutputPath))
		return Fail(FString::Printf(TEXT("outputPath %s is no package path under /Game"), *OutputPath), TEXT("INVALID_PATH"));
	USoundWave* Audio = LoadObject<USoundWave>(nullptr, *AudioPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!Audio && !AudioPath.Contains(TEXT("."))) Audio = LoadObject<USoundWave>(nullptr, *(AudioPath + TEXT(".") + FPackageName::GetShortName(AudioPath)), nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!Audio) return Fail(FString::Printf(TEXT("no sound wave at %s"), *AudioPath), TEXT("ASSET_NOT_FOUND"));
	UClass* Class = FindObject<UClass>(nullptr, TEXT("/Script/MetaHumanPerformance.MetaHumanPerformance"));
	if (!Class) return Fail(TEXT("MetaHuman Animator's performance class is not loaded (its plugin MetaHuman must be on)"), TEXT("PLUGIN_DISABLED"));
	const FString Lacks = PerformanceClassLacks(Class);
	if (!Lacks.IsEmpty()) return Fail(FString::Printf(TEXT("this engine's MetaHuman Performance has %s. Nothing was changed."), *Lacks), TEXT("UNSUPPORTED"));
	const FString Name = FPackageName::GetShortName(OutputPath);
	UObject* Performance = LoadObject<UObject>(nullptr, *(OutputPath + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
	const bool bReplaced = Performance != nullptr;
	if (Performance && !Performance->IsA(Class))
		return Fail(FString::Printf(TEXT("%s holds a %s, not a MetaHuman Performance; it is not replaced"), *OutputPath, *Performance->GetClass()->GetName()), TEXT("ASSET_EXISTS"));
	if (!Performance)
	{
		if (FPackageName::DoesPackageExist(OutputPath))
			return Fail(FString::Printf(TEXT("%s holds an asset that is not a MetaHuman Performance; it is not replaced"), *OutputPath), TEXT("ASSET_EXISTS"));
		FString Why, Code;
		UPackage* Package = McpCreatePackageForNewAsset(OutputPath, Why, Code);
		if (!Package) return Fail(Why, Code);
		Performance = NewObject<UObject>(Package, Class, FName(*Name), RF_Public | RF_Standalone | RF_Transactional);
	}
	// A refusal leaves no performance this call made.
	auto Refuse = [&](const FString& Message, const FString& ErrorCode)
	{
		if (!bReplaced) McpSafeOperations::McpDeleteAssetAndFile(OutputPath);
		return Fail(Message, ErrorCode);
	};
	auto None = [](FProperty*, void*) {};
	// Checked before the performance is touched. The audio pipeline solves through the performance's default face
	// animation solver, which it loads from MetaHuman Animator's content; without it StartPipeline dereferences nothing.
	FObjectPropertyBase* SolverProperty = CastField<FObjectPropertyBase>(Class->FindPropertyByName(TEXT("DefaultSolver")));
	if (!SolverProperty || !SolverProperty->GetObjectPropertyValue_InContainer(Performance))
		return Refuse(TEXT("MetaHuman Animator's default face animation solver (/MetaHuman/Solver/GenericFaceAnimationSolver) is not loaded, so the audio pipeline cannot run: its content is missing from this engine install. Nothing was changed."), TEXT("CONTENT_MISSING"));
	bool bBusy = true;
	CallReflected(Performance, TEXT("IsProcessing"), None, [&](FProperty* P, void* V) { if (FBoolProperty* B = CastField<FBoolProperty>(P)) bBusy = B->GetPropertyValue(V); });
	if (bBusy) return Refuse(FString::Printf(TEXT("%s is processing already. Nothing was changed."), *Performance->GetPathName()), TEXT("CANNOT_PROCESS"));
	// Audio in, through the performance's own setters (each clears the state the previous input left), processed
	// blocking on this thread by MetaHuman Animator's audio pipeline (Speech2Face's NNE models on the CPU runtime). An
	// existing performance is changed in one undo step, which a refusal from here on takes back, so it is left as it
	// was; a new one is removed instead, outside any step (undo would hold on to it). The save comes after the step
	// closes (undo cannot take back a file), and a failed save takes the step back the same way.
	const TCHAR* const StepTitle = TEXT("Process Face Performance");
	const bool bOutermost = GEditor && GEditor->Trans && !GEditor->IsTransactionActive();
	bool bRecorded = false;
	bool bGenerateBlinks = true, bDownmix = true;
	Payload->TryGetBoolField(TEXT("generateBlinks"), bGenerateBlinks);
	Payload->TryGetBoolField(TEXT("downmixChannels"), bDownmix);
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	FString Started;
	double ProcessSeconds = 0.0;
	int32 Frames = 0, Processed = 0;
	TSet<FString> Curves;
	{
		TUniquePtr<FMcpAssetEdit> Edit = bReplaced ? MakeUnique<FMcpAssetEdit>(StepTitle, TArray<UObject*>{Performance}, Result) : nullptr;
		auto TakeBack = [&](const FString& Message, const FString& ErrorCode)
		{
			if (Edit) Edit->Transaction.TakeBack();
			return Refuse(Message, ErrorCode);
		};
		CallReflected(Performance, TEXT("SetInputType"), [&](FProperty* P, void* V) { SetEnum(P, V, TEXT("Audio")); }, None);
		CallReflected(Performance, TEXT("SetAudio"), [&](FProperty* P, void* V) { if (FObjectPropertyBase* O = CastField<FObjectPropertyBase>(P)) O->SetObjectPropertyValue(V, Audio); }, None);
		SetBool(Performance, TEXT("bGenerateBlinks"), bGenerateBlinks);
		SetBool(Performance, TEXT("bDownmixChannels"), bDownmix);
		CallReflected(Performance, TEXT("SetBlockingProcessing"), [](FProperty* P, void* V) { if (FBoolProperty* B = CastField<FBoolProperty>(P)) B->SetPropertyValue(V, true); }, None);
		bool bCan = false;
		CallReflected(Performance, TEXT("CanProcess"), None, [&](FProperty* P, void* V) { if (FBoolProperty* B = CastField<FBoolProperty>(P)) bCan = B->GetPropertyValue(V); });
		if (!bCan) return TakeBack(FString::Printf(TEXT("MetaHuman Animator cannot process %s from %s (another performance is processing, or the audio is unusable)"), *Performance->GetPathName(), *Audio->GetPathName()), TEXT("CANNOT_PROCESS"));
		const double ProcessStart = FPlatformTime::Seconds();
		CallReflected(Performance, TEXT("StartPipeline"), [](FProperty* P, void* V) { if (FBoolProperty* B = CastField<FBoolProperty>(P)) B->SetPropertyValue(V, true); },
			[&](FProperty* P, void* V) { Started = EnumName(P, V); });
		ProcessSeconds = FPlatformTime::Seconds() - ProcessStart;
		if (!Started.EndsWith(TEXT("None"))) return TakeBack(FString::Printf(TEXT("MetaHuman Animator refused to start processing %s (%s)"), *Performance->GetPathName(), *Started), TEXT("PROCESSING_FAILED"));
		bBusy = true;
		CallReflected(Performance, TEXT("IsProcessing"), None, [&](FProperty* P, void* V) { if (FBoolProperty* B = CastField<FBoolProperty>(P)) bBusy = B->GetPropertyValue(V); });
		if (bBusy) return TakeBack(FString::Printf(TEXT("%s was still processing after the blocking run returned"), *Performance->GetPathName()), TEXT("PROCESSING_FAILED"));
		// What it produced: frames, the processed ones (any control curve) and the curves they carry.
		FArrayProperty* Return = CastField<FArrayProperty>(Performance->FindFunction(TEXT("GetAnimationData"))->GetReturnProperty());
		FMapProperty* Values = CastField<FMapProperty>(CastField<FStructProperty>(Return->Inner)->Struct->FindPropertyByName(TEXT("AnimationData")));
		CallReflected(Performance, TEXT("GetAnimationData"), [](FProperty* P, void* V) { if (FIntProperty* I = CastField<FIntProperty>(P)) I->SetPropertyValue(V, P->GetName().Contains(TEXT("End")) ? -1 : 0); },
			[&](FProperty*, void* V)
			{
				FScriptArrayHelper Array(Return, V);
				Frames = Array.Num();
				for (int32 F = 0; F < Frames; ++F)
				{
					FScriptMapHelper Map(Values, Values->ContainerPtrToValuePtr<void>(Array.GetRawPtr(F)));
					Processed += Map.Num() ? 1 : 0;
					if (F == 0 || Curves.Num() == 0)
						for (FScriptMapHelper::FIterator It(Map); It; ++It) Curves.Add(*reinterpret_cast<const FString*>(Map.GetKeyPtr(It)));
				}
			});
		if (Processed == 0) return TakeBack(FString::Printf(TEXT("MetaHuman Animator produced no animated frames from %s"), *Audio->GetPathName()), TEXT("PROCESSING_FAILED"));
		bRecorded = bOutermost && Edit && Edit->Transaction.IsRecordingUndo();
	}
	if (!McpSafeOperations::McpSafeAssetSave(Performance))
	{
		const FString Message = FString::Printf(TEXT("%s could not be saved"), *Performance->GetPathName());
		if (!bReplaced) return Refuse(Message + TEXT("; the performance this call made was removed."), TEXT("SAVE_FAILED"));
		// The step is still the editor's latest (nothing ran since it closed): undone, the performance is as it was.
		const int32 Last = bRecorded ? GEditor->Trans->GetQueueLength() - 1 : INDEX_NONE;
		const FTransaction* Top = Last >= 0 ? GEditor->Trans->GetTransaction(Last) : nullptr;
		const bool bUndone = Top && GEditor->Trans->GetUndoCount() == 0 && Top->GetTitle().ToString() == StepTitle && GEditor->UndoTransaction(false);
		return Fail(Message + (bUndone ? TEXT("; its reprocessing was undone, so it is as it was before the call.")
			: TEXT("; its reprocessing could not be undone here and stays in the editor unsaved: use Undo in the editor.")), TEXT("SAVE_FAILED"));
	}
	Result->SetStringField(TEXT("performancePath"), Performance->GetPathName());
	Result->SetStringField(TEXT("audioPath"), Audio->GetPathName());
	Result->SetBoolField(TEXT("replaced"), bReplaced);
	Result->SetNumberField(TEXT("audioSeconds"), Audio->Duration);
	Result->SetNumberField(TEXT("frames"), Frames);
	Result->SetNumberField(TEXT("processedFrames"), Processed);
	Result->SetNumberField(TEXT("curves"), Curves.Num());
	Result->SetNumberField(TEXT("processSeconds"), ProcessSeconds);
	Result->SetArrayField(TEXT("changedAssets"), {MakeShared<FJsonValueString>(Performance->GetPathName())});
	Result->SetNumberField(TEXT("seconds"), FPlatformTime::Seconds() - Start);
	Self.SendAutomationResponse(Socket, RequestId, true,
		FString::Printf(TEXT("Processed %s from %s: %d of %d frames animated on %d control curves."), *Performance->GetPathName(), *Audio->GetName(), Processed, Frames, Curves.Num()), Result);
	return true;
}
} // namespace McpRig
