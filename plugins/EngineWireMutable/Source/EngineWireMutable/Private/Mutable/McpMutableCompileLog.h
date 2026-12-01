// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "Misc/OutputDevice.h"
#include "Misc/ScopeLock.h"

namespace McpMutable
{
// Mutable's log lines while it compiles. The compiler logs from its worker threads too, so the device takes lines on any
// thread (under a lock) rather than having the log redirector hold them for a later flush on the game thread.
class FMutableCompileLog : public FOutputDevice
{
public:
	virtual bool CanBeUsedOnAnyThread() const override { return true; }
	virtual bool CanBeUsedOnMultipleThreads() const override { return true; }
	virtual void Serialize(const TCHAR* Text, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		const ELogVerbosity::Type Level = static_cast<ELogVerbosity::Type>(Verbosity & ELogVerbosity::VerbosityMask);
		if (Text && Category.ToString().Contains(TEXT("Mutable")) && (Level == ELogVerbosity::Error || Level == ELogVerbosity::Warning))
		{
			FScopeLock Lock(&Guard);
			(Level == ELogVerbosity::Error ? Errors : Warnings).AddUnique(Text);
		}
	}
	void Take(TArray<FString>& OutErrors, TArray<FString>& OutWarnings)
	{
		FScopeLock Lock(&Guard);
		OutErrors = MoveTemp(Errors);
		OutWarnings = MoveTemp(Warnings);
	}

private:
	FCriticalSection Guard;
	TArray<FString> Errors, Warnings;
};
} // namespace McpMutable
