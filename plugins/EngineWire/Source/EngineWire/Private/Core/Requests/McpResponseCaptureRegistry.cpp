// McpResponseCaptureRegistry.cpp — see header.

#include "Core/Requests/McpResponseCaptureRegistry.h"

#include "HAL/PlatformTime.h"

FMcpResponseCaptureRegistry& FMcpResponseCaptureRegistry::Get()
{
	static FMcpResponseCaptureRegistry Instance;
	return Instance;
}

void FMcpResponseCaptureRegistry::Begin(const FString& RequestId, bool bBatchStep)
{
	FScopeLock Lock(&Mutex);
	FMcpCapturedResponse Slot;
	Slot.bBatchStep = bBatchStep;
	Pending.Add(RequestId, Slot);
}

bool FMcpResponseCaptureRegistry::TryCapture(const FString& RequestId, bool bSuccess,
                                             const FString& Message,
                                             const TSharedPtr<FJsonObject>& Result,
                                             const FString& ErrorCode, bool bInRequest,
                                             const TArray<FString>& LoggedErrors,
                                             const TArray<FString>& LoggedWarnings)
{
	FScopeLock Lock(&Mutex);
	FMcpCapturedResponse* Slot = Pending.Find(RequestId);
	if (Slot == nullptr)
	{
		return false;
	}
	Slot->bCaptured = true;
	Slot->bSuccess = bSuccess;
	Slot->Message = Message;
	Slot->ErrorCode = ErrorCode;
	Slot->Result = Result;
	Slot->bInRequest = bInRequest;
	Slot->LoggedErrors = LoggedErrors;
	Slot->LoggedWarnings = LoggedWarnings;
	Slot->CapturedSeconds = FPlatformTime::Seconds();
	return true;
}

FMcpCapturedResponse FMcpResponseCaptureRegistry::End(const FString& RequestId)
{
	FScopeLock Lock(&Mutex);
	FMcpCapturedResponse Captured;
	Pending.RemoveAndCopyValue(RequestId, Captured);
	return Captured;
}

bool FMcpResponseCaptureRegistry::Abandon(const FString& RequestId)
{
	FScopeLock Lock(&Mutex);
	FMcpCapturedResponse* Slot = Pending.Find(RequestId);
	if (Slot == nullptr || Slot->bCaptured)
	{
		Pending.Remove(RequestId);
		return true;
	}
	Slot->bAbandoned = true;
	return false;
}

bool FMcpResponseCaptureRegistry::DropAbandoned(const FString& RequestId)
{
	FScopeLock Lock(&Mutex);
	const FMcpCapturedResponse* Slot = Pending.Find(RequestId);
	if (Slot == nullptr || !Slot->bAbandoned)
	{
		return false;
	}
	Pending.Remove(RequestId);
	return true;
}

bool FMcpResponseCaptureRegistry::HasReply(const FString& RequestId) const
{
	FScopeLock Lock(&Mutex);
	const FMcpCapturedResponse* Slot = Pending.Find(RequestId);
	return Slot && Slot->bCaptured;
}

bool FMcpResponseCaptureRegistry::IsCapturing(const FString& RequestId) const
{
	FScopeLock Lock(&Mutex);
	return Pending.Contains(RequestId);
}

bool FMcpResponseCaptureRegistry::IsBatchStep(const FString& RequestId) const
{
	FScopeLock Lock(&Mutex);
	const FMcpCapturedResponse* Slot = Pending.Find(RequestId);
	return Slot && Slot->bBatchStep;
}
