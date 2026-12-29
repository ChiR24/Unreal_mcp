// Copyright (c) 2025 EngineWire Contributors
//
// verify_vertex_animation and make_vertex_animation: the requests. A bake is read back from the texture it wrote and
// compared with the animation, so a bake that lost precision says so; a texture named with the animation it came
// from is compared the same way.

#include "Vat/McpVat.h"

#include "Animation/AnimSequence.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpOwnTransaction.h"
#include "Safety/McpSafeOperations.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Components/StaticMeshComponent.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Materials/Material.h"
#include "Misc/PackageName.h"
#include "Rendering/SkeletalMeshRenderData.h"

namespace McpVat
{
namespace
{
template <typename T>
T* Load(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, FString& Missing)
{
	const FString Path = GetJsonStringField(Payload, Field);
	T* Out = Path.IsEmpty() ? nullptr : Cast<T>(McpLoadAsset(Path));
	Missing = !Path.IsEmpty() && !Out && Missing.IsEmpty() ? FString::Printf(TEXT("%s '%s' does not load as a %s."), Field, *Path, *T::StaticClass()->GetName()) : Missing;
	return Out;
}

// The texture's offsets against the animation they claim to be; a texture of another shape is a problem of its own.
void Compare(const TSharedPtr<FJsonObject>& Result, const FTextureFacts& Facts, const TArray<FVector3f>& Read, const FBake& Truth, const FLimits& Limits)
{
	// This tool's layout first; else the one the texture's own width implies (Houdini and AnimToTexture also wrap a
	// frame onto as many rows as its vertices need, at the width they chose), so a texture baked elsewhere is compared
	// too. Either way vertex v is the mesh's vertex v: an exporter that reorders vertices drifts everywhere.
	FLayout Layout = Truth.Layout;
	bool bShape = Facts.Width == Layout.Width && Facts.Height == Layout.Height();
	const int32 Rows = Facts.Width > 0 ? FMath::DivideAndRoundUp(Truth.Layout.Vertices, Facts.Width) : 0;
	// At this tool's own width the rows a frame takes are this tool's too, so another height is another frame count (a
	// bake at another frameRate or of another animation): inferring a layout there compared its first frames and called
	// the rest drift.
	const bool bInferred = !bShape && Facts.Width != Layout.Width && Rows > 0 && Facts.Height % Rows == 0 && Facts.Height / Rows >= 1;
	if (bInferred)
	{
		Layout.Width = Facts.Width;
		Layout.RowsPerFrame = Rows;
		Layout.Frames = FMath::Min(Facts.Height / Rows, Truth.Layout.Frames);
		bShape = true;
		Result->SetStringField(TEXT("layout"), FString::Printf(TEXT("inferred: %d wide, %d row(s) a frame, %d frame(s) compared"), Layout.Width, Rows, Layout.Frames));
	}
	const TArray<double> Drifted = bShape ? Drift(Layout, Read, Truth) : TArray<double>();
	const TSharedPtr<FJsonObject> Checked = Verify(nullptr, nullptr, nullptr, nullptr, &Drifted, Limits);
	TArray<TSharedPtr<FJsonValue>> Problems = Result->GetArrayField(TEXT("problems"));
	Problems.Append(Checked->GetArrayField(TEXT("problems")));
	McpFindings::Finding(Problems, TEXT("layout_mismatch"), bShape ? 0 : 1, FString::Printf(TEXT("The texture is %dx%d; the animation bakes to %dx%d (%d vertices, %d frames): it is not this bake."),
		Facts.Width, Facts.Height, Truth.Layout.Width, Truth.Layout.Height(), Truth.Layout.Vertices, Truth.Layout.Frames));
	Result->SetArrayField(TEXT("problems"), Problems);
	Result->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	if (bShape)
	{
		Result->SetNumberField(TEXT("maxDriftCm"), Checked->GetNumberField(TEXT("maxDriftCm")));
	}
}

FLimits ReadLimits(const TSharedPtr<FJsonObject>& Payload)
{
	FLimits Out;
	Out.ToleranceCm = FMath::Max(0.001, GetJsonNumberField(Payload, TEXT("toleranceCm"), Out.ToleranceCm)); // the schema's floor: below 0 every frame drifted
	return Out;
}
} // namespace

bool HandleVerifyVertexAnimation(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	FString Missing;
	UTexture2D* Position = Load<UTexture2D>(Payload, TEXT("positionTexture"), Missing);
	UTexture2D* Normal = Load<UTexture2D>(Payload, TEXT("normalTexture"), Missing);
	UStaticMesh* Mesh = Load<UStaticMesh>(Payload, TEXT("meshPath"), Missing);
	USkeletalMesh* Source = Load<USkeletalMesh>(Payload, TEXT("sourceMeshPath"), Missing);
	UAnimSequence* Animation = Load<UAnimSequence>(Payload, TEXT("animationPath"), Missing);
	if (!Missing.IsEmpty() || (!Position && !Mesh) || (!Source != !Animation) || ((Source || Animation) && !Position))
	{
		Bridge.SendAutomationError(Socket, RequestId, !Missing.IsEmpty() ? Missing : (!Position && !Mesh) ? TEXT("Give positionTexture, meshPath or both.")
			: TEXT("Comparing with an animation takes sourceMeshPath, animationPath and positionTexture together."), Missing.IsEmpty() ? TEXT("INVALID_ARGUMENT") : TEXT("ASSET_NOT_FOUND"));
		return true;
	}
	TArray<FVector3f> Read;
	FBox Range(ForceInit);
	const FTextureFacts PositionFacts = Position ? ReadTexture(*Position, &Read, &Range) : FTextureFacts();
	const FTextureFacts NormalFacts = Normal ? ReadTexture(*Normal, nullptr, nullptr) : FTextureFacts();
	if (Position && !PositionFacts.bDecoded)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s: its source format %s cannot be read as offsets."), *PositionFacts.Path, *PositionFacts.SourceFormat),
			TEXT("UNSUPPORTED_FORMAT"));
		return true;
	}
	const FMeshFacts MeshFacts = Mesh ? ReadMesh(*Mesh, GetJsonIntField(Payload, TEXT("uvChannel"), -1)) : FMeshFacts();
	const FLimits Limits = ReadLimits(Payload);
	const TSharedPtr<FJsonObject> Result = Verify(Position ? &PositionFacts : nullptr, Position ? &Range : nullptr, Normal ? &NormalFacts : nullptr, Mesh ? &MeshFacts : nullptr, nullptr, Limits);
	if (Source && Animation)
	{
		FBake Truth;
		FString Error;
		if (!Bake(*Source, *Animation, FMath::Clamp(GetJsonNumberField(Payload, TEXT("frameRate"), 30.0), 1.0, 240.0), FMath::Clamp(GetJsonIntField(Payload, TEXT("maxFrames"), 256), 1, 4096), Truth, Error))
		{
			Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
			return true;
		}
		// 8- and 16-bit textures (Houdini's and AnimToTexture's LDR exports) hold offsets normalised into bounds the
		// exporter reports: boundsMin and boundsMax map them back to centimetres; without them they compare as stored.
		const TSharedPtr<FJsonObject>* BoundsMin = nullptr;
		const TSharedPtr<FJsonObject>* BoundsMax = nullptr;
		const FString& Format = PositionFacts.SourceFormat;
		const bool bNormalised = Format == TEXT("TSF_G8") || Format == TEXT("TSF_BGRA8") || Format == TEXT("TSF_G16") || Format == TEXT("TSF_RGBA16");
		if (bNormalised && Payload->TryGetObjectField(TEXT("boundsMin"), BoundsMin) && Payload->TryGetObjectField(TEXT("boundsMax"), BoundsMax))
		{
			const FVector3f Low(ExtractVectorField(Payload, TEXT("boundsMin"), FVector::ZeroVector));
			const FVector3f Span = FVector3f(ExtractVectorField(Payload, TEXT("boundsMax"), FVector::ZeroVector)) - Low;
			for (FVector3f& Value : Read)
			{
				Value = Low + Value * Span;
			}
			Result->SetBoolField(TEXT("remappedFromBounds"), true);
		}
		Compare(Result, PositionFacts, Read, Truth, Limits);
	}
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Vertex animation checked: %s."), *Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}

