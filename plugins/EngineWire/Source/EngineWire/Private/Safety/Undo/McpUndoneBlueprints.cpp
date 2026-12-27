// Copyright (c) 2025 EngineWire Contributors
#include "Safety/Undo/McpUndoneBlueprints.h"

#include "Editor.h"
#include "EditorUndoClient.h"
#include "Engine/Blueprint.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "UObject/UObjectIterator.h"

namespace McpUndoneBlueprints
{
namespace
{
class FListsUsers final : public FEditorUndoClient
{
public:
	virtual void PostUndo(bool bSuccess) override
	{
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
