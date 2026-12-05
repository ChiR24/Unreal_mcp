#pragma once

#include "CoreMinimal.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "Misc/ScopeLock.h"
#include "Templates/UniquePtr.h"

// Data search derives from a catalog (the BM25 index, the whole actions, the generic words), built once for each catalog
// it is asked of. Search reads the process's one store (FMcpCapabilityStore::Get), but a store built apart (a test's)
// gets data of its own, never another catalog's: a catalog is known by its revision, its size and its records' ids.
template <typename T>
class TMcpPerCatalog
{
public:
	const T& Get(const FMcpCapabilityStore& Store, TFunctionRef<TUniquePtr<T>()> Build)
	{
		const FString Key = KeyOf(Store);
		FScopeLock Guard(&Lock);
		if (const TUniquePtr<T>* Found = Built.Find(Key)) return **Found;
		return *Built.Add(Key, Build());
	}

private:
	static FString KeyOf(const FMcpCapabilityStore& Store)
	{
		const TArray<FMcpCapabilityRecord>& Records = Store.GetRecords();
		uint32 Hash = GetTypeHash(Store.GetCatalogRevision());
		for (const FMcpCapabilityRecord& Record : Records) Hash = HashCombine(Hash, GetTypeHash(Record.Id));
		return FString::Printf(TEXT("%s/%d/%08x"), *Store.GetCatalogRevision(), Records.Num(), Hash);
	}

	FCriticalSection Lock;
	TMap<FString, TUniquePtr<T>> Built;  // each one stays where it is built, so a reference handed out stays good
};
