// Copyright (c) 2025 EngineWire Contributors

#include "Groom/McpGroom.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGroomTest, "EngineWire.Character.Groom", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// A closed sphere of radius Radius, its triangles facing out.
McpGroom::FSurface GrSphere(float Radius)
{
	TArray<FVector3f> Points;
	TArray<int32> Indices;
	constexpr int32 Rings = 16, Sides = 24;
	for (int32 Ring = 0; Ring <= Rings; ++Ring)
	{
		const float Polar = PI * Ring / Rings;
		for (int32 Side = 0; Side < Sides; ++Side)
		{
			const float Around = 2.f * PI * Side / Sides;
			Points.Add(Radius * FVector3f(FMath::Sin(Polar) * FMath::Cos(Around), FMath::Sin(Polar) * FMath::Sin(Around), FMath::Cos(Polar)));
		}
	}
	for (int32 Ring = 0; Ring < Rings; ++Ring)
	{
		for (int32 Side = 0; Side < Sides; ++Side)
		{
			const int32 A = Ring * Sides + Side, B = Ring * Sides + (Side + 1) % Sides, C = A + Sides, D = B + Sides;
			Indices.Append({A, C, B, B, C, D});
		}
	}
	McpGroom::FSurface Surface;
	Surface.Build(MoveTemp(Points), MoveTemp(Indices));
	return Surface;
}

TMap<FString, int32> GrCounts(const TSharedPtr<FJsonObject>& Verified, const TCHAR* Field)
{
	TMap<FString, int32> Out;
	for (const TSharedPtr<FJsonValue>& Row : Verified->GetArrayField(Field))
	{
		Out.Add(Row->AsObject()->GetStringField(TEXT("check")), static_cast<int32>(Row->AsObject()->GetNumberField(TEXT("count"))));
	}
	return Out;
}
} // namespace

bool FMcpGroomTest::RunTest(const FString& Parameters)
{
	const McpGroom::FSurface Head = GrSphere(10.f);
	TestTrue(TEXT("a point outside is in front"), FMath::IsNearlyEqual(Head.Nearest(FVector3f(0.f, 0.f, 15.f)), 5.0, 0.2));
	TestTrue(TEXT("the centre is behind"), Head.Nearest(FVector3f::ZeroVector) < -9.0);
	TestTrue(TEXT("the area is a sphere's"), FMath::IsNearlyEqual(Head.Area(), 4.0 * PI * 100.0, 15.0));

	McpGroom::FGrowth Growth;
	Growth.Strands = 400;
	Growth.LengthCm = 20.0;
	Growth.Droop = 1.0;
	McpGroom::FGroup Hair;
	Hair.Name = TEXT("Hair");
	Hair.Strands = McpGroom::Grow(Head, &Head, Growth);
	TestEqual(TEXT("every strand grown"), Hair.Strands.Num(), 400);
	const McpGroom::FLimits Limits;
	const TSharedPtr<FJsonObject> Grown = McpGroom::Verify({Hair}, &Head, Limits);
	TestEqual(TEXT("grown hair passes its own checks"), Grown->GetStringField(TEXT("verdict")), FString(TEXT("ok")));
	// Short straight strands grown inward: each point mirrored through its root.
	McpGroom::FGrowth Short = Growth;
	Short.LengthCm = 8.0;
	Short.LengthJitter = 0.0;
	Short.Droop = 0.0;
	McpGroom::FGroup Inward{TEXT("Inward"), McpGroom::Grow(Head, nullptr, Short)};
	for (int32 Strand = 0, Offset = 0; Strand < Inward.Strands.Num(); Offset += Inward.Strands.Counts[Strand++])
	{
		const FVector3f Root = Inward.Strands.Points[Offset];
		for (int32 Point = Offset; Point < Offset + Inward.Strands.Counts[Strand]; ++Point)
		{
			Inward.Strands.Points[Point] = 2.f * Root - Inward.Strands.Points[Point];
		}
	}
	TestEqual(TEXT("strands grown into the head are buried"), GrCounts(McpGroom::Verify({Inward}, &Head, Limits), TEXT("problems")).FindRef(TEXT("buried_strands")), 1);

	McpGroom::FGroup Floating = Hair;
	Floating.Name = TEXT("Floating");
	for (FVector3f& Point : Floating.Strands.Points)
	{
		Point.Z += 5.f;
	}
	McpGroom::FGroup Broken{TEXT("Broken")};
	Broken.Strands.Points = {FVector3f(0.f, 0.f, 10.f)};
	Broken.Strands.Counts = {1};
	Broken.Strands.Radius = {0.f};
	Broken.bSimulate = Broken.bImportedGuides = true;
	const TMap<FString, int32> Problems = GrCounts(McpGroom::Verify({Floating, Broken, McpGroom::FGroup{TEXT("Empty")}}, &Head, Limits), TEXT("problems"));
	TestEqual(TEXT("floating_roots"), Problems.FindRef(TEXT("floating_roots")), 1);
	TestEqual(TEXT("degenerate_strands"), Problems.FindRef(TEXT("degenerate_strands")), 1);
	TestEqual(TEXT("zero_width"), Problems.FindRef(TEXT("zero_width")), 1);
	TestEqual(TEXT("missing_guides"), Problems.FindRef(TEXT("missing_guides")), 1);
	TestEqual(TEXT("empty_group"), Problems.FindRef(TEXT("empty_group")), 1);
	TestEqual(TEXT("no_surface"), GrCounts(McpGroom::Verify({Hair}, nullptr, Limits), TEXT("notes")).FindRef(TEXT("no_surface")), 1);
	return true;
}
#endif
