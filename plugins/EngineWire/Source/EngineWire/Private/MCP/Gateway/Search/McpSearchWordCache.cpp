#include "MCP/Gateway/Search/McpSearchWordCache.h"

#include "MCP/Gateway/McpNativeGatewaySearchMatch.h"
#include "Misc/ScopeLock.h"
#include "Templates/UniquePtr.h"

namespace
{
void Split(const FString& Text, FMcpTextWords& Out)
{
	McpSearchWords(Text, Out.Words);
	Out.Set.Append(Out.Words);
}
}

const FMcpTextWords& McpSearchWordsOf(const FString& Text)
{
	static FCriticalSection Lock;
	// FString keys ignore case, as the split does (it lower-cases): two texts that differ only in case have one split.
	static TMap<FString, TUniquePtr<FMcpTextWords>> Kept;
	FScopeLock Guard(&Lock);
	if (const TUniquePtr<FMcpTextWords>* Found = Kept.Find(Text)) return **Found;
	if (Kept.Num() >= McpSearchWordCacheLimit)
	{
		thread_local FMcpTextWords Scratch;
		Scratch = FMcpTextWords();
		Split(Text, Scratch);
		return Scratch;
	}
	TUniquePtr<FMcpTextWords> Words = MakeUnique<FMcpTextWords>();
	Split(Text, *Words);
	return *Kept.Add(Text, MoveTemp(Words));
}
