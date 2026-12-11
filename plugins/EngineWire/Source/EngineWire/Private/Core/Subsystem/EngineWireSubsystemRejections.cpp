#include "EngineWireSubsystem.h"

// The replies to a request the queue would not take (EAutomationQueueRejection), apart from the response funnel.

void UEngineWireSubsystem::SendAutomationRejection(
    TSharedPtr<FMcpBridgeWebSocket> TargetSocket,
    const FString& RequestId,
    EAutomationQueueRejection Reason)
{
    FString Code;
    FString Message;
    DescribeQueueRejection(Reason, Code, Message);
    SendAutomationError(TargetSocket, RequestId, Message, Code);
}

void UEngineWireSubsystem::DescribeQueueRejection(
    EAutomationQueueRejection Reason, FString& Code, FString& Message)
{
    Code = TEXT("AUTOMATION_REQUEST_REJECTED");
    Message = TEXT("Automation request rejected");
    switch (Reason)
    {
        case EAutomationQueueRejection::NotAccepting:
            Code = TEXT("AUTOMATION_NOT_ACCEPTING");
            Message = TEXT("Automation request rejected: subsystem is not accepting requests");
            break;
        case EAutomationQueueRejection::AlreadyCanceled:
            Code = TEXT("AUTOMATION_ALREADY_CANCELED");
            Message = TEXT("Automation request rejected: request was already canceled");
            break;
        case EAutomationQueueRejection::QueueFull:
            Code = TEXT("AUTOMATION_QUEUE_FULL");
            Message = TEXT("Automation request rejected: queue is full");
            break;
        case EAutomationQueueRejection::GameThreadStalled:
        {
            // Say what holds the editor and how far it has got (read off the game thread), not only that it is held.
            Code = TEXT("EDITOR_BLOCKED");
            const FString Work = EngineWire::DescribeEditorWork();
            Message = Work.IsEmpty()
                ? FString::Printf(TEXT("Automation request rejected: the editor game thread has not ticked for over %d s (a modal dialog or a blocking operation is holding it); dismiss it and retry"), GameThreadStallSeconds)
                : FString::Printf(TEXT("Not run: Unreal is %s. Send this call again once that is done; until then every call answers with its progress."), *Work);
            break;
        }
        case EAutomationQueueRejection::SessionQueueFull:
            Code = TEXT("AUTOMATION_SESSION_QUEUE_FULL");
            Message = TEXT("Automation request rejected: this session already has the maximum number of queued requests; retry after your queued work drains");
            break;
        default:
            break;
    }
}
