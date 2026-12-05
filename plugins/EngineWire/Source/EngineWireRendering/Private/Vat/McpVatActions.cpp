// Copyright (c) 2025 EngineWire Contributors
//
// verify_vertex_animation and make_vertex_animation: the requests. A bake is read back from the texture it wrote and
// compared with the animation, so a bake that lost precision says so; a texture named with the animation it came
// from is compared the same way.

#include "Vat/McpVat.h"

#include "Animation/AnimSequence.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "EditorAssetLibrary.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Components/StaticMeshComponent.h"
#include "EngineWireSubsystem.h"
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
	T* Out = Path.IsEmpty() ? nullptr : Cast<T>(UEditorAssetLibrary::LoadAsset(Path));
	Missing = !Path.IsEmpty() && !Out && Missing.IsEmpty() ? FString::Printf(TEXT("%s '%s' does not load as a %s."), Field, *Path, *T::StaticClass()->GetName()) : Missing;
	return Out;
}

// The texture's offsets against the animation they claim to be; a texture of another shape is a problem of its own.
void Compare(const TSharedPtr<FJsonObject>& Result, const FTextureFacts& Facts, const TArray<FVector3f>& Read, const FBake& Truth, const FLimits& Limits)
{
	const bool bShape = Facts.Width == Truth.Layout.Width && Facts.Height == Truth.Layout.Height();
	const TArray<double> Drifted = bShape ? Drift(Truth.Layout, Read, Truth) : TArray<double>();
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
	Out.ToleranceCm = GetJsonNumberField(Payload, TEXT("toleranceCm"), Out.ToleranceCm);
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
		Compare(Result, PositionFacts, Read, Truth, Limits);
	}
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Vertex animation checked: %s."), *Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}

bool HandleMakeVertexAnimation(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const auto Refuse = [&](const FString& Text, const TCHAR* Code) { Bridge.SendAutomationError(Socket, RequestId, Text, Code); return true; };
	if (!GEditor || GEditor->PlayWorld)
	{
		return Refuse(TEXT("Vertex animation is baked in the editor, not during Play: stop Play first."), TEXT("PIE_ACTIVE"));
	}
	const FString Base = GetJsonStringField(Payload, TEXT("outputPath"));
	if (!FPackageName::IsValidLongPackageName(Base) || Base.StartsWith(TEXT("/Engine/")))
	{
		return Refuse(FString::Printf(TEXT("'%s' is no project asset path (/Game/...): give outputPath."), *Base), TEXT("INVALID_ARGUMENT"));
	}
	FString Missing;
	USkeletalMesh* Source = Load<USkeletalMesh>(Payload, TEXT("meshPath"), Missing);
	UAnimSequence* Animation = Load<UAnimSequence>(Payload, TEXT("animationPath"), Missing);
	if (!Source || !Animation)
	{
		return Refuse(Missing.IsEmpty() ? TEXT("Give meshPath (a skeletal mesh) and animationPath (a sequence it plays).") : Missing, Missing.IsEmpty() ? TEXT("INVALID_ARGUMENT") : TEXT("ASSET_NOT_FOUND"));
	}
	FBake Baked;
	FString Error;
	if (!Bake(*Source, *Animation, FMath::Clamp(GetJsonNumberField(Payload, TEXT("frameRate"), 30.0), 1.0, 240.0), FMath::Clamp(GetJsonIntField(Payload, TEXT("maxFrames"), 256), 1, 4096), Baked, Error))
	{
		return Refuse(Error, TEXT("INVALID_ARGUMENT"));
	}
	if (Baked.Layout.Height() > 16384)
	{
		return Refuse(FString::Printf(TEXT("%d frames of %d vertices need %d rows, over the 16384 a texture holds: lower maxFrames or frameRate."), Baked.Layout.Frames, Baked.Layout.Vertices, Baked.Layout.Height()), TEXT("INVALID_ARGUMENT"));
	}
	UTexture2D* Position = WriteTexture(Base + TEXT("_Position"), Baked.Layout, Baked.Offsets);
	UTexture2D* Normal = WriteTexture(Base + TEXT("_Normal"), Baked.Layout, Baked.Normals);
	int32 Channel = 0;
	UMaterial* Material = WriteMaterial(Base + TEXT("_Material"), *Position, Normal, Baked, FMath::Min(static_cast<int32>(Source->GetResourceForRendering()->LODRenderData[0].StaticVertexBuffers.StaticMeshVertexBuffer.GetNumTexCoords()), MAX_STATIC_TEXCOORDS - 1));
	UStaticMesh* Mesh = Material ? WriteMesh(Base, *Source, Baked, Material, Channel) : nullptr;
	if (!Mesh)
	{
		return Refuse(TEXT("The vertex animation material could not be made."), TEXT("BUILD_FAILED"));
	}
	bool bSaved = true;
	for (UObject* Asset : TArray<UObject*>{Position, Normal, Material, Mesh})
	{
		bSaved &= UEditorAssetLibrary::SaveLoadedAsset(Asset, false);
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
	Result->SetBoolField(TEXT("saved"), bSaved);
	if (GetJsonBoolField(Payload, TEXT("place"), false))
	{
		AStaticMeshActor* Actor = McpHandlerUtils::GetEditorWorld()->SpawnActor<AStaticMeshActor>(ExtractVectorField(Payload, TEXT("location"), FVector::ZeroVector), FRotator::ZeroRotator);
		Actor->GetStaticMeshComponent()->SetStaticMesh(Mesh);
		Actor->SetActorLabel(Mesh->GetName());
		Result->SetStringField(TEXT("actorName"), Actor->GetActorLabel());
	}
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Baked %s playing %s into %s: %d vertices, %d frames; %s."), *Source->GetName(), *Animation->GetName(), *Mesh->GetName(),
		Baked.Layout.Vertices, Baked.Layout.Frames, *Result->GetStringField(TEXT("verdict"))), Result);
	return true;
}
} // namespace McpVat
