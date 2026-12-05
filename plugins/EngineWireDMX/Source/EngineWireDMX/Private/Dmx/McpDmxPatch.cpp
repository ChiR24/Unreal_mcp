// Copyright (c) 2025 EngineWire Contributors

#include "Dmx/McpDmxPatch.h"

namespace McpDmxPatch
{
TArray<FClash> Check(const TArray<FPatch>& Patches)
{
	TArray<FClash> Out;
	TArray<int32> Order;
	for (int32 Index = 0; Index < Patches.Num(); ++Index)
	{
		if (Patches[Index].bUnusable || Patches[Index].Address <= 0)
		{
			continue;
		}
		const FPatch& Patch = Patches[Index];
		const int32 Last = Patch.Address + Patch.Footprint - 1;
		if (Patch.Footprint < 1 || Patch.Address > UniverseChannels || Last > UniverseChannels)
		{
			// The channels of the patch past 512: never more than its footprint, wherever it starts.
			Out.Add({Index, INDEX_NONE, Patch.Universe, FMath::Min(Patch.Address, UniverseChannels + 1), FMath::Min(Patch.Footprint, FMath::Max(0, Last - UniverseChannels))});
		}
		Order.Add(Index);
	}
	Order.Sort([&Patches](int32 A, int32 B)
	{
		return Patches[A].Universe != Patches[B].Universe ? Patches[A].Universe < Patches[B].Universe : Patches[A].Address < Patches[B].Address;
	});
	for (int32 I = 0; I < Order.Num(); ++I)
	{
		const FPatch& A = Patches[Order[I]];
		const int32 EndA = A.Address + A.Footprint;
		for (int32 J = I + 1; J < Order.Num() && Patches[Order[J]].Universe == A.Universe && Patches[Order[J]].Address < EndA; ++J)
		{
			const FPatch& B = Patches[Order[J]];
			const int32 Shared = FMath::Min(EndA, B.Address + B.Footprint) - B.Address;
			Out.Add({Order[I], Order[J], A.Universe, B.Address, Shared});
		}
	}
	Out.Sort([](const FClash& A, const FClash& B) { return A.Universe != B.Universe ? A.Universe < B.Universe : A.FirstChannel < B.FirstChannel; });
	return Out;
}

bool Assign(TArray<FPatch>& Patches, int32 FirstUniverse, int32 MaxUniverse, FString& OutError)
{
	// Taken channel ranges per universe, [start, end), kept sorted.
	TMap<int32, TArray<FIntPoint>> Taken;
	for (const FPatch& Patch : Patches)
	{
		if (!Patch.bUnusable && Patch.Address > 0)
		{
			Taken.FindOrAdd(Patch.Universe).Add(FIntPoint(Patch.Address, Patch.Address + Patch.Footprint));
		}
	}
	for (TPair<int32, TArray<FIntPoint>>& Pair : Taken)
	{
		Pair.Value.Sort([](const FIntPoint& A, const FIntPoint& B) { return A.X < B.X; });
	}
	int32 Universe = FMath::Max(1, FirstUniverse);
	int32 Floor = 1; // in the current universe, the channel after the last patch placed: a later one goes after it
	for (FPatch& Patch : Patches)
	{
		if (Patch.bUnusable || Patch.Address > 0)
		{
			continue;
		}
		if (Patch.Footprint < 1 || Patch.Footprint > UniverseChannels)
		{
			OutError = FString::Printf(TEXT("'%s' uses %d channels; a patch needs 1 to %d."), *Patch.Name, Patch.Footprint, UniverseChannels);
			return false;
		}
		// Fixtures stay in the order given: a later one never goes back to an earlier universe.
		bool bPlaced = false;
		for (; Universe <= MaxUniverse && !bPlaced; )
		{
			TArray<FIntPoint>& Ranges = Taken.FindOrAdd(Universe);
			int32 Start = Floor;
			int32 Slot = 0;
			for (; Slot < Ranges.Num(); ++Slot)
			{
				if (Ranges[Slot].Y <= Start)
				{
					continue; // wholly before where this patch may go
				}
				if (Ranges[Slot].X - Start >= Patch.Footprint)
				{
					break;
				}
				Start = FMath::Max(Start, Ranges[Slot].Y);
			}
			if (Start + Patch.Footprint - 1 <= UniverseChannels)
			{
				Patch.Universe = Universe;
				Patch.Address = Start;
				Ranges.Insert(FIntPoint(Start, Start + Patch.Footprint), Slot);
				Floor = Start + Patch.Footprint;
				bPlaced = true;
			}
			else
			{
				++Universe;
				Floor = 1;
			}
		}
		if (!bPlaced)
		{
			OutError = FString::Printf(TEXT("'%s' (%d channels) does not fit in universes %d to %d."), *Patch.Name, Patch.Footprint, FMath::Max(1, FirstUniverse), MaxUniverse);
			return false;
		}
	}
	return true;
}
} // namespace McpDmxPatch
