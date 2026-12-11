// Copyright (c) 2025 EngineWire Contributors
//
// The write contracts' step in the reply funnel (McpWriteContracts.h): judge a successful reply, forget any other.

#include "Domains/Debug/WriteContracts/McpWriteContracts.h"

#include "Core/Journal/McpChangeJournal.h"
#include "Core/Requests/McpUndoLedger.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Misc/ScopeExit.h"

namespace McpWriteContracts
{
bool SettleReply(const FString& RequestId, bool bJudge, const TSharedPtr<FJsonObject>& Result, TSharedPtr<FJsonObject>& OutResult, FString& OutMessage)
{
    // What the request touched, kept over its brackets for this reply, goes with it, judged or not.
    ON_SCOPE_EXIT { McpChangeJournal::ForgetTouches(RequestId); };
    if (!bJudge)
    {
        Forget(RequestId);
        return false;
    }
    OutResult = Result;
    if (End(RequestId, OutResult, OutMessage))
    {
        return false;
    }
    McpPrequeueGate::ForgetConsentForRequest(RequestId);
    McpUndoLedger::Describe(RequestId, OutResult);
    return true;
}
} // namespace McpWriteContracts
