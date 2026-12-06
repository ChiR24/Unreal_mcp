// Copyright (c) 2025 EngineWire Contributors

#include "RacingLine/McpRacingPlanUndo.h"

#include "Common/McpActorStore.h"
#include "Engine/Blueprint.h"
#include "Safety/McpSafeOperationsAssetDelete.h"

namespace McpRacingActions
{
void FPlanUndo::Snapshot(UBlueprint* Blueprint)
{
	if (Blueprint && Blueprint != NewLine && !Authored.ContainsByPredicate([Blueprint](const auto& Each) { return Each.Key == Blueprint; }))
	{
		Authored.Emplace(Blueprint, McpBlueprintBehaviour::TakeSnapshot(Blueprint));
	}
}

void FPlanUndo::Keep(UObject* Object)
{
	FKept& One = Kept.AddDefaulted_GetRef();
	One.Object = Object;
	McpActorStore::Array<double>(Object, TEXT("RacingSteerGains"), &One.Gains, nullptr);
	McpActorStore::Array<double>(Object, TEXT("RacingSteerInverse"), &One.Inverse, nullptr);
	One.bAxle = McpActorStore::Number(Object, TEXT("RacingRearAxle"), One.Axle);
}

void FPlanUndo::PutBack()
{
	for (int32 Index = Kept.Num() - 1; Index >= 0; --Index)
	{
		if (UObject* Object = Kept[Index].Object.Get())
		{
			McpActorStore::Array<double>(Object, TEXT("RacingSteerGains"), nullptr, &Kept[Index].Gains);
			McpActorStore::Array<double>(Object, TEXT("RacingSteerInverse"), nullptr, &Kept[Index].Inverse);
			Kept[Index].bAxle ? (void)McpActorStore::SetNumber(Object, TEXT("RacingRearAxle"), Kept[Index].Axle) : (void)0;
		}
	}
	for (int32 Index = Authored.Num() - 1; Index >= 0; --Index)
	{
		McpBlueprintBehaviour::RestoreSnapshot(Authored[Index].Key, Authored[Index].Value);
	}
	if (NewLine)
	{
		McpSafeOperations::McpDeleteAssetAndFile(NewLine->GetPathName());
	}
	Kept.Reset();
	Authored.Reset();
	NewLine = nullptr;
}
} // namespace McpRacingActions
