#pragma once

#include "CoreMinimal.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "HAL/CriticalSection.h"
#include "Misc/OutputDevice.h"

// What the engine logs while one call runs, for its reply to quote: console_command's `log`, an import's or a level
// save's reason. Every thread's lines reach a device on GLog, so a capture handed a caller held to paths what another
// team's import, compile or Play logged meanwhile. This one keeps a line only when the caller it was opened for may read
// it, as every reader of the log does (McpLogReaders): whose request logged it and what it names by a bare name are taken
// on the thread that logged it, so a line no request logged (another thread's) is never such a caller's. A capture made
// with bInLeavesOutOwnLines leaves EngineWire's own lines out (an import's or a level save's reason, which they only
// repeat); console_command's keeps them, as its `log` always quoted them. Registered with GLog for its lifetime only;
// opened and read on the game thread, inside the call.
class ENGINEWIRE_API FMcpLogCapture : public FOutputDevice
{
public:
	struct FLine
	{
		FString Text;
		ELogVerbosity::Type Verbosity = ELogVerbosity::Log;
		FName Category;
	};

	// Keeps the lines at MostVerbose or more severe, at most MaxLines of them, for the request being served now.
	explicit FMcpLogCapture(ELogVerbosity::Type InMostVerbose = ELogVerbosity::All, int32 InMaxLines = MAX_int32,
		bool bInLeavesOutOwnLines = false);
	virtual ~FMcpLogCapture() override;
	virtual bool CanBeUsedOnAnyThread() const override { return true; }
	virtual bool CanBeUsedOnMultipleThreads() const override { return true; }
	virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override;

	// How many lines it has kept so far (any thread).
	int32 Num() const;

	// Its lines, oldest first, as its caller may read them: for one held to paths, only those that name nothing outside
	// them as a reply shows them (McpLogReaders::MayShow). Empties it.
	TArray<FLine> TakeShown();

private:
	struct FKept
	{
		FLine Line;
		FString Named;
	};

	const ELogVerbosity::Type MostVerbose;
	const int32 MaxLines;
	const bool bLeavesOutOwnLines;
	TOptional<FMcpCapabilityPrincipal> Held; // the caller it was opened for, when that caller is held to paths
	FDelegateHandle Collected;               // a garbage collection since it opened: what its lines named may be gone
	bool bCollected = false;
	mutable FCriticalSection Guard;
	TArray<FKept> Kept;
};
