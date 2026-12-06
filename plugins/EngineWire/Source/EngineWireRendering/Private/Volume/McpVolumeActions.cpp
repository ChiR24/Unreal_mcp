// Copyright (c) 2025 EngineWire Contributors
//
// verify_sparse_volume and make_sparse_volume: the requests. A volume is named by its asset or by the Heterogeneous
// Volume playing it (whose material names the asset); a made volume is checked, and so is its player when placed.

#include "Volume/McpVolume.h"

#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

#if MCP_HAS_SPARSE_VOLUME
#include "Editor.h"
#include "EditorAssetLibrary.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpOwnTransaction.h"
#include "Safety/McpSafeOperations.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Misc/PackageName.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"

namespace McpVolume
{
namespace
{
FLimits ReadLimits(const TSharedPtr<FJsonObject>& Payload)
{
	FLimits Out;
	Out.BudgetMb = GetJsonNumberField(Payload, TEXT("budgetMb"), Out.BudgetMb);
	Out.DropRatio = GetJsonNumberField(Payload, TEXT("dropRatio"), Out.DropRatio);
	Out.BoundsJump = GetJsonNumberField(Payload, TEXT("boundsJump"), Out.BoundsJump);
	Out.MaxStepFactor = GetJsonNumberField(Payload, TEXT("maxStepFactor"), Out.MaxStepFactor);
	Out.MaxStretch = GetJsonNumberField(Payload, TEXT("maxStretch"), Out.MaxStretch);
	return Out;
}

bool Answer(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, UStreamableSparseVolumeTexture& Texture, AActor* Actor,
	const FLimits& Limits, const FString& Did, const TSharedPtr<FJsonObject>& Extra)
{
	FSequence Sequence;
	if (!ReadSequence(Texture, Sequence))
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s has a frame with no built data."), *Texture.GetPathName()), TEXT("BUILD_FAILED"));
		return true;
	}
	const FPlayer Player = Actor ? ReadPlayer(*Actor) : FPlayer();
	const TSharedPtr<FJsonObject> Result = Verify(Sequence, Actor ? &Player : nullptr, Texture.GetPathName(), Limits);
	Result->SetStringField(TEXT("volumePath"), Texture.GetPathName());
	if (Actor)
	{
		Result->SetStringField(TEXT("actorName"), Actor->GetActorLabel());
	}
	for (const auto& Field : Extra->Values)
	{
		Result->SetField(Field.Key, Field.Value);
	}
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s%s: %d frames, %.1f MB pool; %s."), *Did, *Texture.GetName(), Sequence.Frames.Num(),
		Result->GetNumberField(TEXT("poolMb")), *Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
} // namespace

bool HandleVerifySparseVolume(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FString Path = GetJsonStringField(Payload, TEXT("volumePath")), Name = GetJsonStringField(Payload, TEXT("actorName"));
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	AActor* Actor = Name.IsEmpty() || !World ? nullptr : FindActorByNameInWorldForMcp(World, Name, false);
	if (!Name.IsEmpty() && !Actor)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No actor '%s' in the level."), *Name), TEXT("ACTOR_NOT_FOUND"));
		return true;
	}
	const FString Named = !Path.IsEmpty() ? Path : Actor ? ReadPlayer(*Actor).MaterialVolume : FString();
	UStreamableSparseVolumeTexture* Texture = Named.IsEmpty() ? nullptr : Cast<UStreamableSparseVolumeTexture>(UEditorAssetLibrary::LoadAsset(Named));
	if (!Texture)
	{
		Bridge.SendAutomationError(Socket, RequestId, Named.IsEmpty() ? FString::Printf(TEXT("Give volumePath, or an actorName whose material samples a sparse volume texture ('%s' has none)."), *Name)
			: FString::Printf(TEXT("No sparse volume texture at '%s'."), *Named), Named.IsEmpty() && Name.IsEmpty() ? TEXT("INVALID_ARGUMENT") : TEXT("ASSET_NOT_FOUND"));
		return true;
	}
	return Answer(Bridge, RequestId, Socket, *Texture, Actor, ReadLimits(Payload), FString(), MakeShared<FJsonObject>());
}

