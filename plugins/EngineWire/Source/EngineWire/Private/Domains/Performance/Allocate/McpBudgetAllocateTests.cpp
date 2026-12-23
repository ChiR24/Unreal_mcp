// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Performance/Allocate/McpBudgetAllocate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Domains/Performance/Allocate/McpBudgetAllocateCall.h"
#include "Engine/Texture2D.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBudgetAllocateTest, "EngineWire.Performance.BudgetAllocate.KnownAnswers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// A 2048 texture on one wall of 12 square metres at PerMetre texels a metre, its mips as an uncompressed chain.
McpBudgetAllocate::FTexture Wall(double PerMetre)
{
	McpBudgetAllocate::FTexture Texture;
	Texture.Side = 2048;
	for (int32 Side = 2048; Side >= 1; Side /= 2)
	{
		Texture.MipBytes.Add(double(Side) * Side * 4.0);
	}
	Texture.Uses.Add({12.0, PerMetre});
	return Texture;
}

// A mesh of four LODs halving its triangles, on one 12 square metre use; each LOD's bytes follow its triangles.
McpBudgetAllocate::FMesh Rock(double Triangles)
{
	McpBudgetAllocate::FMesh Mesh;
	for (int32 Lod = 0; Lod < 4; ++Lod)
	{
		Mesh.LodTriangles.Add(Triangles / double(1 << Lod));
		Mesh.LodBytes.Add(Triangles / double(1 << Lod) * 100.0);
	}
	Mesh.Uses.Add({12.0, FMath::Sqrt(Triangles / 12.0)});
	return Mesh;
}
} // namespace

