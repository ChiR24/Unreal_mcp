// Copyright (c) 2025 EngineWire Contributors
//
// The live side of verify_usd (McpUsdPxr.h): a USD Stage actor's stage against the level (a component per mesh, where the
// prim puts it) and against its files (each layer's state, from the baselines open_usd_stage and sync_usd_stage record).

#include "Usd/McpUsdPxr.h"

#if MCP_HAS_USD
#include "Components/SceneComponent.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "McpUsdStageActor.h"
#include "Misc/Paths.h"
#include "USDTypesConversion.h"

#include "USDIncludesStart.h"
#include "pxr/usd/usd/primRange.h"
#include "pxr/usd/usdGeom/imageable.h"
#include "pxr/usd/usdGeom/mesh.h"
#include "pxr/usd/usdGeom/tokens.h"
#include "pxr/usd/usdGeom/xformable.h"
#include "USDIncludesEnd.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpUsd
{
namespace
{
// Each file's text as OpenUSD writes it, hashed when EngineWire last opened, saved or reloaded it.
TMap<FString, uint32>& Baselines()
{
	static TMap<FString, uint32> Map;
	return Map;
}

uint32 Hash(const std::string& Text) { return FCrc::MemCrc32(Text.data(), static_cast<int32>(Text.size())); }

// The file's text as OpenUSD would write it (so a usdc and a reformatted usda compare by content), empty if unreadable.
std::string DiskText(const std::string& Path)
{
	std::string Out;
	if (const pxr::SdfLayerRefPtr Fresh = pxr::SdfLayer::OpenAsAnonymous(Path))
	{
		Fresh->ExportToString(&Out);
	}
	return Out;
}
} // namespace

TArray<FLayerState> ReadLayers(const pxr::UsdStageRefPtr& Stage)
{
	TArray<FLayerState> Out;
	for (const pxr::SdfLayerHandle& Handle : Stage->GetUsedLayers())
	{
		if (!Handle || Handle->IsAnonymous() || Handle->GetRealPath().empty())
		{
			continue;  // a session layer or one made in memory has no file to be in step with
		}
		FLayerState& Each = Out.AddDefaulted_GetRef();
		Each.Layer = pxr::SdfLayerRefPtr(Handle);
		Each.Path = ToFString(Handle->GetRealPath());
		std::string Memory;
		Handle->ExportToString(&Memory);
		const std::string Disk = DiskText(Handle->GetRealPath());
		Each.DiskHash = Hash(Disk);
		const bool bDirty = Handle->IsDirty();
		const uint32* Baseline = Baselines().Find(Each.Path);
		const bool bDiffers = Disk != Memory;
		const bool bDiskChanged = Baseline ? *Baseline != Each.DiskHash : bDiffers;
		Each.State = bDirty && bDiskChanged ? TEXT("conflict") : bDirty ? TEXT("unsaved_edits") : bDiskChanged || bDiffers ? TEXT("stale") : TEXT("in_sync");
	}
	return Out;
}

void SetBaseline(const FLayerState& Layer)
{
	Baselines().Add(Layer.Path, Hash(DiskText(ToStd(Layer.Path))));
}

pxr::UsdStageRefPtr LiveStage(AActor& StageActor)
{
	const IMcpUsdStageActor* Bridge = IMcpUsdStageActor::Get();
	return Bridge && StageActor.IsA(Bridge->ActorClass()) ? Bridge->Stage(StageActor) : pxr::UsdStageRefPtr();
}

void RecordBaselines(AActor& StageActor)
{
	const pxr::UsdStageRefPtr Stage = LiveStage(StageActor);
	for (const FLayerState& Each : Stage ? ReadLayers(Stage) : TArray<FLayerState>())
	{
		SetBaseline(Each);
	}
}

FString RootLayerOf(AActor& StageActor)
{
	const IMcpUsdStageActor* Bridge = IMcpUsdStageActor::Get();
	const FString Path = Bridge && StageActor.IsA(Bridge->ActorClass()) ? Bridge->RootLayer(StageActor) : FString();
	if (Path.IsEmpty())
	{
		return FString();
	}
	// The actor keeps the path relative to the project folder when it lies inside it.
	return FPaths::IsRelative(Path) ? FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), Path)) : Path;
}

