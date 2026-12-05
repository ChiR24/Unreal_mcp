// Copyright (c) 2025 EngineWire Contributors
//
// Facial takes as the engine holds them: an animation sequence's float curves (read a key at a time, written a linear
// key a frame, flagged as morph target curves on the skeleton where the rig has that morph target), and a sound wave's
// imported samples, the voice line a take is lined up against.

#include "Facial/McpFacial.h"

#include "Domains/Animation/Assets/McpAnimProceduralTracks.h"

#include "Animation/AnimSequence.h"
#include "Animation/MorphTarget.h"
#include "Animation/Skeleton.h"
#include "Engine/SkeletalMesh.h"
#include "Safety/McpSafeOperations.h"
#include "Sound/SoundWave.h"

namespace McpFacial
{
namespace
{
FAnimationCurveIdentifier CurveId(UAnimSequence& Sequence, const FString& Name)
{
#if MCP_HAS_ANIM_CURVE_IDENTIFIER_BY_NAME
	return FAnimationCurveIdentifier(FName(*Name), ERawCurveTrackTypes::RCT_Float);
#else
	// UE 5.0-5.2: a curve is a smart name the skeleton must know.
	FSmartName Smart;
	Smart.DisplayName = FName(*Name);
	if (USkeleton* Skeleton = Sequence.GetSkeleton())
	{
		Skeleton->VerifySmartName(USkeleton::AnimCurveMappingName, Smart);
	}
	return FAnimationCurveIdentifier(Smart, ERawCurveTrackTypes::RCT_Float);
#endif
}

FString CurveName(const FFloatCurve& Curve)
{
#if MCP_HAS_ANIM_CURVE_IDENTIFIER_BY_NAME
	return Curve.GetName().ToString();
#else
	return Curve.Name.DisplayName.ToString();
#endif
}
} // namespace

bool ReadTake(const UAnimSequence& Sequence, FTake& Out)
{
	const auto* Model = Sequence.GetDataModel();
	if (!Model)
	{
		return false;
	}
	Out.FrameRate = Model->GetFrameRate().AsDecimal();
	Out.Frames = Model->GetNumberOfKeys();
	Out.Tracks.Reset();
	for (const FFloatCurve& Curve : Model->GetFloatCurves())
	{
		FTrack& Track = Out.Tracks.Add_GetRef({CurveName(Curve)});
		for (int32 Key = 0; Key < Out.Frames; ++Key)
		{
			Track.Values.Add(Curve.FloatCurve.Eval(static_cast<float>(Key / FMath::Max(1.0, Out.FrameRate))));
		}
	}
	return true;
}

void WriteTake(UAnimSequence& Sequence, const FTake& Take, const USkeletalMesh* Rig)
{
	const McpAnimationHandlers::FMcpAnimModelEdit Edit(Sequence, TEXT("Write facial curves"));
	IAnimationDataController& Controller = Sequence.GetController();
	// The take holds every curve; a copied sequence's own are dropped first, as a copy can come back with its curve
	// names lowered, and a curve found again by name keeps the name it had.
	Controller.RemoveAllCurvesOfType(ERawCurveTrackTypes::RCT_Float);
	// A morph curve is also registered on the skeleton; that change is saved with the sequence's, not left dirty.
	USkeleton* Bones = Sequence.GetSkeleton();
	const bool bBonesWereDirty = !Bones || Bones->GetPackage()->IsDirty();
	for (const FTrack& Track : Take.Tracks)
	{
		const FAnimationCurveIdentifier Id = CurveId(Sequence, Track.Name);
		Controller.AddCurve(Id);
		TArray<FRichCurveKey> Keys;
		for (int32 Frame = 0; Frame < Track.Values.Num(); ++Frame)
		{
			FRichCurveKey& Key = Keys.Add_GetRef(FRichCurveKey(static_cast<float>(Frame / FMath::Max(1.0, Take.FrameRate)), Track.Values[Frame]));
			Key.InterpMode = RCIM_Linear;
		}
		Controller.SetCurveKeys(Id, Keys);
		USkeleton* Skeleton = Sequence.GetSkeleton();
		if (Skeleton && Rig && Rig->FindMorphTarget(FName(*Track.Name)))
		{
			Skeleton->AccumulateCurveMetaData(FName(*Track.Name), false, true);
		}
	}
	Sequence.MarkPackageDirty();
	if (!bBonesWereDirty && Bones->GetPackage()->IsDirty())
	{
		McpSafeAssetSave(Bones);
	}
}

int32 FramesFor(const USoundWave& Sound, double FrameRate)
{
	return FMath::CeilToInt(Sound.GetDuration() * FrameRate) + 1;
}

FString ReadVoice(const USoundWave& Sound, double FrameRate, int32 Frames, FVoice& Out)
{
	TArray<uint8> Raw;
	uint32 SampleRate = 0;
	uint16 Channels = 0;
	if (!Sound.GetImportedSoundWaveData(Raw, SampleRate, Channels) || SampleRate == 0 || Channels == 0 || Raw.Num() < 2)
	{
		return FString::Printf(TEXT("%s has no imported samples to hear (a procedural or cooked sound)."), *Sound.GetName());
	}
	TArray<int16> Samples;
	Samples.SetNumUninitialized(Raw.Num() / 2);
	FMemory::Memcpy(Samples.GetData(), Raw.GetData(), Samples.Num() * sizeof(int16));
	Out = Listen(Samples, Channels, static_cast<int32>(SampleRate), FrameRate, Frames);
	return FString();
}

TArray<FString> MorphNames(USkeletalMesh& Mesh)
{
	TArray<FString> Out;
	for (const UMorphTarget* Morph : Mesh.GetMorphTargets())
	{
		if (Morph)
		{
			Out.Add(Morph->GetName());
		}
	}
	return Out;
}
} // namespace McpFacial
