// Copyright (c) 2025 EngineWire Contributors
//
// What allocate_budgets' views see of each surface (McpBudgetAllocate.h): per surface sample of a component (its
// mesh's first LOD triangles, McpBudgetAllocateSurface) and per view, the pixels a metre the view resolves there, if
// the sample lies in the view's frustum and a line trace from the view (complex collision) reaches it before anything
// else. A texture surface then wants, sample by sample, the texels a metre its nearest seeing view resolves, over the
// pixels it covers there (square metres times the square of that density); a mesh use, the LOD the engine draws it at
// in each view (its bounds' screen size against the mesh's LOD screen sizes and the scalability LOD distance scale,
// as ComputeStaticMeshLOD), over the pixels of its surface that view sees. A loss is so the picture's: a far wall's
// many square metres weigh the few pixels they cover, and a stand hidden behind the helmet on it weighs nothing.

#include "Domains/Performance/Allocate/McpBudgetAllocateSight.h"

#include "Domains/Performance/Allocate/McpBudgetAllocate.h"

#include "CollisionQueryParams.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "SceneManagement.h"
#include "StaticMeshResources.h"
#include "UnrealEngine.h"

namespace McpBudgetAllocate
{
namespace
{
constexpr double NearestM = 0.1; // closer than this, a surface is at the near plane
constexpr int32 MostTraces = 4000000; // for the whole level; past it a sample counts as seen, so its loss is overrated, never missed

// Whether the view reaches At on Component: nothing blocks the ray short of it (within a centimetre or a hundredth).
bool Reaches(const UWorld& World, const FView& View, const FVector& At, const UStaticMeshComponent& Component)
{
	const double Far = FVector::Dist(At, View.Origin);
	FCollisionQueryParams Params(SCENE_QUERY_STAT(McpBudgetSight), true);
	FHitResult Hit;
	if (!World.LineTraceSingleByChannel(Hit, View.Origin, At, ECC_Visibility, Params))
	{
		return true;
	}
	return Hit.Distance >= Far - FMath::Max(1.0, 0.01 * Far) || (Hit.GetComponent() == &Component && Hit.Distance >= Far - FMath::Max(2.0, 0.02 * Far));
}
} // namespace

const TArray<float>& SeenBy(FSight& Sight, const UStaticMeshComponent& Component, const FSurface& Surface)
{
	if (const TArray<float>* Known = Sight.Seen.Find(&Component))
	{
		return *Known;
	}
	TArray<float>& Out = Sight.Seen.Add(&Component);
	const int32 Views = Sight.Views.Num(), Samples = Surface.Centres.Num();
	Out.Init(0.f, Samples * Views);
	const UWorld* World = Component.GetWorld();
	const FTransform& Transform = Component.GetComponentTransform();
	const int32 Stride = FMath::Max(1, FMath::DivideAndRoundUp(Samples, Sight.MostTraced));
	for (int32 Sample = 0; Sample < Samples; ++Sample)
	{
		const FVector At = Transform.TransformPosition(FVector(Surface.Centres[Sample]));
		const int32 Traced = Sample / Stride * Stride; // this sample, or the traced one before it
		for (int32 View = 0; View < Views; ++View)
		{
			const FView& Seer = Sight.Views[View];
			if (!Seer.Frustum.IntersectSphere(At, 0.f))
			{
				continue;
			}
			bool bReached = true;
			if (Traced == Sample && Sight.Traces < MostTraces)
			{
				++Sight.Traces;
				bReached = !World || Reaches(*World, Seer, At, Component);
				Sight.Hidden += bReached ? 0 : 1;
			}
			else if (Traced != Sample)
			{
				bReached = Out[Traced * Views + View] > 0.f || !Seer.Frustum.IntersectSphere(Transform.TransformPosition(FVector(Surface.Centres[Traced])), 0.f);
			}
			if (bReached)
			{
				Out[Sample * Views + View] = float(Seer.PixelsAtMetre / FMath::Max(NearestM, FVector::Dist(At, Seer.Origin) / 100.0));
			}
		}
	}
	return Out;
}

TArray<FVector2f> NeedsOf(FSight& Sight, const UStaticMeshComponent& Component, const FSurface& Surface, int32 Slot, double SlotAreaM2, double& OutSeenM2)
{
	TMap<int32, double> Bins; // quarter octaves of the texels a metre wanted: the pixels wanting them
	OutSeenM2 = 0.0;
	const auto Want = [&Bins, &OutSeenM2](double Need, double Area) {
		if (Need > 0.0 && Area > 0.0)
		{
			Bins.FindOrAdd(FMath::RoundToInt(4.0 * FMath::Log2(Need))) += Area * Need * Need;
			OutSeenM2 += Area;
		}
	};
	const TArray<float>& Seen = SeenBy(Sight, Component, Surface);
	const int32 Views = Sight.Views.Num();
	const double Scale = Component.GetComponentTransform().GetMaximumAxisScale();
	bool bSampled = false;
	for (int32 Sample = 0; Sample < Surface.Slots.Num(); ++Sample)
	{
		if (Surface.Slots[Sample] == Slot)
		{
			double Need = 0.0;
			for (int32 View = 0; View < Views; ++View)
			{
				Need = FMath::Max(Need, double(Seen[Sample * Views + View]));
			}
			Want(Need, Surface.Areas[Sample] * Scale * Scale);
			bSampled = true;
		}
	}
	if (!bSampled) // no source triangles: the bounds at their nearest, untraced
	{
		const FBoxSphereBounds& Bounds = Component.Bounds;
		double Need = 0.0;
		for (const FView& View : Sight.Views)
		{
			if (View.Frustum.IntersectSphere(Bounds.Origin, float(Bounds.SphereRadius)))
			{
				Need = FMath::Max(Need, View.PixelsAtMetre / FMath::Max(NearestM, (FVector::Dist(Bounds.Origin, View.Origin) - Bounds.SphereRadius) / 100.0));
			}
		}
		Want(Need, SlotAreaM2);
	}
	TArray<FVector2f> Out;
	for (const TPair<int32, double>& Bin : Bins)
	{
		Out.Add(FVector2f(Bin.Key / 4.f, float(Bin.Value)));
	}
	return Out;
}

void ViewLodsOf(FSight& Sight, const UStaticMeshComponent& Component, const FSurface& Surface, double AreaM2, FUse& Use)
{
	const UStaticMesh* Mesh = Component.GetStaticMesh();
	const FStaticMeshRenderData* Render = Mesh ? Mesh->GetRenderData() : nullptr;
	const int32 Lods = Render ? FMath::Min(Render->LODResources.Num(), int32(MAX_STATIC_MESH_LODS)) : 0;
	const FBoxSphereBounds& Bounds = Component.Bounds;
	const float LodScale = GetCachedScalabilityCVars().StaticMeshLODDistanceScale;
	const double Scale = Component.GetComponentTransform().GetMaximumAxisScale();
	const TArray<float>& Seen = SeenBy(Sight, Component, Surface);
	const int32 Views = Sight.Views.Num();
	for (int32 View = 0; View < Views; ++View)
	{
		const FView& Seer = Sight.Views[View];
		// The pixels of its surface the view sees: its traced samples, else half its surface at its centre's distance.
		const double Metres = FMath::Max(NearestM, FVector::Dist(Bounds.Origin, Seer.Origin) / 100.0);
		double Pixels = Surface.Centres.IsEmpty() ? 0.5 * AreaM2 * FMath::Square(Seer.PixelsAtMetre / Metres) : 0.0;
		for (int32 Sample = 0; Sample < Surface.Centres.Num(); ++Sample)
		{
			Pixels += Surface.Areas[Sample] * Scale * Scale * FMath::Square(double(Seen[Sample * Views + View]));
		}
		if (!Lods || Pixels <= 0.0 || !Seer.Frustum.IntersectBox(Bounds.Origin, Bounds.BoxExtent))
		{
			Use.ViewLods.Add(INDEX_NONE);
			Use.ViewPixels.Add(0.f);
			Use.ViewPixelsPerCm.Add(0.f);
			continue;
		}
		int32 Lod = 0;
		if (Component.ForcedLodModel > 0)
		{
			Lod = FMath::Min(Component.ForcedLodModel - 1, Lods - 1);
		}
		else
		{
			const float Size = ComputeBoundsScreenSize(FVector4(Bounds.Origin, 1.0), float(Bounds.SphereRadius), FVector4(Seer.Origin, 1.0), Seer.Proj);
			for (int32 Candidate = Lods - 1; Candidate >= 0; --Candidate)
			{
				if (Render->ScreenSize[Candidate].GetValue() * LodScale > Size)
				{
					Lod = Candidate;
					break;
				}
			}
		}
		Use.ViewLods.Add(int8(Lod));
		Use.ViewPixels.Add(float(Pixels));
		Use.ViewPixelsPerCm.Add(float(Seer.PixelsAtMetre / Metres / 100.0 * Scale));
		Use.Pixels = FMath::Max(Use.Pixels, Pixels);
	}
}
} // namespace McpBudgetAllocate
