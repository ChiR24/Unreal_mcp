#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "MCP/Execute/McpNativeGatewayReceipt.h"

#include "Containers/StringConv.h"
#include "Core/Journal/McpChangeJournal.h"
#include "Dom/JsonValue.h"
#include "Foundation/McpIdempotencyLedger.h"
#include "MCP/Gateway/McpNativeGatewayCanonicalJson.h"
#include "MCP/Execute/McpNativeGatewayExecuteRequest.h"
#include "MCP/Execute/McpNativeGatewayValidation.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Foundation/McpSecureTokenCompare.h"

FString McpCanonicalFingerprint(const FString& CapabilityId, const TSharedPtr<FJsonObject>& Params)
{
	// Sorted keys make the digest order-independent: payloads differing only in
	// key order share a fingerprint. A null Params renders as {}.
	FString Rendered;
	// A render that stopped part way is a prefix other payloads share; a fresh GUID
	// fails closed (a retry reads as a conflict, never as someone else's replay).
	if (!McpCanonicalJsonObject(Params, Rendered, /*bAllowFractions=*/true))
	{
		Rendered = TEXT("!unrenderable:") + FGuid::NewGuid().ToString();
	}
	const FString Canonical = CapabilityId + TEXT(" ") + Rendered;

	return McpSha256Hex(Canonical);
}

bool McpValidateIdempotencyKeyOption(
	const TSharedPtr<FJsonObject>& Options, FMcpSemanticError& OutError)
{
	if (!Options.IsValid())
	{
		return true;
	}
	const TSharedPtr<FJsonValue> Key = Options->TryGetField(TEXT("idempotencyKey"));
	if (!Key.IsValid())
	{
		return true;
	}
	FString Value;
	const bool bBoundedString = Key->Type == EJson::String && McpHandlerUtils::TryGetJsonValueString(Key, Value) &&
		Value.Len() >= 1 && Value.Len() <= 128;
	if (bBoundedString)
	{
		return true;
	}
	OutError = McpValidationError(TEXT("INVALID_OPTIONS"),
		TEXT("options.idempotencyKey must be a string of 1..128 characters."),
		TEXT("/options/idempotencyKey"));
	OutError.Option = TEXT("idempotencyKey");
	return false;
}

void McpSettleIdempotency(const FString& Slot, bool bSuccess, const TSharedPtr<FJsonObject>& Receipt)
{
	if (Slot.IsEmpty())
	{
		return;
	}
	FMcpIdempotencyLedger& Ledger = FMcpIdempotencyLedger::Get();
	if (!bSuccess || !Receipt.IsValid())
	{
		Ledger.Abandon(Slot);
		return;
	}
	FString ReceiptJson;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&ReceiptJson);
	FJsonSerializer::Serialize(Receipt.ToSharedRef(), Writer);
	// A replay repeats what the call did, not the restart notice its reply carried (told once, on that reply).
	Ledger.Complete(Slot, McpChangeJournal::WithoutRestartNotice(ReceiptJson));
}

TSharedPtr<FJsonObject> McpClaimIdempotencyKey(const FString& PrincipalIdentity, const FString& Fingerprint,
	const FMcpGatewayExecutePlan& Plan, FMcpReceiptContext& Context)
{
	FMcpIdempotencyLedger& Ledger = FMcpIdempotencyLedger::Get();
	FString Slot;
	FString ReplayReceiptJson;
	const EMcpIdempotencyOutcome Outcome =
		Ledger.Begin(PrincipalIdentity, Plan.CapabilityId, Context.IdempotencyId, Fingerprint, Slot, ReplayReceiptJson);
	if (Outcome == EMcpIdempotencyOutcome::Replay)
	{
		TSharedPtr<FJsonObject> Recorded;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ReplayReceiptJson);
		if (FJsonSerializer::Deserialize(Reader, Recorded) && Recorded.IsValid())
		{
			// The recorded receipt describes the FIRST call, so its correlation id names an exchange this client never
			// made. Sent unchanged, a client joining on correlationId saw a mismatch it could not tell from a bug. The
			// envelope names THIS call, `replayed` says why the body is the earlier one, and `replayedFrom` keeps the
			// original joinable.
			FString RecordedCorrelation;
			if (Recorded->TryGetStringField(TEXT("correlationId"), RecordedCorrelation))
			{
				Recorded->SetStringField(TEXT("replayedFrom"), RecordedCorrelation);
			}
			Recorded->SetBoolField(TEXT("replayed"), true);
			Recorded->SetStringField(TEXT("correlationId"), Context.CorrelationId);
			return Recorded;
		}
		Ledger.Abandon(Slot);
	}
	else if (Outcome == EMcpIdempotencyOutcome::InFlight || Outcome == EMcpIdempotencyOutcome::Conflict)
	{
		const FString Detail = Outcome == EMcpIdempotencyOutcome::InFlight
			? TEXT("This idempotency key is already executing, and one key never runs a call twice. Send the same call again "
				"once it has ended: if it succeeded, its receipt is replayed; if it failed, it runs again.")
			: TEXT("This idempotency key was already used with different parameters. Use a new idempotency key, or resend the original parameters to replay the recorded receipt.");
		return McpBuildErrorReceipt(Plan.CapabilityId, McpExecutionError(TEXT("IDEMPOTENCY_CONFLICT"), Detail, false), Context);
	}
	else if (Outcome == EMcpIdempotencyOutcome::First)
	{
		Context.IdempotencySlot = Slot;
	}
	// The call would run now, so what the editor is doing now decides; the claim is let go, keeping the key free.
	if (Plan.EditorStateRefusal.IsValid())
	{
		if (!Context.IdempotencySlot.IsEmpty())
		{
			Ledger.Abandon(Context.IdempotencySlot);
			Context.IdempotencySlot.Empty();
		}
		return Plan.EditorStateRefusal;
	}
	return nullptr;
}
