// McpNativeGatewayExecuteReceiptBuild.cpp — see header.

#include "MCP/Gateway/McpNativeGatewayExecuteReceiptBuild.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "MCP/Execute/Request/McpExecuteAggregate.h"
#include "MCP/Execute/Request/McpExecuteBudget.h"
#include "MCP/Execute/Request/McpExecuteSelect.h"
#include "MCP/Execute/Request/McpExecuteSelectPage.h"
#include "MCP/Execute/Request/McpExecuteVerify.h"
#include "MCP/Execute/McpNativeGatewayValidation.h"
#include "MCP/Execute/McpNativeReceiptRedaction.h"
#include "MCP/Execute/McpNativeGatewayCanonicalRecords.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewayGuidance.h"

namespace
{
// A refusal the client can act on names the capability's own parameters, not
// paging it may not have, and hands back an executable call.
TSharedPtr<FJsonObject> DescribeGuidance(const FString& CapabilityId)
{
	const FMcpCapabilityRecord* Record = FMcpCanonicalRecordIndex::Get().FindById(CapabilityId);
	if (Record == nullptr)
	{
		return nullptr;
	}
	return GatewaySchemaGuidance(Record->Parent, McpCapabilityPublicAction(*Record), FString());
}

// True for a capability that changes something: its call ran, whatever became of its reply.
bool ChangesSomething(const FString& CapabilityId)
{
	const FMcpCapabilityRecord* Record = FMcpCanonicalRecordIndex::Get().FindById(CapabilityId);
	return Record != nullptr && Record->Effect != TEXT("read");
}

// RESULT_TOO_LARGE says how to come under the limit. The refusal only pointed at describe, so the same oversized call
// was simply sent again. What works on every capability comes first (the limit is held against the fields a call
// keeps); then the capability's own filters: on a read, an optional parameter whose name carries a narrowing word.
// A write's parameters say what to write and a required one names the subject, and neither narrows what comes back:
// a rig builder's refusal named its mesh path and its output path.
TSharedPtr<FJsonObject> NarrowingGuidance(const FString& CapabilityId, const TSharedPtr<FJsonObject>& OutputSchema)
{
	TSharedPtr<FJsonObject> Guidance = DescribeGuidance(CapabilityId);
	const FMcpCapabilityRecord* Record = FMcpCanonicalRecordIndex::Get().FindById(CapabilityId);
	const TSharedPtr<FJsonObject>* Properties = nullptr;
	if (!Guidance.IsValid() || Record == nullptr || !Record->InputSchema.IsValid() ||
		!Record->InputSchema->TryGetObjectField(TEXT("properties"), Properties) || Properties == nullptr)
	{
		return Guidance;
	}
	// The words a narrowing parameter carries in its name.
	static const TCHAR* const NarrowingWords[] = {
		TEXT("summary"), TEXT("filter"), TEXT("name"), TEXT("path"), TEXT("kind"), TEXT("type"), TEXT("limit"),
		TEXT("offset"), TEXT("page"), TEXT("cursor"), TEXT("count"), TEXT("max"), TEXT("top"), TEXT("depth")};
	TArray<TSharedPtr<FJsonValue>> Suggestions;
	for (const FString& Way : McpExecuteBudget::FitSuggestions(OutputSchema))
	{
		Suggestions.Add(MakeShared<FJsonValueString>(Way));
	}
	const TArray<TSharedPtr<FJsonValue>>* Required = nullptr;
	Record->InputSchema->TryGetArrayField(TEXT("required"), Required);
	for (const auto& Pair : (*Properties)->Values)
	{
		const FString PairKey(*Pair.Key);
		const FString Lower = PairKey.ToLower();
		const bool bNamesTheSubject = Record->Effect != TEXT("read") || (Required && Required->ContainsByPredicate(
			[&PairKey](const TSharedPtr<FJsonValue>& Name) { return Name.IsValid() && Name->AsString() == PairKey; }));
		for (const TCHAR* Word : NarrowingWords)
		{
			if (!bNamesTheSubject && Lower.Contains(Word))
			{
				Suggestions.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("narrow with '%s'"), *PairKey)));
				break;
			}
		}
		if (Suggestions.Num() >= 6)
		{
			break;
		}
	}
	Guidance->SetArrayField(TEXT("suggestions"), Suggestions);
	return Guidance;
}
}