bool FMcpBudgetAllocateTest::RunTest(const FString&)
{
	namespace Alloc = McpBudgetAllocate;
	const double Target = 1024.0;
	const Alloc::FTexture Sharp = Wall(2048.0);
	TestEqual(TEXT("a mip dropped above the target loses nothing"), Alloc::LossAt(Sharp, 1, Target), 0.0);
	TestEqual(TEXT("each mip below it costs the area once"), Alloc::LossAt(Sharp, 2, Target), 12.0);
	TestEqual(TEXT("and the next the same again"), Alloc::LossAt(Sharp, 3, Target), 24.0);

	// Four alike walls at the target, a budget a quarter-mip each short of full: one mip off each, not two off two.
	TArray<Alloc::FTexture> Walls = {Wall(1024.0), Wall(1024.0), Wall(1024.0), Wall(1024.0)};
	double Full = 0.0;
	for (const Alloc::FTexture& Texture : Walls)
	{
		Full += Alloc::BytesAt(Texture, 0);
	}
	Alloc::FProblem Four;
	Four.Textures = Walls;
	Four.TextureBudget = Full * 0.3;
	Four.TexelTarget = Target;
	const Alloc::FPlan Plan = Alloc::Allocate(Four);
	TestTrue(TEXT("the plan fits"), Plan.bFits);
	for (int32 At = 0; At < Walls.Num(); ++At)
	{
		TestEqual(FString::Printf(TEXT("wall %d drops one mip"), At), Plan.Drops[At], 1);
	}
	TestEqual(TEXT("losing one mip of the four walls' 48 square metres"), Plan.Loss, 48.0);

	// Meshes: a LOD keeping a quarter of the triangles halves the detail across a metre, one octave.
	const Alloc::FMesh Dense = Rock(48000.0);
	const double Detail = Dense.Uses[0].PerMetre;
	TestEqual(TEXT("a LOD at a quarter of the triangles loses one octave of the area"), Alloc::MeshLossAt(Dense, 2, Detail), 12.0, 1e-9);
	TestEqual(TEXT("detail past the target costs nothing to lose"), Alloc::MeshLossAt(Dense, 2, Detail / 2.0), 0.0, 1e-9);
	TestEqual(TEXT("a cap of half the triangles drops the first LOD"), Alloc::MeshDropForCap(Dense, 24000.0), 1);

	// One asset budget over both kinds: the plan takes bytes where they lose least. A texture far past the target and a
	// dense mesh at its target, the budget only fitting one of them full: the texture drops, the mesh stays whole.
	Alloc::FProblem Both;
	Both.Textures = {Wall(4096.0)};
	Both.Meshes = {Rock(48000.0)};
	Both.TexelTarget = 1024.0;
	Both.MeshTarget = Detail;
	const double TextureFull = Alloc::BytesAt(Both.Textures[0], 0), MeshFull = Alloc::MeshBytesAt(Both.Meshes[0], 0);
	Both.AssetBudget = MeshFull + TextureFull / 8.0;
	const Alloc::FPlan Joint = Alloc::Allocate(Both);
	TestTrue(TEXT("the joint plan fits the asset budget"), Joint.bFits);
	TestEqual(TEXT("the mesh keeps its first LOD"), Joint.MeshDrops[0], 0);
	TestEqual(TEXT("the texture drops the two mips it had to spare, losing nothing"), Joint.Loss, 0.0);
	// A mesh budget of its own as well: now the mesh must drop a LOD whatever the asset budget leaves.
	Both.MeshBudget = MeshFull * 0.6;
	const Alloc::FPlan Split = Alloc::Allocate(Both);
	TestTrue(TEXT("every budget holds"), Split.bFits && Split.MeshBytes <= Both.MeshBudget);
	TestEqual(TEXT("the mesh drops one LOD"), Split.MeshDrops[0], 1);
	// The caps pay more: one triangle cap and one size cap for all.
	const Alloc::FPlan Caps = Alloc::CapAt(Both);
	TestTrue(TEXT("the caps fit too"), Caps.bFits);
	TestTrue(TEXT("and lose no less than the allocation"), Caps.Loss >= Split.Loss - 1e-9);

	// A coarser LOD frees no texture: the streamer wants each texture's mips by its components' bounds and the slot's
	// UV density, every slot, whatever LOD they draw. Only the mesh's bytes fall.
	Alloc::FProblem Coarse;
	Coarse.Textures = {Wall(1024.0), Wall(1024.0)};
	Coarse.Meshes = {Rock(48000.0)};
	Coarse.TexelTarget = 1024.0;
	Coarse.MeshTarget = Detail;
	Alloc::FPlan First, Last;
	First.Drops = Last.Drops = {0, 0};
	First.MeshDrops = {0};
	Last.MeshDrops = {Alloc::MeshMaxDrop(Coarse.Meshes[0])};
	Alloc::Price(Coarse, First);
	Alloc::Price(Coarse, Last);
	TestEqual(TEXT("the textures cost the same at the last LOD"), Last.Bytes, First.Bytes, 1e-9);
	TestTrue(TEXT("and the mesh less"), Last.MeshBytes < First.MeshBytes);

	// Views: what a use wants is what they see, weighed by the pixels it covers. A 2048 texel-a-metre wall half seen
	// close (wanting 2048, over 6 units of pixels) and half far (wanting 512, 6 units): one mip dropped costs the close
	// half an octave, three cost it three and the far half one.
	Alloc::FTexture Seen = Wall(2048.0);
	Seen.Uses[0].Needs = {FVector2f(11.f, 6.f), FVector2f(9.f, 6.f)};
	TestEqual(TEXT("one mip costs the close half one octave"), Alloc::LossAt(Seen, 1, 0.0), 6.0, 1e-6);
	TestEqual(TEXT("three cost it three, and the far half one"), Alloc::LossAt(Seen, 3, 0.0), 24.0, 1e-6);
	// A mesh the nearest view draws at its second LOD loses nothing to dropping the first; a use no view sees, nothing.
	Alloc::FMesh Far = Rock(48000.0);
	Far.Uses[0].ViewLods = {1, INDEX_NONE};
	Far.Uses[0].ViewPixels = {12.f, 0.f};
	Far.Uses[0].ViewPixelsPerCm = {2.f, 0.f};
	TestEqual(TEXT("a LOD no view draws costs nothing"), Alloc::MeshLossAt(Far, 1, 0.0), 0.0, 1e-9);
	TestEqual(TEXT("unmeasured, from the second LOD to the fourth (a quarter of the triangles): one octave"), Alloc::MeshLossAt(Far, 3, 0.0), 12.0, 1e-9);
	// Measured: the second LOD strays 1 cm (2 pixels there), the fourth 4 cm (8 pixels): two octaves over 12 pixels.
	Far.LodDeviation = {{0.0}, {1.0}, {2.0}, {4.0}};
	TestEqual(TEXT("the fourth LOD strays two octaves of pixels further"), Alloc::MeshLossAt(Far, 3, 0.0), 24.0, 1e-6);
	TestEqual(TEXT("within a pixel costs nothing"), Alloc::MeshLossAt(Far, 1, 0.0), 0.0, 1e-9);
	Far.Uses[0].ViewLods = {INDEX_NONE, INDEX_NONE};
	TestEqual(TEXT("an unseen use loses nothing"), Alloc::MeshLossAt(Far, 3, 0.0), 0.0, 1e-9);
	// A per-view triangle budget: the view draws the mesh at its first LOD; 30000 triangles leaves the second.
	Alloc::FProblem Drawn;
	Drawn.Meshes = {Rock(48000.0)};
	Drawn.Meshes[0].Uses[0].ViewLods = {0};
	Drawn.Meshes[0].Uses[0].ViewPixels = {12.f};
	Drawn.Meshes[0].Uses[0].ViewPixelsPerCm = {1.f};
	Drawn.Views = {TEXT("near")};
	Drawn.TexelTarget = Drawn.MeshTarget = 0.0;
	Drawn.TrianglesPerView = 30000.0;
	const Alloc::FPlan Viewed = Alloc::Allocate(Drawn);
	TestTrue(TEXT("the view's triangles fit"), Viewed.bFits && Viewed.RowUse.Num() == 1 && Viewed.RowUse[0] <= 30000.0);
	TestEqual(TEXT("by dropping the first LOD"), Viewed.MeshDrops[0], 1);
	// Its frame time through a fitted model: 4 ms base, 0.1 ms per thousand triangles; 7 ms allows 30000 triangles.
	Drawn.TrianglesPerView = 0.0;
	Drawn.FrameMs = 7.0;
	Drawn.Frame.BaseMs = 4.0;
	Drawn.Frame.MsPerTriangle = 1e-4;
	const Alloc::FPlan Timed = Alloc::Allocate(Drawn);
	TestTrue(TEXT("the frame model fits"), Timed.bFits && Timed.MeshDrops[0] == 1);

	// A use whose component sets its own MinLOD draws at it whatever MinLOD the mesh is given: no drop changes it.
	Alloc::FProblem Own;
	Own.Meshes = {Rock(48000.0)};
	Own.Meshes[0].Uses[0].OwnMinLOD = 1;
	Own.Meshes[0].Uses[0].ViewLods = {0};
	Own.Meshes[0].Uses[0].ViewPixels = {12.f};
	Own.Meshes[0].Uses[0].ViewPixelsPerCm = {1.f};
	Own.Views = {TEXT("near")};
	Own.TrianglesPerView = 1.0;
	TestEqual(TEXT("its own MinLOD loses nothing to the mesh's, modelled"), Alloc::MeshLossAt(Own.Meshes[0], 3, Detail), 0.0, 1e-9);
	TestEqual(TEXT("nor seen by the views"), Alloc::MeshLossAt(Own.Meshes[0], 3, 0.0), 0.0, 1e-9);
	for (int32 Drop = 0; Drop <= Alloc::MeshMaxDrop(Own.Meshes[0]); ++Drop)
	{
		TestEqual(FString::Printf(TEXT("it draws its own LOD's triangles at drop %d"), Drop),
			Alloc::MeshUse(Own, Alloc::RowsOf(Own)[0], 0, Drop), Own.Meshes[0].LodTriangles[1]);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBudgetAllocateMeasureStateTest, "EngineWire.Performance.BudgetAllocate.MeasureState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// What a measure sets and puts back: every texture at LODBias 0 and every followed component at LOD 0 before the drops
// are rendered, whatever they were, then each exactly as found, a component's own MinLOD value included.
bool FMcpBudgetAllocateMeasureStateTest::RunTest(const FString&)
{
	namespace Alloc = McpBudgetAllocate;
	UTexture2D* Texture = UTexture2D::CreateTransient(64, 64);
	UStaticMeshComponent* Follows = NewObject<UStaticMeshComponent>(GetTransientPackage());
	if (!TestNotNull(TEXT("a transient texture"), Texture) || !TestNotNull(TEXT("a component"), Follows))
	{
		return false;
	}
	Texture->LODBias = 2;
	Follows->bOverrideMinLOD = false;
	Follows->MinLOD = 3; // set by a designer, unused while the override is off
	Alloc::FProblem Problem;
	Problem.Textures = {Wall(1024.0)};
	Problem.Textures[0].Texture = Texture;
	Problem.Textures[0].LODBias = 2;
	Problem.Meshes = {Rock(48000.0)};
	Problem.Meshes[0].MinLOD = 1;
	Alloc::FHeldComponents Held;
	Held.Add(0).Add({Follows, false, 3});

	Alloc::SetFullDetail(Problem, Held);
	TestEqual(TEXT("the texture is rendered from full detail"), Texture->LODBias, 0);
	TestTrue(TEXT("the component draws from the first LOD"), Follows->bOverrideMinLOD && Follows->MinLOD == 0);
	Alloc::SetTextureDrop(Problem, 0, 1);
	Alloc::SetMeshDrop(Problem, Held, 0, 2);
	TestEqual(TEXT("a texture drop is its absolute LODBias"), Texture->LODBias, 1);
	TestEqual(TEXT("a mesh drop is its absolute MinLOD"), Follows->MinLOD, 2);

	Alloc::PutBack(Problem, Held);
	TestEqual(TEXT("the texture's LODBias is put back"), Texture->LODBias, 2);
	TestTrue(TEXT("the component's override and MinLOD are put back as found"), !Follows->bOverrideMinLOD && Follows->MinLOD == 3);
	return true;
}
#endif
