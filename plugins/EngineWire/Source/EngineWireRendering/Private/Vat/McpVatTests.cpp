// Copyright (c) 2025 EngineWire Contributors

#include "Vat/McpVat.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpVatTest, "EngineWire.Rendering.VertexAnimation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
McpVat::FTextureFacts VtTexture(int32 Width, int32 Height)
{
	McpVat::FTextureFacts Out;
	Out.Path = TEXT("/Game/T_Pos");
	Out.Compression = TEXT("TC_HDR");
	Out.Width = Width;
	Out.Height = Height;
	Out.bFloat = Out.bNearest = true;
	return Out;
}

McpVat::FMeshFacts VtMesh(const McpVat::FLayout& Layout, bool bFull)
{
	McpVat::FMeshFacts Out;
	Out.Path = TEXT("/Game/SM_Crowd");
	Out.Channels = 2;
	Out.Channel = 1;
	Out.bFullPrecisionUVs = bFull;
	for (int32 Vertex = 0; Vertex < Layout.Vertices; ++Vertex)
	{
		Out.Lookups.Add(Layout.Lookup(Vertex));
	}
	Out.Rest = FBox(FVector(-50), FVector(50));
	Out.Bounds = FBox(FVector(-80), FVector(80));
	return Out;
}

TMap<FString, int32> VtChecks(const TSharedPtr<FJsonObject>& Verified, const TCHAR* Field)
{
	TMap<FString, int32> Out;
	for (const TSharedPtr<FJsonValue>& Row : Verified->GetArrayField(Field))
	{
		Out.Add(Row->AsObject()->GetStringField(TEXT("check")), static_cast<int32>(Row->AsObject()->GetNumberField(TEXT("count"))));
	}
	return Out;
}
} // namespace

bool FMcpVatTest::RunTest(const FString& Parameters)
{
	const McpVat::FLimits Limits;
	const McpVat::FLayout Wide = McpVat::LayoutFor(10000, 4);
	TestEqual(TEXT("a frame wraps onto three rows"), Wide.RowsPerFrame, 3);
	TestEqual(TEXT("each 3334 wide"), Wide.Width, 3334);
	TestEqual(TEXT("vertex 9999 on frame 2"), Wide.Texel(9999, 2), FIntPoint(9999 % 3334, 2 * 3 + 2));

	const McpVat::FTextureFacts Texture = VtTexture(Wide.Width, Wide.Height());
	const FBox Range(FVector(-20), FVector(20));
	const McpVat::FMeshFacts Full = VtMesh(Wide, true);
	const TSharedPtr<FJsonObject> Sound = McpVat::Verify(&Texture, &Range, nullptr, &Full, nullptr, Limits);
	TestEqual(TEXT("a sound bake passes"), Sound->GetStringField(TEXT("verdict")), FString(TEXT("ok")));
	TestEqual(TEXT("and counts its frames"), static_cast<int32>(Sound->GetNumberField(TEXT("frames"))), 4);

	const McpVat::FMeshFacts Half = VtMesh(Wide, false);
	TestTrue(TEXT("half-float lookups miss their texels on a wide texture"), VtChecks(McpVat::Verify(&Texture, &Range, nullptr, &Half, nullptr, Limits), TEXT("problems")).FindRef(TEXT("misaddressed_vertices")) > 0);
	const McpVat::FLayout Narrow = McpVat::LayoutFor(200, 4);
	const McpVat::FTextureFacts Small = VtTexture(Narrow.Width, Narrow.Height());
	const McpVat::FMeshFacts NarrowHalf = VtMesh(Narrow, false);
	TestEqual(TEXT("but hit them on a narrow one"), VtChecks(McpVat::Verify(&Small, &Range, nullptr, &NarrowHalf, nullptr, Limits), TEXT("problems")).FindRef(TEXT("misaddressed_vertices")), 0);

	McpVat::FTextureFacts Bad = VtTexture(Wide.Width, Wide.Height());
	Bad.Compression = TEXT("TC_Default");
	Bad.bFloat = false;
	Bad.bSRGB = Bad.bMips = Bad.bResized = true;
	Bad.bNearest = false;
	const FBox Far(FVector(-20), FVector(20, 20, 90));
	McpVat::FMeshFacts Shifted = VtMesh(Wide, true);
	Shifted.Lookups[5].X += 0.5f / Wide.Width;
	Shifted.Lookups[6].Y = 1.2f;
	const TSharedPtr<FJsonObject> Broken = McpVat::Verify(&Bad, &Far, nullptr, &Shifted, nullptr, Limits);
	const TMap<FString, int32> Problems = VtChecks(Broken, TEXT("problems"));
	for (const TCHAR* Check : {TEXT("compressed_texture"), TEXT("srgb_texture"), TEXT("mipmapped_texture"), TEXT("resized_texture"), TEXT("misaddressed_vertices"), TEXT("lookup_out_of_range"), TEXT("bounds_too_small")})
	{
		TestEqual(Check, Problems.FindRef(Check), 1);
	}
	TestEqual(TEXT("filtering noted"), VtChecks(Broken, TEXT("notes")).FindRef(TEXT("filtered_texture")), 1);

	// A texture compared with its animation: exact, then one vertex a centimetre off on frame 3.
	McpVat::FBake Truth;
	Truth.Layout = Narrow;
	for (int32 Index = 0; Index < Narrow.Vertices * Narrow.Frames; ++Index)
	{
		Truth.Offsets.Add(FVector3f(0.f, 0.f, 0.25f * (Index / Narrow.Vertices)));
	}
	TArray<FVector3f> Read;
	Read.SetNumZeroed(Narrow.Width * Narrow.Height());
	for (int32 Frame = 0; Frame < Narrow.Frames; ++Frame)
	{
		for (int32 Vertex = 0; Vertex < Narrow.Vertices; ++Vertex)
		{
			const FIntPoint At = Narrow.Texel(Vertex, Frame);
			Read[At.Y * Narrow.Width + At.X] = Truth.Offsets[Frame * Narrow.Vertices + Vertex];
		}
	}
	TestEqual(TEXT("a faithful texture has no drift"), McpVat::Drift(Narrow, Read, Truth)[3], 0.0);
	Read[Narrow.Texel(17, 3).Y * Narrow.Width + Narrow.Texel(17, 3).X].X += 1.f;
	const TArray<double> Drifted = McpVat::Drift(Narrow, Read, Truth);
	TestEqual(TEXT("a stale vertex drifts"), Drifted[3], 1.0);
	TestEqual(TEXT("and is a problem"), VtChecks(McpVat::Verify(nullptr, nullptr, nullptr, nullptr, &Drifted, Limits), TEXT("problems")).FindRef(TEXT("baked_drift")), 1);
	return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
