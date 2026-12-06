// Copyright (c) 2025 EngineWire Contributors
//
// Reading a vertex animation texture and the mesh that plays it: the texture's settings (by name, so every engine's
// compression list reads alike) and its source texels (every 8-, 16- and 32-bit source format, by name), and the mesh's lookup UVs as
// its render data holds them (already rounded to half floats unless it keeps full precision) and its bounds.

#include "Vat/McpVat.h"

#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "StaticMeshResources.h"

namespace McpVat
{
FTextureFacts ReadTexture(UTexture2D& Texture, TArray<FVector3f>* OutValues, FBox* OutRange)
{
	FTextureFacts Out;
	Out.Path = Texture.GetPathName();
	Out.Compression = StaticEnum<TextureCompressionSettings>()->GetNameStringByValue(Texture.CompressionSettings);
	Out.bFloat = Out.Compression == TEXT("TC_HDR") || Out.Compression == TEXT("TC_HDR_F32");
	Out.bEightBit = Out.Compression == TEXT("TC_VectorDisplacementmap");
	Out.Width = Texture.Source.GetSizeX();
	Out.Height = Texture.Source.GetSizeY();
	Out.bSRGB = Texture.SRGB;
	// NoMipmaps builds the top mip only; LeaveExistingMips keeps the source's own (mipped when it carries more than one);
	// every other setting generates them. A source carrying its own mips was read as unmipped.
	Out.bMips = Texture.MipGenSettings == TMGS_LeaveExistingMips ? Texture.Source.GetNumMips() > 1 : Texture.MipGenSettings != TMGS_NoMipmaps;
	Out.bNearest = Texture.Filter == TF_Nearest;
	const bool bPowerOfTwo = FMath::IsPowerOfTwo(Out.Width) && FMath::IsPowerOfTwo(Out.Height);
	Out.bResized = (Texture.PowerOfTwoMode != ETexturePowerOfTwoSetting::None && !bPowerOfTwo) || (Texture.MaxTextureSize > 0 && Texture.MaxTextureSize < FMath::Max(Out.Width, Out.Height))
		|| Texture.LODBias > 0;
	// Decoded by the format's name, so an engine's later formats read where it has them: 8-bit grey and BGRA, 16-bit
	// grey and RGBA (unsigned normalised), half and full float in one or four channels, shared-exponent BGRE8.
	Out.SourceFormat = StaticEnum<ETextureSourceFormat>()->GetNameStringByValue(Texture.Source.GetFormat());
	const FString& F = Out.SourceFormat;
	TArray64<uint8> Raw;
	const int32 Bytes = Texture.Source.GetBytesPerPixel();
	const bool bKnown = F == TEXT("TSF_G8") || F == TEXT("TSF_BGRA8") || F == TEXT("TSF_BGRE8") || F == TEXT("TSF_G16") || F == TEXT("TSF_RGBA16") || F == TEXT("TSF_RGBA16F")
		|| F == TEXT("TSF_R16F") || F == TEXT("TSF_RGBA32F") || F == TEXT("TSF_R32F");
	if (!OutValues || !bKnown || !Texture.Source.GetMipData(Raw, 0) || Raw.Num() < static_cast<int64>(Out.Width) * Out.Height * Bytes)
	{
		return Out;
	}
	OutValues->SetNumUninitialized(Out.Width * Out.Height);
	for (int32 Texel = 0; Texel < OutValues->Num(); ++Texel)
	{
		const uint8* At = Raw.GetData() + static_cast<int64>(Texel) * Bytes;
		FVector3f& V = (*OutValues)[Texel];
		if (F == TEXT("TSF_G8"))
		{
			V = FVector3f(At[0] / 255.f);
		}
		else if (F == TEXT("TSF_BGRA8"))
		{
			V = FVector3f(At[2] / 255.f, At[1] / 255.f, At[0] / 255.f);
		}
		else if (F == TEXT("TSF_BGRE8"))
		{
			const FLinearColor C = FColor(At[2], At[1], At[0], At[3]).FromRGBE();
			V = FVector3f(C.R, C.G, C.B);
		}
		else if (F == TEXT("TSF_G16") || F == TEXT("TSF_RGBA16"))
		{
			const uint16* Word = reinterpret_cast<const uint16*>(At);
			V = F == TEXT("TSF_G16") ? FVector3f(Word[0] / 65535.f) : FVector3f(Word[0] / 65535.f, Word[1] / 65535.f, Word[2] / 65535.f);
		}
		else if (F == TEXT("TSF_RGBA16F") || F == TEXT("TSF_R16F"))
		{
			const FFloat16* Half = reinterpret_cast<const FFloat16*>(At);
			V = F == TEXT("TSF_R16F") ? FVector3f(Half[0].GetFloat()) : FVector3f(Half[0].GetFloat(), Half[1].GetFloat(), Half[2].GetFloat());
		}
		else
		{
			const float* Full = reinterpret_cast<const float*>(At);
			V = F == TEXT("TSF_R32F") ? FVector3f(Full[0]) : FVector3f(Full[0], Full[1], Full[2]);
		}
	}
	Out.bDecoded = true;
	if (OutRange)
	{
		*OutRange = FBox(ForceInit);
		for (const FVector3f& Value : *OutValues)
		{
			*OutRange += FVector(Value);
		}
	}
	return Out;
}

FMeshFacts ReadMesh(UStaticMesh& Mesh, int32 Channel)
{
	FMeshFacts Out;
	Out.Path = Mesh.GetPathName();
	const FStaticMeshRenderData* Render = Mesh.GetRenderData();
	if (!Render || Render->LODResources.IsEmpty())
	{
		return Out;
	}
	const FStaticMeshLODResources& Lod = Render->LODResources[0];
	const FStaticMeshVertexBuffer& Buffer = Lod.VertexBuffers.StaticMeshVertexBuffer;
	Out.Channels = static_cast<int32>(Buffer.GetNumTexCoords());
	Out.Channel = Channel >= 0 ? Channel : Out.Channels - 1;
	Out.bFullPrecisionUVs = Buffer.GetUseFullPrecisionUVs();
	if (const FStructProperty* Nanite = CastField<FStructProperty>(UStaticMesh::StaticClass()->FindPropertyByName(TEXT("NaniteSettings"))))
	{
		const FBoolProperty* Enabled = CastField<FBoolProperty>(Nanite->Struct->FindPropertyByName(TEXT("bEnabled")));
		Out.bNanite = Enabled && Enabled->GetPropertyValue_InContainer(Nanite->ContainerPtrToValuePtr<void>(&Mesh));
	}
	for (uint32 Vertex = 0; Vertex < Lod.VertexBuffers.PositionVertexBuffer.GetNumVertices(); ++Vertex)
	{
		Out.Rest += FVector(Lod.VertexBuffers.PositionVertexBuffer.VertexPosition(Vertex));
		if (Out.Channel >= 0 && Out.Channel < Out.Channels)
		{
			Out.Lookups.Add(Buffer.GetVertexUV(Vertex, Out.Channel));
		}
	}
	Out.Bounds = Mesh.GetBounds().GetBox();
	return Out;
}

} // namespace McpVat
