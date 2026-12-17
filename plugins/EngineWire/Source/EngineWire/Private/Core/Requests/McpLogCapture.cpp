#include "Core/Requests/McpLogCapture.h"

#include "Core/Subsystem/EngineWireSubsystemResponseSanitization.h"
#include "Domains/Log/McpLogReaders.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeLock.h"
#include "UObject/UObjectGlobals.h"

FMcpLogCapture::FMcpLogCapture(ELogVerbosity::Type InMostVerbose, int32 InMaxLines, bool bInLeavesOutOwnLines)
	: MostVerbose(InMostVerbose)
	, MaxLines(InMaxLines)
	, bLeavesOutOwnLines(bInLeavesOutOwnLines)
{
	if (const FMcpCapabilityPrincipal* Active = McpCapabilityPrincipal::ActiveRequestPrincipal())
	{
		if (Active->IsPathRestricted())
		{
			Held = *Active;
			Collected = FCoreUObjectDelegates::GetPostGarbageCollect().AddLambda([this]() { bCollected = true; });
		}
	}
	if (GLog)
	{
		GLog->AddOutputDevice(this);
	}
}

FMcpLogCapture::~FMcpLogCapture()
{
	if (GLog)
	{
		GLog->RemoveOutputDevice(this);
	}
	FCoreUObjectDelegates::GetPostGarbageCollect().Remove(Collected);
}

void FMcpLogCapture::Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category)
{
	const ELogVerbosity::Type Level = static_cast<ELogVerbosity::Type>(Verbosity & ELogVerbosity::VerbosityMask);
	// Its caller's own lines only, judged before anything is copied: on another thread no request is served.
	if (!V || Level > MostVerbose || (Held && !McpLogReaders::Owns(*Held, McpLogReaders::CallerNow())))
	{
		return;
	}
	if (bLeavesOutOwnLines)
	{
		const FString Name = Category.ToString();
		if (Name.StartsWith(TEXT("LogEngineWire")) || Name.StartsWith(TEXT("LogMcp")))
		{
			return;
		}
	}
	FKept Each{{FString(V), Level, Category}, FString()};
	while (Each.Line.Text.EndsWith(TEXT("\n")))
	{
		Each.Line.Text.LeftChopInline(1);
	}
	// What it names by a bare name is looked up now, while those objects are in memory (and before the lock).
	Each.Named = Held ? McpLogReaders::NamedNow(Each.Line.Text) : FString();
	FScopeLock Lock(&Guard);
	if (Kept.Num() < MaxLines)
	{
		Kept.Add(MoveTemp(Each));
	}
}

int32 FMcpLogCapture::Num() const
{
	FScopeLock Lock(&Guard);
	return Kept.Num();
}

TArray<FMcpLogCapture::FLine> FMcpLogCapture::TakeShown()
{
	TArray<FKept> Taken;
	{
		FScopeLock Lock(&Guard);
		Taken = MoveTemp(Kept);
	}
	TArray<FLine> Shown;
	if (!Held)
	{
		for (FKept& Each : Taken)
		{
			Shown.Add(MoveTemp(Each.Line));
		}
		return Shown;
	}
	// As its caller: a line whose names could not be looked up as it was logged (a package save logs its refusal while
	// it runs) is looked up now, still inside the call, unless a garbage collection since may have taken what it named:
	// then, or while they still cannot be looked up, it stays withheld.
	const McpCapabilityPrincipal::FActiveRequestScope Scope(&Held.GetValue());
	for (FKept& Each : Taken)
	{
		const FString Named = Each.Named == McpLogReaders::NamesUnread && !bCollected ? McpLogReaders::NamedNow(Each.Line.Text) : Each.Named;
		// Judged outside the lock, as a reply shows it: the redactor asks the engine for its content mounts.
		if (McpLogReaders::MayShow(*Held, EngineWireSubsystemResponse::SanitizeEngineErrorForResponse(Each.Line.Text), Named))
		{
			Shown.Add(MoveTemp(Each.Line));
		}
	}
	return Shown;
}
