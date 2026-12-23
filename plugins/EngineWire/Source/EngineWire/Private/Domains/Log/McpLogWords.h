#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// The words of a log line that may name an object, and the words a request supplied itself. A caller held to paths is
// withheld its own line that names content outside them by a bare name (McpLogReaders::NamedNow), but a word the request
// wrote itself is never judged: whether the caller saw its own echo ("Sound asset 'SW_X' not found.") told it whether
// another team had an object of that name loaded.
namespace McpLogWords
{
// Calls Each with every word of Text that is the name of something (FNAME_Find, so no name is added): each run between
// whitespace and the characters no object name holds (INVALID_OBJECTNAME_CHARACTERS), whole, since a name may hold '-'
// or '+' ("L_TeamB-Arena", "BP_Boss_C_3"), and each identifier run inside one that holds other characters ("L_TeamB",
// "Arena").
void ForEachName(const FString& Text, TFunctionRef<void(FName)> Each);

// The most names one call of a caller held to paths may supply, and how deep it may nest them: past either, a name would
// go unkept and be judged as if another had written it, so the call is refused before it runs.
inline constexpr int32 MaxSuppliedWords = 65536;
inline constexpr int32 MaxSuppliedDepth = 32;

// Keeps the words RequestId's payload supplies (each string value and key, split by ForEachName), for a caller held to
// paths, every one or, past MaxSuppliedWords or MaxSuppliedDepth, none (false: refuse the call). Game thread. They are
// kept while the request is open (the gate keeps its caller, McpPrequeueGate::RequestSerial), however long a latent
// call runs and however many calls come meanwhile, and dropped once it has ended; the gate keeps a bounded number of
// requests open, so at most that many requests' words are kept.
bool Remember(const FString& RequestId, const TSharedPtr<FJsonObject>& Payload);

// Why a call Remember kept nothing of was refused.
FString Refusal();

// While one lives, the request being served is RequestId (its dispatch, its latent reply; a run_script step the server
// linked to its script is its script's, McpPrequeueGate::IsStepRequest): Supplied answers with what it supplied while
// that request is open. Game thread.
struct FScope
{
	explicit FScope(const FString& RequestId);
	~FScope();
	TSharedPtr<const TSet<FName>> Words;
	const TSet<FName>* Previous;
};

// Whether the request being served supplied Word (names compare with case ignored). Game thread.
bool Supplied(FName Word);
} // namespace McpLogWords
