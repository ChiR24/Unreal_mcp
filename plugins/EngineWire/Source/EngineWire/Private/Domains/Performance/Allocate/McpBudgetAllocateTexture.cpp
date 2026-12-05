// Copyright (c) 2025 EngineWire Contributors
//
// A texture's side of allocate_budgets (McpBudgetAllocate.h): the bytes it keeps at a drop, the most it may drop, the
// density its uses want, and what they lose at a drop: modelled from the surfaces drawing it, or rendered on the views.
// With variant materials, a use counts only while its slot group picks the material drawing it there.

#include "Domains/Performance/Allocate/McpBudgetAllocate.h"

namespace McpBudgetAllocate
{
namespace
{
constexpr int32 SmallestSide = 32;

bool Active(const FUse& Use, const TArray<int32>* Picks)
{
	if (Use.Group == INDEX_NONE)
	{
		return true;
	}
	const int32 Pick = Picks && Picks->IsValidIndex(Use.Group) ? (*Picks)[Use.Group] : 0;
	return Pick == Use.Candidate;
}
} // namespace

double TargetOf(const TArray<FTexture>& Textures, double ManifestTarget)
{
	if (ManifestTarget > 0.0)
	{
		return ManifestTarget;
	}
	TArray<double> All;
	for (const FTexture& Texture : Textures)
	{
		for (const FUse& Use : Texture.Uses)
		{
			if (Use.Candidate == 0)
			{
				All.Add(Use.PerMetre);
			}
		}
	}
	All.Sort();
	return All.IsEmpty() ? 1.0 : All[All.Num() / 2];
}

int32 MaxDrop(const FTexture& Texture)
{
	int32 Drop = 0;
	while (Drop + 1 < Texture.MipBytes.Num() && (Texture.Side >> (Drop + 1)) >= SmallestSide)
	{
		++Drop;
	}
	return Drop;
}

double BytesAt(const FTexture& Texture, int32 Drop)
{
	double Sum = 0.0;
	for (int32 Mip = FMath::Clamp(Drop, 0, Texture.MipBytes.Num() - 1); Mip < Texture.MipBytes.Num(); ++Mip)
	{
		Sum += Texture.MipBytes[Mip];
	}
	return Sum;
}

namespace
{
// Mips short of the target: each halving of the density below it costs the same, as each takes away an octave of
// detail. Counting wanted texels instead made the second mip dropped cost a fifth of the first, so a plan dropped a
// few textures to a smear rather than many by one mip, which looked far worse than the count said.
double Modeled(const FUse& Use, int32 Drop, double Target)
{
	const auto Short = [](double PerMetre, double Wanted) { return PerMetre > 0.0 ? FMath::Max(0.0, FMath::Log2(Wanted / PerMetre)) : 0.0; };
	if (Target > 0.0)
	{
		return Use.AreaM2 * (Short(Use.PerMetre / double(1 << Drop), Target) - Short(Use.PerMetre, Target));
	}
	double Loss = 0.0;
	for (const FVector2f& Need : Use.Needs) // what the views want: each bin its own target
	{
		const double Wanted = FMath::Pow(2.0, double(Need.X));
		Loss += Need.Y * (Short(Use.PerMetre / double(1 << Drop), Wanted) - Short(Use.PerMetre, Wanted));
	}
	return Loss;
}

double Seen(const FUse& Use, double Target)
{
	double Sum = Target > 0.0 ? Use.AreaM2 : 0.0; // no views: the area stands in for the pixels
	for (const FVector2f& Need : Target > 0.0 ? TArray<FVector2f>() : Use.Needs)
	{
		Sum += Need.Y;
	}
	return Sum;
}
} // namespace

double UseLossAt(const FTexture& Texture, int32 UseAt, int32 Drop, double Target)
{
	const FUse& Use = Texture.Uses[UseAt];
	if (!Texture.Measured.IsValidIndex(Drop))
	{
		return Modeled(Use, Drop, Target);
	}
	// Rendered over the pixels drawing it now, each use drawn now loses its share of them: the views' pixels, not the
	// surface's area, as a far bishop's square metre is a few pixels and a near one's thousands. A use only a pick
	// would draw was not in the render, so it takes the model's loss at the level's rendered-per-modelled rate.
	if (!Active(Use, nullptr))
	{
		return Texture.RenderedPerModeled * Modeled(Use, Drop, Target);
	}
	double Now = 0.0;
	for (const FUse& Other : Texture.Uses)
	{
		Now += Active(Other, nullptr) ? Seen(Other, Target) : 0.0;
	}
	return Now > 0.0 ? Texture.Measured[Drop] * Seen(Use, Target) / Now : 0.0;
}

double ModeledNow(const FTexture& Texture, int32 Drop, double Target)
{
	double Loss = 0.0;
	for (const FUse& Use : Texture.Uses)
	{
		Loss += Active(Use, nullptr) ? Modeled(Use, Drop, Target) : 0.0;
	}
	return Loss;
}

double LossAt(const FTexture& Texture, int32 Drop, double Target, const TArray<int32>* Picks)
{
	double Loss = 0.0;
	for (int32 At = 0; At < Texture.Uses.Num(); ++At)
	{
		Loss += Active(Texture.Uses[At], Picks) ? UseLossAt(Texture, At, Drop, Target) : 0.0;
	}
	return Loss;
}
} // namespace McpBudgetAllocate
