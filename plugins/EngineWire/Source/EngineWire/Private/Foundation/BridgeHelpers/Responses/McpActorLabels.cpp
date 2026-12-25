// Copyright (c) 2025 EngineWire Contributors
//
// Whether another actor shares an actor's label (McpActorRef, McpResponseVerify.h), from a count of the world's labels
// kept between calls. Asking the level for each actor a reply names read every actor once per name: a placement audit
// naming twenty thousand actors spent most of its minute there. The count is taken again on a new frame, in another
// world, and after an actor is added, deleted or relabelled, or an undo; an actor whose label the count has never seen
// (spawned or renamed without word) takes it again too.

#include "Foundation/BridgeHelpers/Responses/McpResponseVerify.h"

#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/CoreDelegates.h"
#include "UObject/ObjectKey.h"

namespace
{
struct FLabel
{
	int32 Count = 0;
	TObjectKey<AActor> First;
};

struct FLabels
{
	TWeakObjectPtr<UWorld> World;
	uint64 Frame = MAX_uint64;
	uint64 TakenAt = MAX_uint64;
	uint64 Changes = 0;
	TMap<FString, FLabel> ByLabel;
	bool bFollowing = false;
};

FLabels& Labels()
{
	static FLabels Instance;
	return Instance;
}

void Follow()
{
	FLabels& L = Labels();
	if (L.bFollowing)
	{
		return;
	}
	L.bFollowing = true;
	FCoreDelegates::OnActorLabelChanged.AddLambda([](AActor*) { ++Labels().Changes; });
	FEditorDelegates::PostUndoRedo.AddLambda([]() { ++Labels().Changes; });
	if (GEngine)
	{
		GEngine->OnLevelActorAdded().AddLambda([](AActor*) { ++Labels().Changes; });
		GEngine->OnLevelActorDeleted().AddLambda([](AActor*) { ++Labels().Changes; });
	}
	FCoreDelegates::OnPreExit.AddLambda([]() { Labels().ByLabel.Reset(); });
}

void Take(UWorld* World)
{
	FLabels& L = Labels();
	L.ByLabel.Reset();
	const auto Add = [&L](const FString& Key, AActor* Actor)
	{
		FLabel& Entry = L.ByLabel.FindOrAdd(Key);
		if (Entry.Count++ == 0) Entry.First = TObjectKey<AActor>(Actor);
	};
	const EActorIteratorFlags Flags = World->WorldType == EWorldType::Editor ? EActorIteratorFlags::SkipPendingKill
		: EActorIteratorFlags::OnlyActiveLevels | EActorIteratorFlags::SkipPendingKill;
	for (TActorIterator<AActor> It(World, AActor::StaticClass(), Flags); It; ++It)
	{
		const FString Label = It->GetActorLabel().ToLower(), Name = It->GetName().ToLower();
		Add(Name, *It);
		if (Label != Name) Add(Label, *It);
	}
	L.World = World;
	L.Frame = GFrameCounter;
	L.TakenAt = L.Changes;
}
} // namespace

bool McpActorAliasShared(const AActor* Actor, const FString& Alias)
{
	UWorld* World = Actor ? Actor->GetWorld() : nullptr;
	if (!World)
	{
		return false;
	}
	Follow();
	FLabels& L = Labels();
	const FString Key = Alias.ToLower();
	if (L.World.Get() != World || L.Frame != GFrameCounter || L.TakenAt != L.Changes || !L.ByLabel.Contains(Key))
	{
		Take(World);
	}
	const FLabel* Entry = L.ByLabel.Find(Key);
	return Entry && (Entry->Count > 1 || (Entry->Count == 1 && Entry->First != TObjectKey<AActor>(Actor)));
}
