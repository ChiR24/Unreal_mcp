// Copyright (c) 2025 EngineWire Contributors
//
// UI a headset does not show. In stereo the engine draws the viewport's screen-space layer (widgets added to the
// viewport or a player's screen, screen-space widget components, a HUD's canvas) on the monitor's mirror only; UI meant
// for the player in a headset is a world-space widget component or a stereo layer. The project's Blueprints are read
// for the calls that put widgets on the screen, and the game mode's HUD for canvas drawing.

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Xr/McpXr.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Blueprint/UserWidget.h"
#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"
#include "GameFramework/HUD.h"
#include "K2Node_CallFunction.h"

namespace McpXr
{
TArray<FString> ScreenSpaceCalls(int32 Max, int32& OutScanned)
{
	TArray<FString> Out;
	OutScanned = 0;
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	FARFilter Filter;
	MCP_AR_FILTER_ADD_CLASS(Filter, UBlueprint::StaticClass());
	Filter.bRecursiveClasses = true;
	Filter.PackagePaths.Add(TEXT("/Game"));
	Filter.bRecursivePaths = true;
	TArray<FAssetData> Assets;
	Registry.GetAssets(Filter, Assets);
	const FName Umg(TEXT("/Script/UMG"));
	for (const FAssetData& Asset : Assets)
	{
		// Only a Blueprint that uses UMG can call it: the rest are not loaded.
		TArray<FName> Uses;
		Registry.GetDependencies(Asset.PackageName, Uses);
		if (!Uses.Contains(Umg) || OutScanned >= Max)
		{
			continue;
		}
		const UBlueprint* Blueprint = Cast<UBlueprint>(Asset.GetAsset());
		if (!Blueprint)
		{
			continue;
		}
		++OutScanned;
		TArray<UEdGraph*> Graphs;
		Blueprint->GetAllGraphs(Graphs);
		for (const UEdGraph* Graph : Graphs)
		{
			for (const UEdGraphNode* Node : Graph ? Graph->Nodes : TArray<TObjectPtr<UEdGraphNode>>())
			{
				const UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Node);
				const UFunction* Function = Call ? Call->GetTargetFunction() : nullptr;
				if (Function && Function->GetOwnerClass() && Function->GetOwnerClass()->IsChildOf(UUserWidget::StaticClass())
					&& (Function->GetFName() == TEXT("AddToViewport") || Function->GetFName() == TEXT("AddToPlayerScreen")))
				{
					Out.AddUnique(FString::Printf(TEXT("%s: %s calls %s"), *Asset.PackageName.ToString(), *Graph->GetName(), *Function->GetName()));
				}
			}
		}
	}
	return Out;
}

FString CanvasHud(UClass* Hud, FString* OutNativeHud)
{
	if (!Hud || Hud == AHUD::StaticClass())
	{
		return FString();
	}
	// A Blueprint HUD draws when it implements Receive Draw HUD. A C++ HUD below AHUD draws only if it overrides
	// DrawHUD, which reflection cannot see: it is named apart (a note), not counted as screen-space UI.
	const UFunction* Draw = Hud->FindFunctionByName(TEXT("ReceiveDrawHUD"));
	const bool bBlueprintDraws = Draw && Draw->GetOuter() != AHUD::StaticClass();
	const UClass* Native = Hud;
	while (Native && !Native->HasAnyClassFlags(CLASS_Native))
	{
		Native = Native->GetSuperClass();
	}
	if (OutNativeHud && Native && Native != AHUD::StaticClass())
	{
		*OutNativeHud = Native->GetPathName();
	}
	return bBlueprintDraws ? FString::Printf(TEXT("%s draws on the HUD canvas"), *Hud->GetPathName()) : FString();
}
} // namespace McpXr
