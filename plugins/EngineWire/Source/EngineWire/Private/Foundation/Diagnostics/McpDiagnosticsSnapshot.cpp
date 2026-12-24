#include "Foundation/Diagnostics/McpDiagnosticsSnapshot.h"

#include "Async/Async.h"
#include "Containers/StringConv.h"
#include "Foundation/Diagnostics/McpDiagnosticsSnapshotFileNames.h"
#include "Foundation/Diagnostics/McpDiagnosticsSnapshotSchema.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "EngineWireLog.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Foundation/McpSecureTokenCompare.h"

namespace
{
// Only a truncated hex prefix is ever recorded as an identity.
FString FSHA256TruncatedDigest(const FString& Raw, int32 MaxHexChars)
{
	return McpSha256Hex(Raw).Left(MaxHexChars);
}
} // namespace

FMcpDiagnosticsSnapshot& FMcpDiagnosticsSnapshot::Get()
{
	static FMcpDiagnosticsSnapshot Instance;
	return Instance;
}

void FMcpDiagnosticsSnapshot::SetClock(TFunction<double()> InClock)
{
	FScopeLock Lock(&Mutex);
	Clock = MoveTemp(InClock);
}

void FMcpDiagnosticsSnapshot::SetRootOverride(const FString& InRoot)
{
	FScopeLock Lock(&Mutex);
	RootOverride = InRoot;
}

void FMcpDiagnosticsSnapshot::Reset()
{
	FScopeLock Lock(&Mutex);
	Clock.Reset();
	RootOverride.Reset();
	CachedRoot.Reset();
	bRootCached = false;
	State = McpDiagnosticsSchema::FMcpDiagnosticsSnapshotState();
	PreviousState = McpDiagnosticsSchema::FMcpDiagnosticsSnapshotState();
	bHasPrevious = false;
	bWarnedAboutCurrent = false;
	bWarnedAboutPrevious = false;
	bDirty = false;
	LastPersistTime = 0.0;
	InstanceId.Reset();
	Pid = 0;
	StartTimeUtc.Reset();
}

void FMcpDiagnosticsSnapshot::InitializeFromGameThread()
{
	FScopeLock Lock(&Mutex);
	if (bRootCached || !RootOverride.IsEmpty())
	{
		return;
	}
	CachedRoot = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MCP"), TEXT("diagnostics"));
	bRootCached = true;
}

void FMcpDiagnosticsSnapshot::EnsureInstanceAttributionLocked()
{
	if (InstanceId.IsEmpty())
	{
		Pid = static_cast<int32>(FPlatformProcess::GetCurrentProcessId());
		InstanceId = FSHA256TruncatedDigest(FString::Printf(TEXT("mcp-instance|%d|%.3f"), Pid, Now()), 32);
		StartTimeUtc = FDateTime::UtcNow().ToIso8601();
	}
	// The record written to disk and shown by ue://health is State: the run that wrote it names itself there, so a
	// reader tells this editor run from the one before it (which an event-less run leaves in place).
	State.InstanceId = InstanceId;
	State.Pid = Pid;
	State.StartTimeUtc = StartTimeUtc;
}

void FMcpDiagnosticsSnapshot::RecordAdmission(const FString& RequestId, const FString& CorrelationId, const FString& CanonicalAction, const FString& Origin, int32 QueueDepth)
{
	FScopeLock Lock(&Mutex);
	EnsureInstanceAttributionLocked();
	State.Requests += 1;
	State.bHasRequest = true;
	State.RequestId = RequestId.Left(McpDiagnosticsSchema::MaxIdLength);
	State.CorrelationId = CorrelationId.Left(McpDiagnosticsSchema::MaxIdLength);
	State.CanonicalAction = McpDiagnosticsSchema::CoerceCanonicalAction(CanonicalAction);
	State.Origin = McpDiagnosticsSchema::CoerceOrigin(Origin);
	State.QueueDepth = QueueDepth;
	State.EnqueueAt = Now();
	State.DispatchAt = 0.0;
	State.TerminalAt = 0.0;
	State.TerminalClass.Reset();
	bDirty = true;
}

void FMcpDiagnosticsSnapshot::RecordPreDispatch(const FString& RequestId, int32 QueueDepth)
{
	FScopeLock Lock(&Mutex);
	if (State.bHasRequest && State.RequestId == RequestId.Left(McpDiagnosticsSchema::MaxIdLength))
	{
		State.QueueDepth = QueueDepth;
		State.DispatchAt = Now();
		bDirty = true;
	}
}

void FMcpDiagnosticsSnapshot::RecordRefusal(const FString& RequestId, const FString& RefusalCode, int32 QueueDepth)
{
	FScopeLock Lock(&Mutex);
	EnsureInstanceAttributionLocked();
	State.Refusals += 1;
	State.TerminalClass = McpDiagnosticsSchema::CoerceTerminalClass(RefusalCode);
	State.TerminalAt = Now();
	if (!RequestId.IsEmpty())
	{
		State.bHasRequest = true;
		State.RequestId = RequestId.Left(McpDiagnosticsSchema::MaxIdLength);
		State.QueueDepth = QueueDepth;
	}
	bDirty = true;
}