// A gateway execute call answers with a semantic receipt: the handler result
// is checked against the capability output schema first, so a schema violation
// is reported as an error instead of being returned as a success.
TSharedPtr<FJsonObject> McpBuildGatewayExecuteReceipt(
	const FString& CapabilityId, const TSharedPtr<FJsonObject>& OutputSchema,
	const FMcpReceiptContext& Context, bool bSuccess, const FString& Message,
	const TSharedPtr<FJsonObject>& Result, const FString& ErrorCode)
{
	if (!bSuccess)
	{
		FMcpSemanticError Error;
		if (ErrorCode == TEXT("NOT_CONNECTED"))
		{
			Error = McpDispatchError(ErrorCode, TEXT("NOT_CONNECTED"), Message, true);
		}
		else if (ErrorCode == TEXT("NOT_AVAILABLE") || ErrorCode == TEXT("AUTOMATION_QUEUE_FULL")
			|| ErrorCode == TEXT("INVALID_SESSION"))
		{
			Error = McpDispatchError(ErrorCode, TEXT("DISPATCH_ERROR"), Message, true);
		}
			else
			{
				Error = McpUnrealExecutionError(Message, Result);
				if (!ErrorCode.IsEmpty())
				{
					Error.GatewayCode = ErrorCode;
					Error.HandlerCode = ErrorCode;
				}
			}
		return McpBuildErrorReceipt(CapabilityId, Error, Context);
	}

	// Project the handler result to the capability's declared output fields
	// before validating and publishing it. This keeps undeclared native transport and
	// verification fields (compiled, saved, scsVerification, assetPath, ...) from
	// turning a correct success payload into OUTPUT_SCHEMA_VIOLATION. The native
	// completion carries the success verdict separately from the payload (the
	// WebSocket frame embeds it), so it is reunited
	// first; the projected output is what is both validated and published.
	// The 100k budget exists to stop an unbounded listing from flooding a client, and
	// every capability that can page or filter keeps it. An image can do neither: it is
	// one indivisible base64 string, so the cap turned a working capture (a screenshot, a
	// widget preview) into RESULT_TOO_LARGE with advice ("retry with pagination") that
	// cannot be followed. The budget follows the reply's shape, not the capability that
	// sent it: a top-level imageBase64 string of at most 6000000 characters adds its own
	// length to the flat 100000. The rest of the reply is still held to 100k, and an image
	// past its own ceiling is refused.
	// A list a handler sends inside its data payload is aggregated and paged as one at the root (the projection reads both).
	TSharedPtr<FJsonObject> Published = McpLiftReplyPayload(Result, OutputSchema);
	// Masked before anything shapes it. A value is known for a credential by the name beside it ({name: "ApiToken",
	// defaultValue: ...}), and options.select, options.aggregate and a query over a kept list can each leave that name out.
	McpMaskSecretsDeep(Published);
	int32 ResultCharBudget = McpReplyCharBudget;
	FString ImageBase64;
	if (Published.IsValid() && Published->TryGetStringField(TEXT("imageBase64"), ImageBase64) && ImageBase64.Len() <= 6000000)
	{
		ResultCharBudget += ImageBase64.Len();
	}

	int64 SerializedChars = 0;
	TSharedPtr<FJsonObject> PageBlock;
	// options.aggregate counts a list in the plugin instead of sending it (Request/McpExecuteAggregate.cpp).
	const TSharedPtr<FJsonObject> AggregateBlock = Context.Aggregate.IsValid() && Result.IsValid()
		? McpExecuteAggregate::Apply(Context.Aggregate, OutputSchema, Published) : nullptr;
	// options.maxReplyChars (Request/McpExecuteBudget.h): details and examples go first, then the pager below, then strings.
	// It is a ceiling on the text a caller reads: a picture rides in its own content block, so the length the limit
	// above gave it stays on top, and neither the size checks nor the string cutting count or touch it.
	const int32 Budget = McpExecuteBudget::Of(Context.Shape);
	TArray<FString> Cuts;
	// Under options.select / omit the reply is what the caller reads, and every limit is held against that: when the
	// fields it keeps fit, nothing is dropped, cut, paged or refused for the ones it leaves out (the data as the
	// receipt will carry it, less room for the verdict and message it adds). ReadChars is -1 when nothing trims.
	const int32 Ceiling = Budget > 0 && Budget < McpReplyCharBudget ? ResultCharBudget - McpReplyCharBudget + Budget : ResultCharBudget;
	const int32 ReadLimit = Ceiling - Message.Len() - 64;
	const int64 ReadChars = McpExecuteSelect::Trims(Context.Shape)
		? McpExecuteSelect::CharsAsRead(Context.Shape, McpProjectCanonicalOutput(Published, OutputSchema)) : -1;
	const bool bFitsAsRead = ReadChars >= 0 && ReadChars <= ReadLimit;
	if (Ceiling < ResultCharBudget)
	{
		ResultCharBudget = Ceiling;
		if (!bFitsAsRead) Published = McpExecuteBudget::DropExtras(Published, OutputSchema, Ceiling, Cuts);
	}
	// A payload reporting a failure is never paged.
	bool bPayloadOk = true;
	if (Result.IsValid()) Result->TryGetBoolField(TEXT("success"), bPayloadOk);
	// With no options.maxReplyChars, a result past McpReplyPageChars pages its largest list at that size; one that
	// cannot page (no such list, an image) goes on to the safety limit below whole. Under options.select / omit the size
	// is what the caller reads: kept fields that fit one page are not paged (a count selected from a list past the
	// safety limit came with a page block whose pages held nothing the caller had asked for), and the pager sizes
	// each row by the fields the page owner's select and omit keep of it.
	const bool bOverAPage = ReadChars >= 0 ? ReadChars > McpReplyPageChars : McpSerializedResultExceeds(Published, McpReplyPageChars);
	if (Budget == 0 && bOverAPage && ImageBase64.IsEmpty() && bPayloadOk && Context.PageOwner.IsValid())
	{
		FMcpResultPage Paged;
		if (McpFirstResultPage(Published, McpReplyPageChars, *Context.PageOwner, Paged, false, OutputSchema))
		{
			Published = Paged.Result;
			PageBlock = Paged.Page;
		}
	}
	if (!PageBlock.IsValid() && !bFitsAsRead && McpSerializedResultExceeds(Published, ResultCharBudget, &SerializedChars))
	{
		// The top-level array that carries the size goes out a page at a time instead, or every array in turn when the
		// others alone are too large (McpNativeResultPages.cpp). Under options.maxReplyChars, when an item alone is too
		// large to page, long strings are cut and the cut result is paged.
		const auto Page = [&]()
		{
			FMcpResultPage Paged;
			if (!bPayloadOk || !Context.PageOwner.IsValid() || !McpFirstResultPage(Published, ResultCharBudget, *Context.PageOwner, Paged, true, OutputSchema))
			{
				return false;
			}
			Published = Paged.Result;
			PageBlock = Paged.Page;
			if (Budget > 0) Cuts.Add(Paged.Page->HasField(TEXT("lists")) ? TEXT("paged its lists in turn (page.nextCall reads on)")
				: TEXT("paged the largest list (page.nextCall reads on)"));
			return true;
		};
		const TSharedPtr<FJsonObject> Uncut = Published; // CutStrings leaves a cut copy behind even where it does not fit
		const int32 CutsBefore = Cuts.Num();
		if (!Page() && !(Budget > 0 && bPayloadOk && McpExecuteBudget::CutStrings(Published, ResultCharBudget, Cuts, Page)))
		{
			// A call that changed something is answered all the same, without its largest fields (cuts names them): refused,
			// it read as a write that had failed, and sent again it ran twice or met what its first run had made. So is a
			// read under the caller's own ceiling: refused, it had run for nothing. The fields it keeps are whole: strings
			// cut in a field that is then left out are no cut the caller sees.
			Published = Uncut;
			Cuts.SetNum(CutsBefore);
			const bool bRead = !ChangesSomething(CapabilityId);
			if (!(bPayloadOk && (!bRead || Budget > 0) && McpExecuteBudget::DropLargest(Published, OutputSchema, ResultCharBudget, Cuts, bRead)))
			{
				FMcpSemanticError TooLarge = McpOutputError(TEXT("RESULT_TOO_LARGE"), Budget > 0
					? FString::Printf(TEXT("Result is %lld chars, over options.maxReplyChars %d even with its details dropped and long strings cut. Raise it, keep only the fields you read with options.select, or count a list with options.aggregate."), SerializedChars, Budget)
					: FString::Printf(TEXT("Result exceeded the gateway safety limit (%lld chars). Keep only the fields you read with options.select, count a list with options.aggregate, or narrow the request with one of this capability's own filter parameters."), SerializedChars));
				if (bPayloadOk && !bRead) TooLarge.Message += TEXT(" The call ran, and what it changed stays: do not send it again.");
				TooLarge.bHasResultChars = true;
				TooLarge.ResultChars = SerializedChars;
				return McpBuildErrorReceipt(CapabilityId, TooLarge, Context, NarrowingGuidance(CapabilityId, OutputSchema));
			}
		}
	}

	TSharedPtr<FJsonObject> WithVerdict = MakeShared<FJsonObject>();
	if (Published.IsValid())
	{
		WithVerdict->Values = Published->Values;
	}
	// A handler that answers success:false inside its payload has failed even
	// when the completion frame said otherwise; surface it as an error
	// instead of a "success" wrapping a failure.
	bool bPayloadSuccess = true;
	if (WithVerdict->TryGetBoolField(TEXT("success"), bPayloadSuccess) && !bPayloadSuccess)
	{
		FString PayloadMessage;
		if (!WithVerdict->TryGetStringField(TEXT("error"), PayloadMessage) || PayloadMessage.IsEmpty())
		{
			WithVerdict->TryGetStringField(TEXT("message"), PayloadMessage);
		}
		if (PayloadMessage.IsEmpty())
		{
			PayloadMessage = Message.IsEmpty() ? TEXT("Unreal reported a failed execution.") : Message;
		}
		FString PayloadCode;
		WithVerdict->TryGetStringField(TEXT("errorCode"), PayloadCode);
			FMcpSemanticError PayloadError = McpUnrealExecutionError(PayloadMessage, Result);
			if (!PayloadCode.IsEmpty())
			{
				PayloadError.GatewayCode = PayloadCode;
				PayloadError.HandlerCode = PayloadCode;
			}
			return McpBuildErrorReceipt(CapabilityId, PayloadError, Context);
	}
	if (!WithVerdict->HasField(TEXT("success")))
	{
		WithVerdict->SetBoolField(TEXT("success"), true);
	}
	// `message` is carried beside the payload on a native completion but INSIDE
	// it on the WebSocket frame, so reuniting only
	// `success` dropped a field the output schema declares and left the two
	// transports publishing different `data` for the same call.
	if (!Message.IsEmpty() && !WithVerdict->HasField(TEXT("message")))
	{
		WithVerdict->SetStringField(TEXT("message"), Message);
	}
	TSharedPtr<FJsonObject> Canonical =
		McpProjectCanonicalOutput(WithVerdict, OutputSchema);
	const TSharedPtr<FJsonObject> OutputError = ValidateGatewayExecuteOutput(
		CapabilityId, OutputSchema, Canonical, Published, Context);
	if (OutputError.IsValid())
	{
		return OutputError;
	}
	// options.select / omit trim the data the caller reads, once its contract has passed (Request/McpExecuteSelect.cpp):
	// handles and changes still come from the whole result, and a path that matched nothing is a warning.
	FMcpReceiptContext Shaped = Context;
	const TSharedPtr<FJsonObject> Whole = Canonical; // a read-back is judged on the whole data, before select and omit
	if (Context.Shape.IsValid())
	{
		TArray<FString> Unmatched;
		Canonical = McpExecuteSelect::Apply(Context.Shape, Canonical, Unmatched, OutputSchema);
		// A field the size limit left out is named in cuts with its size: that a path into it matched nothing is no news of it.
		Unmatched.RemoveAll([&Cuts](const FString& Warning)
		{
			return Cuts.ContainsByPredicate([&Warning](const FString& Cut)
			{
				FString Field = Cut;
				return Field.RemoveFromStart(TEXT("left out ")) && Field.Split(TEXT(" ("), &Field, nullptr) &&
					(Warning.Contains(TEXT(" path '") + Field + TEXT(".")) || Warning.Contains(TEXT(" path '") + Field + TEXT("'")));
			});
		});
		Shaped.GatewayWarnings.Append(Unmatched);
	}
	const TSharedPtr<FJsonObject> Receipt = McpBuildSuccessReceipt(CapabilityId, Canonical, Shaped, Published, Message);
	if (const FMcpCapabilityRecord* Record = FMcpCanonicalRecordIndex::Get().FindById(CapabilityId))
	{
		McpExecuteVerify::Stamp(Record->Behavior, Context.Shape, Context.Params, Whole, Receipt); // Request/McpExecuteVerify.h
		// S12: a Blueprint graph write compiles and still need not work in Play (the bench's runtime failures did not).
		// A read changed nothing to judge: inspect_graph, of the same family, carried the line on every answer.
		if (Record->Effect != TEXT("read") && Record->Domain == TEXT("blueprint") && (Record->Family == TEXT("graph") || Record->Family == TEXT("code") || Record->Family == TEXT("behaviour")))
		{
			Receipt->SetStringField(TEXT("behaviour"), TEXT("unchecked: no Play run has judged this graph (control_actor sample_motion with judge and startPlay does, in one call)"));
		}
	}
	if (PageBlock.IsValid())
	{
		Receipt->SetObjectField(TEXT("page"), PageBlock);
	}
	if (AggregateBlock.IsValid())
	{
		Receipt->SetObjectField(TEXT("aggregate"), AggregateBlock);
	}
	if (Cuts.Num() > 0)
	{
		Receipt->SetArrayField(TEXT("cuts"), McpHandlerUtils::ToJsonStringArray(Cuts)); // what maxReplyChars took out
	}
	return Receipt;
}
