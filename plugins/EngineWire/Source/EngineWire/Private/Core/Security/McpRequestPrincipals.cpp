#include "Core/Security/McpPrequeueGate.h"

#include "Misc/ScopeLock.h"

// RequestId -> the principal the gate allowed it for, until the request ends: its reply, or a refusal or drop before it
// reached a handler (the doors forget what they never hand over). An entry is never pushed out for a newer one: a call
// still running would then run as nobody, and nobody is held to no path. Full, it takes no more: the gate refuses the
// new call instead. What is known of the request beside its caller lives on the same record, so it ends with the request
// and a later request under the same id starts with none of it.
namespace McpPrequeueGate
{
namespace
{
constexpr int32 MaxRemembered = 512;

struct FRequestRecord
{
	FMcpCapabilityPrincipal Principal;
	uint64 Serial = 0;       // which request under this id: each Remember gets the next number
	FString Parent;          // a step's: the request it is a step of (RememberStepPrincipal)
	uint64 ParentSerial = 0; // and which request under that id
	bool bWithheld = false;  // not given the level open in the editor or the editor's windows (MarkRequestWithheld)
};

FCriticalSection& PrincipalMutex()
{
	static FCriticalSection Mutex;
	return Mutex;
}

TMap<FString, FRequestRecord>& RecordByRequest()
{
	static TMap<FString, FRequestRecord> Map;
	return Map;
}

uint64 GLastSerial = 0; // under PrincipalMutex

bool Remember(const FString& RequestId, const FMcpCapabilityPrincipal& Principal, const FString& Parent)
{
	if (RequestId.IsEmpty())
	{
		return true;
	}
	FScopeLock Lock(&PrincipalMutex());
	// mcp-cap: input (full, the gate refuses the new call with AUTOMATION_QUEUE_FULL in McpPrequeueGate.cpp)
	if (!RecordByRequest().Contains(RequestId) && RecordByRequest().Num() >= MaxRemembered)
	{
		return false;
	}
	FRequestRecord Record;
	Record.Principal = Principal;
	Record.Serial = ++GLastSerial;
	if (const FRequestRecord* Of = Parent.IsEmpty() ? nullptr : RecordByRequest().Find(Parent))
	{
		Record.Parent = Parent;
		Record.ParentSerial = Of->Serial;
	}
	RecordByRequest().Add(RequestId, MoveTemp(Record));
	return true;
}
} // namespace

bool RememberRequestPrincipal(const FString& RequestId, const FMcpCapabilityPrincipal& Principal)
{
	return Remember(RequestId, Principal, FString());
}

bool RememberStepPrincipal(const FString& StepId, const FString& ParentId, const FMcpCapabilityPrincipal& Principal)
{
	return Remember(StepId, Principal, ParentId);
}

int32 RememberedRequestPrincipals()
{
	FScopeLock Lock(&PrincipalMutex());
	return RecordByRequest().Num();
}

bool FindRequestPrincipal(const FString& RequestId, FMcpCapabilityPrincipal& OutPrincipal)
{
	FScopeLock Lock(&PrincipalMutex());
	const FRequestRecord* Found = RecordByRequest().Find(RequestId);
	if (!Found)
	{
		return false;
	}
	OutPrincipal = Found->Principal;
	return true;
}

TArray<FString> RequestPathPrefixes(const FString& RequestId)
{
	FMcpCapabilityPrincipal Caller;
	return FindRequestPrincipal(RequestId, Caller) ? Caller.AllowedPathPrefixes : TArray<FString>();
}

void ForgetRequestPrincipal(const FString& RequestId)
{
	FScopeLock Lock(&PrincipalMutex());
	RecordByRequest().Remove(RequestId);
}

uint64 RequestSerial(const FString& RequestId)
{
	FScopeLock Lock(&PrincipalMutex());
	const FRequestRecord* Found = RecordByRequest().Find(RequestId);
	return Found ? Found->Serial : 0;
}

bool IsStepRequest(const FString& RequestId, const FString& ParentId)
{
	FScopeLock Lock(&PrincipalMutex());
	const FRequestRecord* Step = RecordByRequest().Find(RequestId);
	const FRequestRecord* Parent = Step && Step->Parent.Equals(ParentId, ESearchCase::CaseSensitive) ? RecordByRequest().Find(ParentId) : nullptr;
	return Parent && Parent->Serial == Step->ParentSerial;
}

void MarkRequestWithheld(const FString& RequestId)
{
	FScopeLock Lock(&PrincipalMutex());
	FRequestRecord* Found = RecordByRequest().Find(RequestId);
	if (!Found)
	{
		return;
	}
	Found->bWithheld = true;
	// A step's reply is its request's to read: that request's reply says it, while it is the one the step was run for.
	FRequestRecord* Parent = Found->Parent.IsEmpty() ? nullptr : RecordByRequest().Find(Found->Parent);
	if (Parent && Parent->Serial == Found->ParentSerial)
	{
		Parent->bWithheld = true;
	}
}

bool IsRequestWithheld(const FString& RequestId)
{
	FScopeLock Lock(&PrincipalMutex());
	const FRequestRecord* Found = RecordByRequest().Find(RequestId);
	return Found && Found->bWithheld;
}
} // namespace McpPrequeueGate