void FMcpDiagnosticsSnapshot::RecordTerminal(const FString& RequestId, const FString& TerminalClass)
{
	FScopeLock Lock(&Mutex);
	const FString Coerced = McpDiagnosticsSchema::CoerceTerminalClass(TerminalClass);
	// Counted whichever request it ended: of two under way, the earlier one's failure was lost, as only the later is shown.
	if (State.bHasRequest && Coerced != TEXT("success") && Coerced != McpDiagnosticsSchema::UnknownValue())
	{
		++State.Failures;
		bDirty = true;
	}
	if (!State.bHasRequest || (!RequestId.IsEmpty() && State.RequestId != RequestId.Left(McpDiagnosticsSchema::MaxIdLength)))
	{
		return;
	}
	State.TerminalClass = Coerced;
	State.TerminalAt = Now();
	State.QueueWaitMs = FMath::Max(0, FMath::TruncToInt((State.DispatchAt - State.EnqueueAt) * 1000.0));
	bDirty = true;
}

void FMcpDiagnosticsSnapshot::RecordHandshake(bool bSuccess)
{
	FScopeLock Lock(&Mutex);
	EnsureInstanceAttributionLocked();
	State.bHasHandshake = true;
	State.HandshakeOk = bSuccess;
	State.HandshakeAt = Now();
	bDirty = true;
}

void FMcpDiagnosticsSnapshot::RecordDisconnect(const FString& Reason)
{
	FScopeLock Lock(&Mutex);
	EnsureInstanceAttributionLocked();
	State.bHasDisconnect = true;
	State.DisconnectReason = McpDiagnosticsSchema::CoerceDisconnectReason(Reason);
	State.DisconnectAt = Now();
	bDirty = true;
}

void FMcpDiagnosticsSnapshot::RecordSessionCreated(const FString& RawNativeSession)
{
	FScopeLock Lock(&Mutex);
	EnsureInstanceAttributionLocked();
	State.bHasSession = true;
	State.SessionsCreated += 1;
	State.SessionsActive += 1;
	State.LastIdentitySha256 = RawNativeSession.IsEmpty() ? FString() : FSHA256TruncatedDigest(RawNativeSession, 32);
	State.SessionAt = Now();
	bDirty = true;
}

void FMcpDiagnosticsSnapshot::RecordSessionClosed()
{
	FScopeLock Lock(&Mutex);
	State.bHasSession = true;
	State.SessionsClosed += 1;
	State.SessionsActive = FMath::Max(0, State.SessionsActive - 1);
	State.SessionAt = Now();
	bDirty = true;
}

bool FMcpDiagnosticsSnapshot::PersistCurrent()
{
	FScopeLock Lock(&Mutex);
	if (DiagnosticsRoot().IsEmpty() || !EnsureDiagnosticsDirectory())
	{
		return false;
	}
	return WriteFileAtomic(McpDiagnosticsSnapshotFileNames::CurrentFileName(), McpDiagnosticsSnapshotFileNames::CurrentTempName(), McpDiagnosticsSchema::SerializeState(State));
}
TSharedRef<FJsonObject> FMcpDiagnosticsSnapshot::CurrentSummaryJson() const
{
	FScopeLock Lock(&Mutex);
	return McpDiagnosticsSchema::BuildSnapshotJson(State);
}

TSharedRef<FJsonObject> FMcpDiagnosticsSnapshot::PreviousSummaryJson() const
{
	FScopeLock Lock(&Mutex);
	return bHasPrevious ? McpDiagnosticsSchema::BuildSnapshotJson(PreviousState) : MakeShared<FJsonObject>();
}

void FMcpDiagnosticsSnapshot::SetSessionFields(const TSharedPtr<FJsonObject>& Data) const
{
	// The current summary is never empty (schemaVersion, instance, counters and lastRequest always appear).
	const TSharedRef<FJsonObject> Previous = PreviousSummaryJson();
	Data->SetField(TEXT("previousSession"), Previous->Values.Num() == 0
		? TSharedPtr<FJsonValue>(MakeShared<FJsonValueNull>())
		: TSharedPtr<FJsonValue>(MakeShared<FJsonValueObject>(Previous)));
	Data->SetObjectField(TEXT("currentSession"), CurrentSummaryJson());
}

FString FMcpDiagnosticsSnapshot::DiagnosticsRoot() const
{
	return !RootOverride.IsEmpty() ? RootOverride : CachedRoot;
}

double FMcpDiagnosticsSnapshot::Now() const
{
	return Clock ? Clock() : static_cast<double>(FDateTime::UtcNow().ToUnixTimestamp());
}

bool FMcpDiagnosticsSnapshot::EnsureDiagnosticsDirectory() const
{
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	return !DiagnosticsRoot().IsEmpty()
		&& (PlatformFile.DirectoryExists(*DiagnosticsRoot()) || PlatformFile.CreateDirectoryTree(*DiagnosticsRoot()));
}

bool FMcpDiagnosticsSnapshot::WriteFileAtomic(const FString& TargetName, const FString& TempName, const FString& Content) const
{
	const FString TempPath = FPaths::Combine(DiagnosticsRoot(), TempName);
	const FString TargetPath = FPaths::Combine(DiagnosticsRoot(), TargetName);
	if (!FFileHelper::SaveStringToFile(Content, *TempPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		return false;
	}
	// IPlatformFile::MoveFile is a plain MoveFileW on Windows and refuses an existing target, so every rewrite of
	// a record after the first failed and left the temp beside a stale file. A crash between the replace and the
	// move leaves only the temp, which RecoverTempFor restores at the next start.
	return IFileManager::Get().Move(*TargetPath, *TempPath, /*Replace=*/true);
}



void FMcpDiagnosticsSnapshot::PersistCurrentAsync()
{
	AsyncTask(ENamedThreads::GameThread, []() { FMcpDiagnosticsSnapshot::Get().PersistCurrent(); });
}
