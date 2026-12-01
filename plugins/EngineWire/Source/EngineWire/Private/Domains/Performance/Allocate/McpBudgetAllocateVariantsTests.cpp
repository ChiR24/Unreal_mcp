// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Performance/Allocate/McpBudgetAllocate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBudgetAllocateVariantsTest, "EngineWire.Performance.BudgetAllocateVariants",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
namespace Alloc = McpBudgetAllocate;

// A 2048 texture, its mips an uncompressed chain, with one 12 square metre use at 1024 texels a metre on Group's
// Candidate.
Alloc::FTexture Sheet(int32 Group, int32 Candidate)
{
	Alloc::FTexture Texture;
	Texture.Side = 2048;
	for (int32 Side = 2048; Side >= 1; Side /= 2)
	{
		Texture.MipBytes.Add(double(Side) * Side * 4.0);
	}
	Alloc::FUse& Use = Texture.Uses.AddDefaulted_GetRef();
	Use.AreaM2 = 12.0;
	Use.PerMetre = 1024.0;
	Use.Group = Group;
	Use.Candidate = Candidate;
	return Texture;
}

// Two slot groups: the first draws material 0 (texture A) and may draw material 1 instead, the second draws material 1
// (texture B). B gets the use it would have on the first group's surface. Room for one texture whole and a little.
Alloc::FProblem TwoGroups(double SwapLoss)
{
	Alloc::FProblem Problem;
	Problem.Textures = {Sheet(0, 0), Sheet(1, 0)};
	Alloc::FUse Moved = Problem.Textures[1].Uses[0];
	Moved.Group = 0;
	Moved.Candidate = 1;
	Problem.Textures[1].Uses.Add(Moved);
	Problem.Materials.SetNum(2);
	Problem.Materials[0].Textures = {0};
	Problem.Materials[1].Textures = {1};
	Problem.Groups.SetNum(2);
	Problem.Groups[0].Candidates = {0, 1};
	Problem.Groups[0].SwapLoss = {0.0, SwapLoss};
	Problem.Groups[1].Candidates = {1};
	Problem.Groups[1].SwapLoss = {0.0};
	Problem.TexelTarget = 1024.0;
	Problem.TextureBudget = Alloc::BytesAt(Problem.Textures[0], 0) * 1.05;
	return Problem;
}
} // namespace

bool FMcpBudgetAllocateVariantsTest::RunTest(const FString&)
{
	// A drop's loss follows the picks: with the first group on material 1, B is drawn on both surfaces.
	Alloc::FProblem Cheap = TwoGroups(5.0);
	const TArray<int32> Swapped = {1, 0};
	TestEqual(TEXT("B's first mip costs its own surface"), Alloc::LossAt(Cheap.Textures[1], 1, 1024.0), 12.0, 1e-9);
	TestEqual(TEXT("and both once the first group draws it"), Alloc::LossAt(Cheap.Textures[1], 1, 1024.0, &Swapped), 24.0, 1e-9);
	TestEqual(TEXT("A then loses nothing: nothing draws it"), Alloc::LossAt(Cheap.Textures[0], 3, 1024.0, &Swapped), 0.0, 1e-9);
	// A rendered drop is shared by the uses drawn now, by the views' pixels; a use only a pick would draw was not in the
	// render and takes the model's loss at the level's rendered-per-modelled rate.
	Alloc::FTexture Rendered = Cheap.Textures[1];
	Rendered.Measured = {0.0, 10.0};
	Rendered.RenderedPerModeled = 0.5;
	TestEqual(TEXT("a rendered drop, plus the picked use at the rate"), Alloc::LossAt(Rendered, 1, 1024.0, &Swapped), 10.0 + 0.5 * 12.0, 1e-9);
	const Alloc::FUse Second = Rendered.Uses[0];
	Rendered.Uses.Add(Second);
	for (Alloc::FUse& Use : Rendered.Uses)
	{
		Use.Needs = {FVector2f(10.f, Use.Candidate == 0 ? 100.f : 900.f)};
	}
	Rendered.Uses.Last().Needs = {FVector2f(10.f, 300.f)};
	TestEqual(TEXT("uses drawn now share it by the views' pixels"), Alloc::UseLossAt(Rendered, 0, 1, 0.0), 10.0 * 100.0 / 400.0, 1e-9);
	TestEqual(TEXT("and a picked use takes the rate"), Alloc::UseLossAt(Rendered, 1, 1, 0.0), 0.5 * 900.0, 1e-9);

	// Without variants both textures drop a mip (one octave on 24 square metres); with a cheap swap the first group draws
	// material 1, A goes unreferenced and costs nothing, and B stays whole.
	const Alloc::FPlan Alone = Alloc::Allocate(Cheap);
	TestTrue(TEXT("the plan without variants fits"), Alone.bFits);
	TestEqual(TEXT("dropping a mip of each"), Alone.Loss, 24.0, 1e-9);
	const Alloc::FPlan Dag = Alloc::AllocateVariants(Cheap, Alone);
	TestTrue(TEXT("the e-graph pick fits"), Dag.bFits);
	TestEqual(TEXT("the first group swaps"), Dag.Picks.IsValidIndex(0) ? Dag.Picks[0] : -1, 1);
	TestTrue(TEXT("A is unreferenced"), Dag.Used.IsValidIndex(0) && !Dag.Used[0]);
	TestEqual(TEXT("B is whole"), Dag.Drops[1], 0);
	TestEqual(TEXT("the only loss is the swap's"), Dag.Loss, 5.0, 1e-9);
	TestTrue(TEXT("the exact solve proves it optimal"), Dag.bOptimal);
	TestEqual(TEXT("its bound meets the loss"), Dag.LowerBound, 5.0, 0.01);
	TestEqual(TEXT("and one texture's bytes are paid"), Dag.Bytes, Alloc::BytesAt(Cheap.Textures[1], 0), 1e-6);
	TestTrue(TEXT("the bound holds"), Dag.LowerBound <= Dag.Loss + 1e-9);

	// A swap that changes the picture more than the drops do is not taken.
	const Alloc::FProblem Dear = TwoGroups(100.0);
	const Alloc::FPlan Kept = Alloc::AllocateVariants(Dear, Alloc::Allocate(Dear));
	TestEqual(TEXT("a costly swap is left"), Kept.Picks.IsValidIndex(0) ? Kept.Picks[0] : -1, 0);
	TestEqual(TEXT("and the drops stand"), Kept.Loss, 24.0, 1e-9);
	TestTrue(TEXT("the bound holds there too"), Kept.LowerBound <= Kept.Loss + 1e-9);

	// A texture something else draws (pinned) stays paid even when no pick samples it.
	Alloc::FProblem Held = TwoGroups(5.0);
	Held.Textures[0].bPinned = true;
	Alloc::FPlan Pinned;
	Pinned.Drops = {0, 0};
	Pinned.Picks = {1, 0};
	Alloc::Price(Held, Pinned);
	TestTrue(TEXT("a pinned texture is held"), Pinned.Used[0]);
	TestEqual(TEXT("and paid"), Pinned.Bytes, 2.0 * Alloc::BytesAt(Held.Textures[0], 0), 1e-6);
	return true;
}
#endif