bool HandleMakeVertexAnimation(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const auto Refuse = [&](const FString& Text, const TCHAR* Code) { Bridge.SendAutomationError(Socket, RequestId, Text, Code); return true; };
	if (!GEditor || McpHandlerUtils::IsPlaySessionRunning())
	{
		return Refuse(TEXT("Vertex animation is baked in the editor, not during Play: stop Play first."), TEXT("PIE_ACTIVE"));
	}
	const FString Base = GetJsonStringField(Payload, TEXT("outputPath"));
	if (!FPackageName::IsValidLongPackageName(Base) || McpSafeOperations::IsEngineContentPackage(Base))
	{
		return Refuse(FString::Printf(TEXT("'%s' is no project asset path (/Game/...): give outputPath."), *Base), TEXT("INVALID_ARGUMENT"));
	}
	if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(Base))
	{
		return Refuse(FString::Printf(TEXT("%s is outside this caller's paths. Nothing was made."), *Base), TEXT("PATH_NOT_PERMITTED"));
	}
	// place puts an actor in the open level: checked before anything is baked, so a refusal leaves no assets behind.
	const bool bPlace = GetJsonBoolField(Payload, TEXT("place"), false);
	UWorld* PlaceWorld = bPlace ? McpHandlerUtils::GetEditorWorld() : nullptr;
	if (bPlace && (!PlaceWorld || !McpCapabilityPrincipal::ActiveRequestPermitsObject(PlaceWorld->GetCurrentLevel())))
	{
		return Refuse(PlaceWorld ? TEXT("place: the open level is outside this caller's paths. Nothing was made.") : TEXT("place: no editor level is open. Nothing was made."),
			PlaceWorld ? TEXT("PATH_NOT_PERMITTED") : TEXT("NO_WORLD"));
	}
	FString Missing;
	USkeletalMesh* Source = Load<USkeletalMesh>(Payload, TEXT("meshPath"), Missing);
	UAnimSequence* Animation = Load<UAnimSequence>(Payload, TEXT("animationPath"), Missing);
	if (!Source || !Animation)
	{
		return Refuse(Missing.IsEmpty() ? TEXT("Give meshPath (a skeletal mesh) and animationPath (a sequence it plays).") : Missing, Missing.IsEmpty() ? TEXT("INVALID_ARGUMENT") : TEXT("ASSET_NOT_FOUND"));
	}
	// The lookup UV takes the channel after the source's own: a source using all eight had its last one overwritten.
	const FSkeletalMeshRenderData* SourceRender = Source->GetResourceForRendering();
	const int32 SourceChannels = SourceRender && SourceRender->LODRenderData.Num() ? static_cast<int32>(SourceRender->LODRenderData[0].StaticVertexBuffers.StaticMeshVertexBuffer.GetNumTexCoords()) : 0;
	if (SourceChannels >= MAX_STATIC_TEXCOORDS)
	{
		return Refuse(FString::Printf(TEXT("%s uses all %d UV channels; the vertex lookups need one more. Remove a UV channel from it first. Nothing was made."),
			*Source->GetName(), MAX_STATIC_TEXCOORDS), TEXT("INVALID_ARGUMENT"));
	}
	FBake Baked;
	FString Error;
	if (!Bake(*Source, *Animation, FMath::Clamp(GetJsonNumberField(Payload, TEXT("frameRate"), 30.0), 1.0, 240.0), FMath::Clamp(GetJsonIntField(Payload, TEXT("maxFrames"), 256), 1, 4096), Baked, Error))
	{
		return Refuse(Error, TEXT("INVALID_ARGUMENT"));
	}
	// The four assets a bake writes; those that were not there before are removed again when a later one fails, so a
	// BUILD_FAILED leaves no half set (a rerun refills the ones that existed, as a successful one does).
	TArray<FString> Made;
	for (const TCHAR* Suffix : {TEXT("_Position"), TEXT("_Normal"), TEXT("_Material"), TEXT("")})
	{
		const FString Package = Base + Suffix;
		if (!FPackageName::DoesPackageExist(Package) && !FindPackage(nullptr, *Package))
		{
			Made.Add(Package + TEXT(".") + FPackageName::GetShortName(Package));
		}
	}
	const auto Abandon = [&](const FString& Text)
	{
		for (const FString& Asset : Made)
		{
			if (FindObject<UObject>(nullptr, *Asset))
			{
				McpSafeOperations::McpDeleteAssetAndFile(Asset);
			}
		}
		return Refuse(Text, TEXT("BUILD_FAILED"));
	};
	UTexture2D* Position = WriteTexture(Base + TEXT("_Position"), Baked.Layout, Baked.Offsets);
	UTexture2D* Normal = WriteTexture(Base + TEXT("_Normal"), Baked.Layout, Baked.Normals);
	if (!Position || !Normal)
	{
		return Abandon(FString::Printf(TEXT("No texture package could be made beside %s (a name the engine does not take?). Nothing was kept."), *Base));
	}
	int32 Channel = 0;
	UMaterial* Material = WriteMaterial(Base + TEXT("_Material"), *Position, Normal, Baked, FMath::Min(static_cast<int32>(Source->GetResourceForRendering()->LODRenderData[0].StaticVertexBuffers.StaticMeshVertexBuffer.GetNumTexCoords()), MAX_STATIC_TEXCOORDS - 1));
	UStaticMesh* Mesh = Material ? WriteMesh(Base, *Source, Baked, Material, Channel) : nullptr;
	if (!Mesh)
	{
		return Abandon(TEXT("The vertex animation material or mesh could not be made. Nothing new was kept."));
	}
	bool bSaved = true;
	for (UObject* Asset : TArray<UObject*>{Position, Normal, Material, Mesh})
	{
		bSaved &= McpSafeAssetSave(Asset);
	}
	TArray<FVector3f> Read;
	FBox Range(ForceInit);
	const FTextureFacts PositionFacts = ReadTexture(*Position, &Read, &Range), NormalFacts = ReadTexture(*Normal, nullptr, nullptr);
	const FMeshFacts MeshFacts = ReadMesh(*Mesh, Channel);
	const FLimits Limits = ReadLimits(Payload);
	const TSharedPtr<FJsonObject> Result = Verify(&PositionFacts, &Range, &NormalFacts, &MeshFacts, nullptr, Limits);
	Compare(Result, PositionFacts, Read, Baked, Limits);
	Result->SetStringField(TEXT("materialPath"), Material->GetPathName());
	Result->SetNumberField(TEXT("frameRate"), Baked.FrameRate);
	// maxFrames below the animation's length bakes (and the material loops) only its start: said, not silent.
	Result->SetNumberField(TEXT("framesBaked"), Baked.Layout.Frames);
	Result->SetNumberField(TEXT("animationFrames"), Baked.AnimationFrames);
	Result->SetBoolField(TEXT("truncated"), Baked.Layout.Frames < Baked.AnimationFrames);
	Result->SetBoolField(TEXT("saved"), bSaved);
	if (bPlace)
	{
		// One undo step: the placed actor goes with Ctrl+Z (it was spawned outside any transaction).
		FMcpOwnTransaction Step(FText::FromString(TEXT("Place Vertex Animation")));
		FActorSpawnParameters Spawn;
		Spawn.ObjectFlags = RF_Transactional;
		AStaticMeshActor* Actor = PlaceWorld->SpawnActor<AStaticMeshActor>(ExtractVectorField(Payload, TEXT("location"), FVector::ZeroVector), FRotator::ZeroRotator, Spawn);
		if (Actor)
		{
			Actor->GetStaticMeshComponent()->SetStaticMesh(Mesh);
			Actor->SetActorLabel(Mesh->GetName());
			Result->SetStringField(TEXT("actorName"), Actor->GetActorLabel());
		}
		Step.Keep();
		Result->SetBoolField(TEXT("placed"), Actor != nullptr);
	}
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Baked %s playing %s into %s: %d vertices, %d frames; %s."), *Source->GetName(), *Animation->GetName(), *Mesh->GetName(),
		Baked.Layout.Vertices, Baked.Layout.Frames, *Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
} // namespace McpVat
