// Copyright (c) 2025 EngineWire Contributors
//
// verify_vertex_animation: the checks on a vertex animation texture and the static mesh that plays it. A VAT breaks in
// known ways. The texture must hold its values exactly: block compression, sRGB, mips and a resize to a power of two
// each move vertices (filtering only matters off a texel centre, so it is a note, as are 8-bit positions, which round
// to 1/255 of the range). Each vertex's lookup UV must land on its texel centre: stored as half floats (the default for
// UVs), a coordinate near 1 is only good to 1/2048, so a texture wider than about 1024 needs full-precision UVs. The
// mesh's bounds must hold the animation, or it is culled while still on screen. Given the animation it was baked
// from, the texture is compared with it frame by frame (a stale or lossy bake drifts).

#include "Vat/McpVat.h"

#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"

namespace McpVat
{
namespace
{
void CheckTexture(const FTextureFacts& Texture, const TCHAR* Role, bool bPositions, TArray<TSharedPtr<FJsonValue>>& Problems, TArray<TSharedPtr<FJsonValue>>& Notes)
{
	using McpFindings::Finding;
	const FString At = FString::Printf(TEXT("%s %s"), Role, *Texture.Path);
	Finding(Problems, TEXT("compressed_texture"), Texture.bFloat || Texture.bEightBit ? 0 : 1, FString::Printf(TEXT("%s compression %s: block compression moves every vertex. Use HDR (16-bit float) or HDR F32."), Role, *Texture.Compression), {At});
	Finding(Problems, TEXT("srgb_texture"), Texture.bSRGB ? 1 : 0, FString::Printf(TEXT("The %s texture is sRGB: its values are bent by the gamma curve."), Role), {At});
	Finding(Problems, TEXT("mipmapped_texture"), Texture.bMips ? 1 : 0, FString::Printf(TEXT("The %s texture has mips: at a distance (or while streaming) vertices read averaged neighbours. Set NoMipmaps."), Role), {At});
	Finding(Problems, TEXT("resized_texture"), Texture.bResized ? 1 : 0, FString::Printf(TEXT("The %s texture is resized from its source (power-of-two or maximum size): lookups land on the wrong texels."), Role), {At});
	Finding(Notes, TEXT("filtered_texture"), Texture.bNearest ? 0 : 1, FString::Printf(TEXT("The %s texture filters: a lookup off its texel centre blends in the neighbouring vertex. Nearest is safer."), Role), {At});
	Finding(Notes, TEXT("eight_bit_positions"), bPositions && Texture.bEightBit ? 1 : 0, TEXT("8-bit positions round each offset to 1/255 of the motion's range."), {At});
}

// The lookup as the GPU reads it: a half float unless the mesh keeps full-precision UVs.
float AsStored(float Value, bool bFull)
{
	return bFull ? Value : FFloat16(Value).GetFloat();
}

TArray<TSharedPtr<FJsonValue>> Triple(const FVector& Value)
{
	return {MakeShared<FJsonValueNumber>(McpFindings::Round(Value.X, 0.01)), MakeShared<FJsonValueNumber>(McpFindings::Round(Value.Y, 0.01)), MakeShared<FJsonValueNumber>(McpFindings::Round(Value.Z, 0.01))};
}
} // namespace

FLayout LayoutFor(int32 Vertices, int32 Frames, int32 MaxWidth)
{
	FLayout Out;
	Out.Vertices = Vertices;
	Out.Frames = Frames;
	Out.RowsPerFrame = FMath::Max(1, FMath::DivideAndRoundUp(Vertices, MaxWidth));
	Out.Width = FMath::Max(1, FMath::DivideAndRoundUp(Vertices, Out.RowsPerFrame));
	return Out;
}

TArray<double> Drift(const FLayout& Layout, const TArray<FVector3f>& Read, const FBake& Truth)
{
	TArray<double> Out;
	const int32 Vertices = FMath::Min(Layout.Vertices, Truth.Layout.Vertices);
	for (int32 Frame = 0; Frame < FMath::Min(Layout.Frames, Truth.Layout.Frames); ++Frame)
	{
		double Worst = 0.0;
		for (int32 Vertex = 0; Vertex < Vertices; ++Vertex)
		{
			const FIntPoint At = Layout.Texel(Vertex, Frame);
			Worst = FMath::Max(Worst, static_cast<double>(FVector3f::Distance(Read[At.Y * Layout.Width + At.X], Truth.Offsets[Frame * Truth.Layout.Vertices + Vertex])));
		}
		Out.Add(Worst);
	}
	return Out;
}

TSharedPtr<FJsonObject> Verify(const FTextureFacts* Position, const FBox* OffsetRange, const FTextureFacts* Normal, const FMeshFacts* Mesh,
	const TArray<double>* Drift, const FLimits& Limits)
{
	using McpFindings::Finding;
	TArray<TSharedPtr<FJsonValue>> Problems, Notes;
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	if (Position)
	{
		CheckTexture(*Position, TEXT("position"), true, Problems, Notes);
		Out->SetStringField(TEXT("positionTexture"), Position->Path);
		Out->SetNumberField(TEXT("width"), Position->Width);
		Out->SetNumberField(TEXT("height"), Position->Height);
	}
	if (Normal)
	{
		CheckTexture(*Normal, TEXT("normal"), false, Problems, Notes);
		Out->SetStringField(TEXT("normalTexture"), Normal->Path);
		Finding(Problems, TEXT("texture_size_mismatch"), Position && (Position->Width != Normal->Width || Position->Height != Normal->Height) ? 1 : 0,
			TEXT("The position and normal textures differ in size: one of them is not addressed by the lookups."));
	}
	if (Mesh)
	{
		Out->SetStringField(TEXT("meshPath"), Mesh->Path);
		Out->SetNumberField(TEXT("lookupChannel"), Mesh->Channel);
		Out->SetNumberField(TEXT("vertices"), Mesh->Lookups.Num());
		const bool bChannel = Mesh->Channel >= 0 && Mesh->Channel < Mesh->Channels;
		Finding(Problems, TEXT("no_lookup_channel"), bChannel ? 0 : 1, FString::Printf(TEXT("The mesh has %d UV channels: none at %d to look its vertices up by."), Mesh->Channels, Mesh->Channel));
		TArray<FString> Off, Outside;
		int32 MostRow = 0;
		for (int32 Vertex = 0; bChannel && Position && Vertex < Mesh->Lookups.Num(); ++Vertex)
		{
			const FVector2f Read(AsStored(Mesh->Lookups[Vertex].X, Mesh->bFullPrecisionUVs), AsStored(Mesh->Lookups[Vertex].Y, Mesh->bFullPrecisionUVs));
			const FVector2f Texel(Read.X * Position->Width - 0.5f, Read.Y * Position->Height - 0.5f);
			if (Read.X < 0.f || Read.X >= 1.f || Read.Y < 0.f || Read.Y >= 1.f)
			{
				Outside.Add(FString::Printf(TEXT("vertex %d at %.4f, %.4f"), Vertex, Read.X, Read.Y));
				continue;
			}
			MostRow = FMath::Max(MostRow, FMath::RoundToInt(Texel.Y));
			if (FMath::Abs(Texel.X - FMath::RoundToFloat(Texel.X)) > 0.25f || FMath::Abs(Texel.Y - FMath::RoundToFloat(Texel.Y)) > 0.25f)
			{
				Off.Add(FString::Printf(TEXT("vertex %d reads texel %.2f, %.2f"), Vertex, Texel.X, Texel.Y));
			}
		}
		Finding(Problems, TEXT("lookup_out_of_range"), Outside.Num(), TEXT("Lookups outside the texture: those vertices read nothing (or wrap onto another)."), Outside);
		Finding(Problems, TEXT("misaddressed_vertices"), Off.Num(), Mesh->bFullPrecisionUVs ? TEXT("Lookups off their texel centres: those vertices read a neighbour's motion.")
			: TEXT("Lookups off their texel centres once stored as half floats: turn on Use Full Precision UVs in the mesh's build settings."), Off);
		Finding(Notes, TEXT("nanite"), Mesh->bNanite ? 1 : 0, TEXT("Nanite is on: world position offset on Nanite costs more and needs it enabled per material; a plain mesh is the usual VAT target."));
		if (Position && bChannel)
		{
			Out->SetNumberField(TEXT("frames"), Position->Height / FMath::Max(1, MostRow + 1));
		}
		if (OffsetRange && OffsetRange->IsValid && Mesh->Rest.IsValid)
		{
			const FBox Animated(Mesh->Rest.Min + OffsetRange->Min, Mesh->Rest.Max + OffsetRange->Max);
			const FVector Over = (Animated.Max - Mesh->Bounds.Max).ComponentMax(Mesh->Bounds.Min - Animated.Min).ComponentMax(FVector::ZeroVector);
			Finding(Problems, TEXT("bounds_too_small"), Over.GetMax() > 1.0 ? 1 : 0, FString::Printf(TEXT("The animation leaves the mesh's bounds by up to %.0f cm: it is culled while still on screen. Extend the bounds (Positive/Negative Bounds Extension)."), Over.GetMax()));
		}
	}
	if (OffsetRange && OffsetRange->IsValid)
	{
		const TSharedPtr<FJsonObject> Range = MakeShared<FJsonObject>();
		Range->SetArrayField(TEXT("min"), Triple(OffsetRange->Min));
		Range->SetArrayField(TEXT("max"), Triple(OffsetRange->Max));
		Out->SetObjectField(TEXT("offsetRangeCm"), Range);
	}
	if (Drift)
	{
		TArray<FString> Drifted;
		double Worst = 0.0;
		for (int32 Frame = 0; Frame < Drift->Num(); ++Frame)
		{
			Worst = FMath::Max(Worst, (*Drift)[Frame]);
			if ((*Drift)[Frame] > Limits.ToleranceCm)
			{
				Drifted.Add(FString::Printf(TEXT("frame %d: %.2f cm"), Frame, (*Drift)[Frame]));
			}
		}
		Finding(Problems, TEXT("baked_drift"), Drifted.Num(), FString::Printf(TEXT("Frames where the texture is more than %.2f cm from the animation: the bake is stale or lossy."), Limits.ToleranceCm), Drifted);
		Out->SetNumberField(TEXT("maxDriftCm"), McpFindings::Round(Worst, 0.001));
	}
	Out->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	return Out;
}
} // namespace McpVat
