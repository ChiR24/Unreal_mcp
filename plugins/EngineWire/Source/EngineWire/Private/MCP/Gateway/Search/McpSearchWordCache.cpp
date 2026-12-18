#include "MCP/Gateway/Search/McpSearchWordCache.h"

#include "Hash/CityHash.h"
#include "MCP/Gateway/McpNativeGatewaySearchMatch.h"
#include "MCP/Gateway/Search/McpSearchCamelCase.h"
#include "Misc/ScopeLock.h"
#include "Templates/UniquePtr.h"

namespace
{
void Split(const FString& Text, FMcpTextWords& Out)
{
	McpSearchWords(Text, Out.Words);
	Out.Set.Append(Out.Words);
	McpSearchNameWords(Text, Out.Names);
}

// A text as written: its names depend on its capitals, so two texts that differ only in case are split apart.
struct FTextKeyFuncs : TDefaultMapKeyFuncs<FString, TUniquePtr<FMcpTextWords>, false>
{
	static bool Matches(const FString& A, const FString& B) { return A.Equals(B, ESearchCase::CaseSensitive); }
	static uint32 GetKeyHash(const FString& Key) { return CityHash32(reinterpret_cast<const char*>(*Key), static_cast<uint32>(Key.Len() * sizeof(TCHAR))); }
};
}

const FMcpTextWords& McpSearchWordsOf(const FString& Text)
{
	static FCriticalSection Lock;
	static TMap<FString, TUniquePtr<FMcpTextWords>, FDefaultSetAllocator, FTextKeyFuncs> Kept;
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