AActor* FindStageActor(const FString& Name)
{
	const IMcpUsdStageActor* Bridge = IMcpUsdStageActor::Get();
	UWorld* World = GEditor && Bridge ? McpHandlerUtils::GetEditorWorld() : nullptr;
	if (!World)
	{
		return nullptr;
	}
	for (TActorIterator<AActor> It(World, Bridge->ActorClass()); It; ++It)
	{
		if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(*It))
		{
			continue;
		}
		if (It->GetActorLabel() == Name || It->GetName() == Name)
		{
			return *It;
		}
	}
	return nullptr;
}

void VerifyLive(AActor& StageActor, FMcpUsdReport& Out)
{
	const IMcpUsdStageActor* Bridge = IMcpUsdStageActor::Get();
	const pxr::UsdStageRefPtr Stage = LiveStage(StageActor);
	if (!Bridge || !Stage)
	{
		Out.Add(true, TEXT("not_loaded"), TEXT("The actor holds no open stage: its root layer did not open, or the stage was closed."), {RootLayerOf(StageActor)}, 1);
		return;
	}
	// Each mesh the engine shows needs a component where the prim puts it (the actor's transform, then the prim's).
	const FUsdStageInfo Info(Stage);
	const pxr::UsdTimeCode Time(Bridge->Time(StageActor));
	TArray<FString> Missing, Drift;
	int32 Shown = 0;
	TSet<const USceneComponent*> Checked;
	for (const pxr::UsdPrim& Prim : Stage->Traverse())
	{
		const pxr::UsdGeomImageable Imageable(Prim);
		if (!Prim.IsA<pxr::UsdGeomMesh>() || Imageable.ComputePurpose() == pxr::UsdGeomTokens->guide || Imageable.ComputeVisibility(Time) == pxr::UsdGeomTokens->invisible)
		{
			continue;
		}
		const FString Path = ToFString(Prim.GetPath().GetString());
		const USceneComponent* Component = Bridge->GeneratedComponent(StageActor, Path);
		if (!Component)
		{
			Missing.Add(Path);
			continue;
		}
		++Shown;
		// The component stands for its source prim: the mesh itself, or the parent it was collapsed into.
		const FString Source = Bridge->SourcePrim(StageActor, Component);
		const pxr::UsdPrim Placed = Stage->GetPrimAtPath(pxr::SdfPath(ToStd(Source)));
		if (Placed && !Checked.Contains(Component))
		{
			Checked.Add(Component);
			const FTransform Want = UsdToUnreal::ConvertMatrix(Info, pxr::UsdGeomXformable(Placed).ComputeLocalToWorldTransform(Time)) * StageActor.GetActorTransform();
			const FTransform Have = Component->GetComponentTransform();
			const double Off = FVector::Dist(Want.GetLocation(), Have.GetLocation());
			const double Turn = FMath::RadiansToDegrees(Want.GetRotation().AngularDistance(Have.GetRotation()));
			if (Off > 0.5 || Turn > 0.5 || !Want.GetScale3D().Equals(Have.GetScale3D(), 1e-3))
			{
				Drift.Add(FString::Printf(TEXT("%s: %.1f cm, %.1f deg off"), *Source, Off, Turn));
			}
		}
	}
	Out.Number(TEXT("components"), Shown);
	Out.Add(true, TEXT("missing_component"), TEXT("Visible meshes of the stage with nothing in the level: the stage was not loaded through, or the prim failed to import."), Missing);
	Out.Add(true, TEXT("drift"), TEXT("Meshes whose component is not where their prim puts it: the level and the stage disagree."), Drift);

	TArray<FString> Unsaved, Stale, Conflict;
	for (const FLayerState& Each : ReadLayers(Stage))
	{
		if (TArray<FString>* List = Each.State == TEXT("unsaved_edits") ? &Unsaved : Each.State == TEXT("stale") ? &Stale : Each.State == TEXT("conflict") ? &Conflict : nullptr)
		{
			List->Add(Each.Path);
		}
		Out.Layers.Emplace(Each.Path, Each.State);
	}
	Out.Add(false, TEXT("unsaved_edits"), TEXT("Layers edited in the editor and not yet written to their files: sync_usd_stage push writes them."), Unsaved);
	Out.Add(true, TEXT("stale"), TEXT("Layers whose file changed since the stage read it: the level shows the old content until sync_usd_stage pull reloads them."), Stale);
	Out.Add(true, TEXT("conflict"), TEXT("Layers edited both in the editor and in their file: sync_usd_stage with direction push keeps the editor's, pull keeps the file's."), Conflict);
}
} // namespace McpUsd
#endif
