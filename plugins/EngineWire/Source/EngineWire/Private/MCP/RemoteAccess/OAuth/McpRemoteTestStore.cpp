// A store of a test's own, put in place of the owner's on the test's thread: a test signs in, refreshes, revokes and
// makes links there, and never sees, evicts or revokes the owner's apps and links, nor touches Saved/MCP.
#include "MCP/RemoteAccess/OAuth/McpRemoteStorePrivate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

namespace McpRemoteStoreDetail
{
McpRemoteStore::FTestStore*& TestStoreSlot()
{
	static thread_local McpRemoteStore::FTestStore* Slot = nullptr;
	return Slot;
}
}

namespace McpRemoteStore
{
FTestStore::FTestStore()
	: State(MakeUnique<McpRemoteStoreDetail::FState>())
	, Folder(FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("EngineWireRemoteStore"),
		FGuid::NewGuid().ToString(EGuidFormats::Digits)))
{
	State->FilePath = GrantsFile();
}

FTestStore::~FTestStore()
{
	IFileManager::Get().DeleteDirectory(*Folder, false, true);
}

void FTestStore::Restart()
{
	State = MakeUnique<McpRemoteStoreDetail::FState>();
	State->FilePath = GrantsFile();
}

void FTestStore::BlockSaving(bool bBlocked)
{
	const FString Temporary = GrantsFile() + TEXT(".tmp");
	if (bBlocked)
	{
		IFileManager::Get().MakeDirectory(*Temporary, true);
	}
	else
	{
		IFileManager::Get().DeleteDirectory(*Temporary, false, true);
	}
}

FString FTestStore::GrantsFile() const
{
	return FPaths::Combine(Folder, TEXT("remote-access.json"));
}

McpRemoteStoreDetail::FState& FTestStore::Get() const
{
	return *State;
}

FTestScope::FTestScope()
	: FTestScope(MakeShared<FTestStore>())
{
}

FTestScope::FTestScope(TSharedRef<FTestStore> InStore)
	: Store(MoveTemp(InStore))
	, Previous(McpRemoteStoreDetail::TestStoreSlot())
{
	McpRemoteStoreDetail::TestStoreSlot() = &Store.Get();
}

FTestScope::~FTestScope()
{
	McpRemoteStoreDetail::TestStoreSlot() = Previous;
}
}
#endif
