// Copyright (c) 2025 EngineWire Contributors
//
// The one place an execute enters the receipt ledger (McpReceiptLedger.h): the completion funnel after a dispatched
// call's receipt is built, and the pre-queue gate when the policy refuses a call.

#include "MCP/Ledger/McpReceiptLedger.h"

#include "MCP/Execute/McpNativeGatewayCanonicalRecords.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"

void McpLedgerRecord(const FString& CapabilityId, const FString& Principal, const TSharedPtr<FJsonObject>& Params,
                     const FString& Status, const TSharedPtr<FJsonObject>& Receipt, bool bCallerHeld)
{
    FMcpLedgerEntryInput Input;
    Input.CapabilityId = CapabilityId;
    Input.Principal = Principal;
    Input.Params = Params;
    Input.Status = Status;
    Input.Receipt = Receipt;
    if (const FMcpCapabilityRecord* Record = FMcpCanonicalRecordIndex::Get().FindById(CapabilityId))
    {
        Input.Tool = Record->Parent;
        Input.Action = McpCapabilityPublicAction(*Record);
        Input.Effect = Record->Effect;
    }
    if (Receipt.IsValid())
    {
        Receipt->TryGetStringField(TEXT("correlationId"), Input.CorrelationId);
        Receipt->TryGetStringField(TEXT("errorCode"), Input.ErrorCode);
    }
    const FMcpLedgerHead Head = FMcpReceiptLedger::Get().Append(Input);
    if (Receipt.IsValid() && Head.Index >= 0)
    {
        TSharedPtr<FJsonObject> Ledger = MakeShared<FJsonObject>();
        // Where the log stands counts every caller's calls: a caller held to paths is not told it.
        if (!bCallerHeld)
        {
            Ledger->SetNumberField(TEXT("index"), static_cast<double>(Head.Index));
            Ledger->SetNumberField(TEXT("size"), static_cast<double>(Head.Size));
            Ledger->SetStringField(TEXT("root"), Head.Root);
        }
        // The entry's params digest starts with this nonce: only the caller can check its parameters against the log.
        Ledger->SetStringField(TEXT("paramsNonce"), Head.ParamsNonce);
        Receipt->SetObjectField(TEXT("ledger"), Ledger);
    }
}