bool HandleMakeSparseVolume(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FString Package = GetJsonStringField(Payload, TEXT("outputPath")), ShapeName = GetJsonStringField(Payload, TEXT("shape"), TEXT("plume"));
	const auto Refuse = [&](const FString& Text, const TCHAR* Code) { Bridge.SendAutomationError(Socket, RequestId, Text, Code); return true; };
	if (!GEditor || GEditor->PlayWorld)
	{
		return Refuse(TEXT("Volumes are made in the editor, not during Play: stop Play first."), TEXT("PIE_ACTIVE"));
	}
	// Engine content is every mount the engine owns (its plugins' too), not only /Engine/.
	if (!FPackageName::IsValidLongPackageName(Package) || McpSafeOperations::IsEngineContentPackage(Package))
	{
		return Refuse(FString::Printf(TEXT("'%s' is no project asset path (/Game/...): give outputPath."), *Package), TEXT("INVALID_ARGUMENT"));
	}
	if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(Package))
	{
		return Refuse(FString::Printf(TEXT("%s is outside this caller's paths. Nothing was made."), *Package), TEXT("PATH_NOT_PERMITTED"));
	}
	// place puts an actor in the open level: checked before anything is made.
	const bool bPlace = GetJsonBoolField(Payload, TEXT("place"), false);
	UWorld* PlaceWorld = GEditor->GetEditorWorldContext().World();
	if (bPlace && (!PlaceWorld || !McpCapabilityPrincipal::ActiveRequestPermitsObject(PlaceWorld->GetCurrentLevel())))
	{
		return Refuse(TEXT("place: no editor level is open, or it is outside this caller's paths. Nothing was made."), TEXT("PATH_NOT_PERMITTED"));
	}
	if (ShapeName != TEXT("plume") && ShapeName != TEXT("cloud"))
	{
		return Refuse(FString::Printf(TEXT("shape '%s' is neither plume nor cloud."), *ShapeName), TEXT("INVALID_ARGUMENT"));
	}
	const EShape Shape = ShapeName == TEXT("cloud") ? EShape::Cloud : EShape::Plume;
	const int32 Resolution = FMath::Clamp(GetJsonIntField(Payload, TEXT("resolution"), 64), 16, 128);
	const int32 Frames = FMath::Clamp(GetJsonIntField(Payload, TEXT("frames"), Shape == EShape::Plume ? 24 : 1), 1, 120);
	FString Error;
	UStreamableSparseVolumeTexture* Texture = WriteVolume(Package, Shape, Resolution, Frames, GetJsonIntField(Payload, TEXT("seed"), 7),
		FMath::Clamp(GetJsonNumberField(Payload, TEXT("density"), 1.0), 0.01, 4.0), Error);
	if (!Texture)
	{
		return Refuse(Error, TEXT("BUILD_FAILED"));
	}
	const TSharedPtr<FJsonObject> Extra = MakeShared<FJsonObject>();
	Extra->SetBoolField(TEXT("saved"), McpSafeAssetSave(Texture));
	AActor* Actor = nullptr;
	if (bPlace)
	{
		// One undo step for the placed volume, taken back when placing fails part way.
		FMcpOwnTransaction Step(FText::FromString(TEXT("Place Sparse Volume")));
		Actor = PlaceVolume(*Texture, ExtractVectorField(Payload, TEXT("location"), FVector::ZeroVector), FMath::Clamp(GetJsonNumberField(Payload, TEXT("voxelSize"), 4.0), 0.1, 1000.0),
			FMath::Clamp(GetJsonNumberField(Payload, TEXT("frameRate"), 24.0), 1.0, 120.0), Error);
		if (!Actor)
		{
			Step.Undo();
			return Refuse(Error + TEXT(" The volume texture was kept; nothing was placed."), TEXT("BUILD_FAILED"));
		}
		Step.Keep();
	}
	return Answer(Bridge, RequestId, Socket, *Texture, Actor, ReadLimits(Payload), FString::Printf(TEXT("Made a %s in "), *ShapeName), Extra);
}
} // namespace McpVolume
#else
namespace McpVolume
{
static bool VolumeNotBuilt(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Bridge.SendAutomationError(Socket, RequestId, TEXT("This engine version has no API to build sparse volume textures from voxels and read their page topology, so the sparse volume actions were not built."), TEXT("SPARSE_VOLUME_NOT_BUILT"));
	return true;
}
bool HandleVerifySparseVolume(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket) { return VolumeNotBuilt(Bridge, RequestId, Socket); }
bool HandleMakeSparseVolume(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket) { return VolumeNotBuilt(Bridge, RequestId, Socket); }
} // namespace McpVolume
#endif // MCP_HAS_SPARSE_VOLUME
