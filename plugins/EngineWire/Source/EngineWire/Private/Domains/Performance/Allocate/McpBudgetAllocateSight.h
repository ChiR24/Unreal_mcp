// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "ConvexVolume.h"
#include "Dom/JsonObject.h"

class UStaticMesh;
class UStaticMeshComponent;
class UWorld;

// allocate_budgets' views and what they see of the level's surfaces (McpBudgetAllocate.h).
namespace McpBudgetAllocate
{
/** One place the level is seen from: the projection the engine picks LODs with, its frustum, and the texels a metre its
 *  pixels resolve one metre away (half its width over the tangent of half its field of view). */
struct FView
{
	FString Name;
	FVector Origin = FVector::ZeroVector;
	FRotator Rotation = FRotator::ZeroRotator;
	double FovDegrees = 90.0;
	FIntPoint Size = FIntPoint(1920, 1080);
	FMatrix Proj = FMatrix::Identity;
	FConvexVolume Frustum;
	double PixelsAtMetre = 0.0;
};

/** A mesh's first LOD surface at unit scale: per material slot its square metres (zeros when the mesh keeps no
 *  description), and its triangles' centres and areas, sampled down to a few thousand with each slot's area kept. */
struct FSurface
{
	TArray<double> SlotAreas;
	TArray<FVector3f> Centres;
	TArray<float> Areas;
	TArray<int32> Slots;
};
const FSurface& SurfaceOf(const UStaticMesh& Mesh, TMap<const UStaticMesh*, FSurface>& Cache);

/** The views and what each sees of the level's surfaces: per component, per surface sample (FSurface order) and view
 *  (Sample * Views + View), the pixels a metre the view resolves there, 0 outside its frustum or hidden behind
 *  something nearer (a line trace against the level's complex collision). Traced once per component, at most
 *  MostTraced samples of it (an even stride; the rest take the nearest traced sample's sight). */
struct FSight
{
	TArray<FView> Views;
	int32 MostTraced = 512;
	TMap<const UStaticMeshComponent*, TArray<float>> Seen;
	int32 Traces = 0;
	int32 Hidden = 0;
};
/** The views: the request's views (an array of {name, location, rotation, fov, width, height}; "viewport" for the
 *  editor's), else every camera actor and each player start looking four ways. None: the density targets judge. */
bool GatherViews(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FSight& Out, FString& OutSource, FString& OutError);
const TArray<float>& SeenBy(FSight& Sight, const UStaticMeshComponent& Component, const FSurface& Surface);
/** The view as the game shows it (a scene capture, final colour), as luminance on an 8-bit scale per pixel; Captures
 *  counts it. */
TArray<float> CaptureLuminance(UWorld* World, const FView& View, int32& Captures);
/** The summed squared difference of two such captures. */
double LuminanceError(const TArray<float>& A, const TArray<float>& B);
} // namespace McpBudgetAllocate
