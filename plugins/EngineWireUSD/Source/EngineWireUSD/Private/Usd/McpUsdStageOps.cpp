// Copyright (c) 2025 EngineWire Contributors
//
// The USD Stage actor driven for the live bridge (McpUsdBridge.h): a file put on an actor in the level, and edits
// carried between the stage's layers and their files.

#include "Usd/McpUsdPxr.h"

#if MCP_HAS_USD
#include "Engine/World.h"
#include "McpUsdStageActor.h"
#include "ScopedTransaction.h"

namespace McpUsd
{
AActor* OpenStage(UWorld& World, const FString& Path, const FString& Label, const FVector& Location, bool& bSpawned, FString& Error)
{
	const IMcpUsdStageActor* Bridge = IMcpUsdStageActor::Get();
	if (!Bridge)
	{
		Error = TEXT("EngineWire's USD stage bridge is off.");
		return nullptr;
	}
	AActor* Actor = FindStageActor(Label);
	bSpawned = !Actor;
	{
		const FScopedTransaction Transaction(NSLOCTEXT("EngineWire", "OpenUsdStage", "Open USD stage"));
		if (!Actor)
		{
			FActorSpawnParameters Params;
			Params.ObjectFlags |= RF_Transactional;
			Actor = World.SpawnActor(Bridge->ActorClass(), &Location, &FRotator::ZeroRotator, Params);
			if (!Actor)
			{
				Error = TEXT("The USD Stage actor could not be spawned in the level (is the level locked, or the class not placeable?).");
				return nullptr;
			}
			Actor->SetActorLabel(Label);
		}
		Actor->Modify();
		if (RootLayerOf(*Actor) != Path)
		{
			Bridge->SetRootLayer(*Actor, Path);  // opens the stage and loads its prims into the level
		}
	}
	if (!LiveStage(*Actor))
	{
		Error = FString::Printf(TEXT("The USD Stage actor could not open '%s': run verify_usd on the file for why."), *Path);
		return nullptr;
	}
	RecordBaselines(*Actor);
	return Actor;
}

bool Sync(AActor& StageActor, const FString& Direction, TArray<FString>& Pushed, TArray<FString>& Pulled, TArray<FString>& Left, FString& Error)
{
	const pxr::UsdStageRefPtr Stage = LiveStage(StageActor);
	if (!Stage)
	{
		Error = TEXT("The actor holds no open stage.");
		return false;
	}
	// The actor hears a reloaded layer's changes through its stage and updates the level itself.
	for (const FLayerState& Each : ReadLayers(Stage))
	{
		const bool bPush = Each.State == TEXT("unsaved_edits") ? Direction != TEXT("pull") : Each.State == TEXT("conflict") && Direction == TEXT("push");
		const bool bPull = Each.State == TEXT("stale") ? Direction != TEXT("push") : Each.State == TEXT("conflict") && Direction == TEXT("pull");
		if (bPush ? Each.Layer->Save() : bPull && Each.Layer->Reload(true))
		{
			(bPush ? Pushed : Pulled).Add(Each.Path);
			SetBaseline(Each);
		}
		else if (Each.State != TEXT("in_sync"))
		{
			Left.Add(FString::Printf(TEXT("%s (%s)"), *Each.Path, *Each.State));
		}
	}
	return true;
}
} // namespace McpUsd
#endif
