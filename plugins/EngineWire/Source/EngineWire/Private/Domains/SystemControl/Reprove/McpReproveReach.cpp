// Copyright (c) 2025 EngineWire Contributors
//
// What uses a changed package, by the asset registry's referencers (McpReprove.h): for the editor's own caller each
// change is followed to a limit, past which it counts as touching every audit; for a caller held to content paths every
// change is followed to the end at once and only its own packages are kept.

#include "Domains/SystemControl/Reprove/McpReprove.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Core/Security/McpReplyJudge.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpReprove
{
namespace
{
void AddReferencers(FName Package, TArray<FName>& Out)
{
	Out.Reset();
	IAssetRegistry::GetChecked().GetReferencers(Package, Out, UE::AssetRegistry::EDependencyCategory::Package);
}
} // namespace

const FReached& FReach::Of(FName Package)
{
	if (const FReached* Found = Known.Find(Package))
	{
		return *Found;
	}
	FReached Out;
	Out.Packages.Add(Package);
	TSet<FName> Seen = {Package};
	TArray<FName> Referencers;
	for (int32 At = 0; At < Out.Packages.Num(); ++At)
	{
		// A package whose referencers are not asked for may be used by what an audit reads: the reach is cut, not whole.
		if (Out.Packages.Num() >= Limit)
		{
			Out.bOverflow = true;
			break;
		}
		AddReferencers(Out.Packages[At], Referencers);
		for (FName Each : Referencers)
		{
			if (!Seen.Contains(Each))
			{
				Seen.Add(Each);
				Out.Packages.Add(Each);
			}
		}
	}
	return Known.Add(Package, MoveTemp(Out));
}

void FollowOwn(FChangeSet& Set)
{
	Set.OwnUsers.Reset();
	if (Set.Prefixes.IsEmpty())
	{
		return;
	}
	TArray<FUser> Reached;
	TSet<FName> Seen;
	const auto Reach = [&](FName Package, int32 Change)
	{
		bool bSeen = false;
		Seen.Add(Package, &bSeen);
		if (!bSeen)
		{
			Reached.Add({Package, Change});
		}
	};
	for (int32 Change = 0; Change < Set.Changes.Num(); ++Change)
	{
		if (!Set.Changes[Change].bActor)
		{
			Reach(FName(*Set.Changes[Change].Path), Change);
		}
	}
	TArray<FName> Referencers;
	for (int32 At = 0; At < Reached.Num(); ++At)
	{
		const FUser User = Reached[At];
		// An actor kept in a file of its own is its level's.
		if (McpCapabilityPrincipal::PathWithinAny(Set.Prefixes, McpReplyJudge::AnswersTo(User.Package.ToString())))
		{
			Set.OwnUsers.Add(User);
		}
		AddReferencers(User.Package, Referencers);
		for (FName Each : Referencers)
		{
			Reach(Each, User.Change);
		}
	}
}
} // namespace McpReprove
