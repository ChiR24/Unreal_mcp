// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpRigVerify.h"

#if MCP_HAS_RIGLOGIC
#include "DNAReader.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "FrameAnimationData.h"
#include "Misc/PackageName.h"
#include "Rig/McpRigProve.h"
#include "UObject/UnrealType.h"

namespace McpRig
{
bool ReadPerformance(const FString& Path, const IDNAReader& Reader, const FBehavior& Rig, int32 MaxFrames, TArray<TArray<float>>& Frames, FJsonObject& Rules, FJsonObject& Report, FString& Code,
	FString& Why)
{
	// The performance is MetaHuman Animator's (plugin MetaHuman); it is read through its reflected API, so this bridge
	// works whether or not that plugin is on, and only a performance asks for it.
	UObject* Performance = LoadObject<UObject>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!Performance && !Path.Contains(TEXT("."))) Performance = LoadObject<UObject>(nullptr, *(Path + TEXT(".") + FPackageName::GetShortName(Path)), nullptr, LOAD_NoWarn | LOAD_Quiet);
	UFunction* Get = Performance ? Performance->FindFunction(TEXT("GetAnimationData")) : nullptr;
	if (!Performance || Performance->GetClass()->GetName() != TEXT("MetaHumanPerformance") || !Get)
	{
		Code = Performance ? TEXT("INVALID_ARGUMENT") : TEXT("ASSET_NOT_FOUND");
		Why = Performance ? FString::Printf(TEXT("%s is a %s, not a MetaHuman Performance"), *Path, *Performance->GetClass()->GetName())
						  : FString::Printf(TEXT("no MetaHuman Performance at %s (MetaHuman Animator's plugin MetaHuman must be on to load one)"), *Path);
		return false;
	}
	FArrayProperty* Return = CastField<FArrayProperty>(Get->GetReturnProperty());
	FStructProperty* Inner = Return ? CastField<FStructProperty>(Return->Inner) : nullptr;
	if (!Inner || Inner->Struct != FFrameAnimationData::StaticStruct())
	{
		Code = TEXT("UNSUPPORTED");
		Why = TEXT("this engine's UMetaHumanPerformance::GetAnimationData returns no array of FFrameAnimationData");
		return false;
	}
	uint8* Params = static_cast<uint8*>(FMemory::Malloc(FMath::Max<int32>(Get->ParmsSize, 1), Get->GetMinAlignment()));
	FMemory::Memzero(Params, Get->ParmsSize);
	Get->InitializeStruct(Params);
	for (TFieldIterator<FIntProperty> It(Get); It; ++It)
		if (It->HasAnyPropertyFlags(CPF_Parm) && !It->HasAnyPropertyFlags(CPF_ReturnParm)) It->SetPropertyValue_InContainer(Params, It->GetName().Contains(TEXT("End")) ? -1 : 0);
	Performance->ProcessEvent(Get, Params);
	const TArray<FFrameAnimationData> Data = *Return->ContainerPtrToValuePtr<TArray<FFrameAnimationData>>(Params);
	Get->DestroyStruct(Params);
	FMemory::Free(Params);
	TArray<int32> Processed;
	for (int32 F = 0; F < Data.Num(); ++F)
		if (Data[F].AnimationData.Num()) Processed.Add(F);
	if (Processed.Num() == 0)
	{
		Code = TEXT("PERFORMANCE_NOT_PROCESSED");
		Why = FString::Printf(TEXT("%s has no processed animation frames (%d frames in its take); process it in MetaHuman Animator first"), *Performance->GetPathName(), Data.Num());
		return false;
	}
	TArray<int32> Controls;
	TArray<FName> Names;
	CurveControls(Reader, Rig, Rig.InputRanges.Num() ? FMath::Min(int32(Reader.GetRawControlCount()), Rig.InputRanges.Num()) : int32(Reader.GetRawControlCount()), Controls, Names);
	TMap<FString, int32> ControlOf;
	for (int32 I = 0; I < Names.Num(); ++I) ControlOf.Add(Names[I].ToString(), Controls[I]);
	// Frames spread evenly over the processed ones.
	const int32 Take = FMath::Clamp(MaxFrames, 1, Processed.Num());
	TSet<int32> Seen;
	TSet<FString> Foreign;
	int32 Values = 0, Outside = 0;
	double WorstOutside = 0.0;
	FString WorstName;
	for (int32 K = 0; K < Take; ++K)
	{
		const FFrameAnimationData& Frame = Data[Processed[Take == 1 ? 0 : int32(int64(K) * (Processed.Num() - 1) / (Take - 1))]];
		TArray<float>& Out = Frames.AddDefaulted_GetRef();
		Out.Init(0.f, Reader.GetRawControlCount());
		for (const TPair<FString, float>& V : Frame.AnimationData)
		{
			const int32* At = ControlOf.Find(V.Key);
			if (!At)
			{
				Foreign.Add(V.Key);
				continue;
			}
			Seen.Add(*At);
			++Values;
			const FVector2d R = Rig.InputRanges.IsValidIndex(*At) ? Rig.InputRanges[*At] : FVector2d(0.0, 1.0);
			const double Off = FMath::Max(R.X - V.Value, V.Value - R.Y);
			if (Off > 1e-6)
			{
				++Outside;
				if (Off > WorstOutside) WorstOutside = Off, WorstName = V.Key;
			}
			Out[*At] = V.Value;
		}
	}
	TArray<TSharedPtr<FJsonValue>> Unset, Extra;
	for (int32 I = 0; I < Controls.Num(); ++I)
		if (!Seen.Contains(Controls[I]) && Unset.Num() < 20) Unset.Add(MakeShared<FJsonValueString>(Names[I].ToString()));
	for (const FString& N : Foreign)
		if (Extra.Num() < 20) Extra.Add(MakeShared<FJsonValueString>(N));
	const int32 UnsetCount = Controls.Num() - Seen.Num();
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("performance"), Performance->GetPathName());
	Out->SetNumberField(TEXT("frames"), Data.Num());
	Out->SetNumberField(TEXT("processedFrames"), Processed.Num());
	Out->SetNumberField(TEXT("framesUsed"), Take);
	Out->SetArrayField(TEXT("unsetControls"), Unset);
	Out->SetArrayField(TEXT("curvesWithoutControl"), Extra);
	Out->SetNumberField(TEXT("valuesOutsideRange"), Outside);
	Out->SetNumberField(TEXT("worstOutside"), WorstOutside);
	Out->SetStringField(TEXT("worstOutsideCurve"), WorstName);
	Report.SetObjectField(TEXT("performance"), Out);
	Rules.SetObjectField(TEXT("performanceCoverage"), RuleRow(Controls.Num(), UnsetCount,
		FString::Printf(TEXT("%d of the rig's %d curve-fed controls are among the performance's curves (%d of its curves name no control of the rig)"), Seen.Num(), Controls.Num(), Foreign.Num())));
	Rules.SetObjectField(TEXT("performanceRange"), RuleRow(Values, Outside,
		FString::Printf(TEXT("%d of %d values over %d frames lie outside their control's range, where the anim node clamps them (worst %.3g on %s)"), Outside, Values, Take, WorstOutside,
			WorstName.IsEmpty() ? TEXT("none") : *WorstName)));
	return true;
}
} // namespace McpRig
#endif
