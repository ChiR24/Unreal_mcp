// The loop guard: a call that failed with the same words three times in a row within a minute is refused REPEATED_FAILURE
// before it runs (or asks for consent) again. Other words are another failure: a script that includes a file is one call
// however often the file is mended. Only a failure that would recur counts; a moment (a timeout, a busy
// editor, a refused quota, consent) clears the streak, as a success does.
#include "MCP/Execute/McpNativeGatewayReceipt.h"

#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"

namespace McpNativeLoopGuard
{
namespace
{
constexpr int32 LoopLimit = 3;
constexpr double LoopWindowSeconds = 60.0;

struct FStreak
{
	FString Fingerprint;
	FString Code;
	FString Words;
	int32 Count = 0;
	double At = 0.0;
};

// ponytail: one streak per principal identity with no eviction; identities are loopback, legacy and the configured
// scoped profiles, so the map stays tiny. Two sessions of one principal share a streak.
FCriticalSection GMutex;
TMap<FString, FStreak> GStreaks;

// The same call can succeed later, or with options or consent changed.
bool IsMomentCode(const FString& Code)
{
	static const TSet<FString> Moments = {TEXT("EDITOR_MODAL_ACTIVE"), TEXT("EDITOR_BLOCKED"), TEXT("EDITOR_TOOL_BLOCKED"),
		TEXT("STALE_STATE"), TEXT("QUOTA_EXCEEDED"), TEXT("NOT_CONNECTED"), TEXT("CANCELLED"), TEXT("MCP_REQUEST_CANCELLED")};
	return (Code.EndsWith(TEXT("TIMEOUT"), ESearchCase::CaseSensitive) && !Code.StartsWith(TEXT("INVALID_"), ESearchCase::CaseSensitive)) ||
		Code.EndsWith(TEXT("_BUSY"), ESearchCase::CaseSensitive) || Code.StartsWith(TEXT("CONSENT_"), ESearchCase::CaseSensitive) ||
		Moments.Contains(Code);
}
} // namespace
} // namespace McpNativeLoopGuard

FString McpLoopGuardRefusal(const TSharedPtr<FMcpPageOwner>& Owner)
{
	using namespace McpNativeLoopGuard;
	if (!Owner.IsValid())
	{
		return FString();
	}
	FScopeLock Lock(&GMutex);
	const FStreak* Streak = GStreaks.Find(Owner->Principal);
	if (!Streak || Streak->Fingerprint != Owner->Fingerprint || Streak->Count < LoopLimit ||
		FPlatformTime::Seconds() - Streak->At >= LoopWindowSeconds)
	{
		return FString();
	}
	return FString::Printf(TEXT("This exact call failed %d times in a row (%s) and was not run again: sent unchanged it fails the same way. ")
		TEXT("Change its params as that error said, run another call first (a read of what it named), or read the contract with nextCall."),
		Streak->Count, *Streak->Code);
}

void McpLoopGuardNote(const TSharedPtr<FMcpPageOwner>& Owner, bool bSuccess, const FString& ErrorCode, const FString& Words)
{
	using namespace McpNativeLoopGuard;
	if (!Owner.IsValid())
	{
		return;
	}
	const FString Code = ErrorCode.IsEmpty() ? FString(TEXT("UNREAL_EXECUTION_ERROR")) : ErrorCode;
	FScopeLock Lock(&GMutex);
	if (bSuccess || IsMomentCode(Code))
	{
		GStreaks.Remove(Owner->Principal);
		return;
	}
	const double Now = FPlatformTime::Seconds();
	FStreak& Streak = GStreaks.FindOrAdd(Owner->Principal);
	const bool bRepeat = Streak.Count > 0 && Streak.Fingerprint == Owner->Fingerprint && Streak.Words == Words && Now - Streak.At < LoopWindowSeconds;
	Streak.Count = bRepeat ? Streak.Count + 1 : 1;
	Streak.Fingerprint = Owner->Fingerprint;
	Streak.Code = Code;
	Streak.Words = Words;
	Streak.At = Now;
}
