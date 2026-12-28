// Copyright (c) 2025 EngineWire Contributors
#include "Safety/Undo/McpUndoneBlueprints.h"

#include "Editor.h"
#include "Editor/Transactor.h"
#include "EditorUndoClient.h"
#include "Engine/Blueprint.h"
#include "Foundation/BridgeHelpers/Assets/McpMaterialRecompile.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "UObject/UObjectIterator.h"

namespace McpUndoneBlueprints
{
namespace
{
class FListsUsers final : public FEditorUndoClient
{
public:
	// The materials among what is undone: each compiles itself anew, and its instances with shaders of their own are not told.
	virtual bool MatchesContext(const FTransactionContext& Context, const TArray<TPair<UObject*, FTransactionObjectEvent>>& Undone) const override
	{
		Materials.Reset();
		for (const TPair<UObject*, FTransactionObjectEvent>& Each : Undone)
		{
			if (UMaterial* const Material = Cast<UMaterial>(Each.Key)) Materials.Add(Material);
		}
		return true;
	}
	virtual void PostUndo(bool bSuccess) override
	{
		for (const TWeakObjectPtr<UMaterial>& Each : Materials)
		{
			FMcpHoldInstances(Each.Get()); // its end, here, compiles them
		}
		Materials.Reset();
		for (TObjectIterator<UBlueprint> User; bSuccess && User; ++User)
		{
			if (!IsValid(*User)) continue;
			FBlueprintEditorUtils::EnsureCachedDependenciesUpToDate(*User);
			for (const TWeakObjectPtr<UBlueprint>& Each : User->CachedDependencies)
			{
				if (UBlueprint* const Used = Each.Get(); Used && Used != *User) Used->CachedDependents.Add(*User);
			}
		}
	}
	virtual void PostRedo(bool bSuccess) override { PostUndo(bSuccess); }

private:
	mutable TArray<TWeakObjectPtr<UMaterial>> Materials;
};
TUniquePtr<FListsUsers> Client;
} // namespace

void Watch()
{
	if (GEditor && !Client.IsValid())
	{
		Client = MakeUnique<FListsUsers>();
		GEditor->RegisterForUndo(Client.Get());
	}
}

void Unwatch()
{
	Client.Reset(); // unregisters itself
}
} // namespace McpUndoneBlueprints
