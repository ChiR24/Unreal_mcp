#include "MCP/Protocol/McpJsonRpcReplyCompaction.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"

#include "MCP/Protocol/McpJsonRpcReplyFields.h"

namespace McpJsonRpcReplyFields
{
// The idempotency ledger keeps the full receipt; only the copy a client reads loses these.
const TCHAR* const LogOnlyExecuteFields[] = {
	TEXT("capabilityId"), TEXT("capability"), TEXT("tool"), TEXT("action"), TEXT("status"), TEXT("options"),
	TEXT("catalogRevision"), TEXT("capabilityRevision"), TEXT("schemaRevision"), TEXT("correlationId"),
	TEXT("replayedFrom"), TEXT("liveRevisions")};

// What ran, kept when the call named it differently (an alias or another action name) and dropped as an echo otherwise:
// its ID, which the next call can send. The same as tool and action, and the name the call used, say nothing more.
const TCHAR* const ResolvedIdentityFields[] = {TEXT("capabilityId"), TEXT("capability")};

// The receipt fields that say what the call did (and whether what it expected holds); the rest is bookkeeping.
const TCHAR* const ReceiptOutcomeLists[] = {TEXT("nextCalls"), TEXT("handles"), TEXT("changes"), TEXT("warnings"),
	TEXT("expectations")};

// Payload lists the receipt reads into its changes, so a copy of them says nothing once changes lists every entry.
const TCHAR* const ReceiptListedFields[] = {TEXT("changedAssets"), TEXT("changedEntities"), TEXT("deleted"), TEXT("affectedActors")};

bool AllListed(const FJsonArray& Items, const TArray<FString>& Listed)
{
	for (const TSharedPtr<FJsonValue>& Item : Items)
	{
		const bool bListed = Item.IsValid() && Item->Type == EJson::String && Listed.ContainsByPredicate(
			[&Item](const FString& Text) { return Text.Equals(Item->AsString(), ESearchCase::CaseSensitive); });
		if (!bListed) return false;
	}
	return true;
}

// A payload list (warnings, or one of ReceiptListedFields) whose every entry the receipt already lists, at its root and
// down details (where the receipt collects them).
TSharedPtr<FJsonObject> WithoutListed(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, const TArray<FString>& Listed)
{
	TSharedPtr<FJsonObject> Out = Copy(Payload);
	const FJsonArray* List = ArrayField(Out, Field);
	if (List && AllListed(*List, Listed)) Out->RemoveField(Field);
	if (const TSharedPtr<FJsonObject> Details = McpHandlerUtils::GetObjectFieldOrNull(Out, TEXT("details")))
	{
		Out->SetObjectField(TEXT("details"), WithoutListed(Details, Field, Listed));
	}
	return Out;
}

// The projection puts the declared fields at the top of data and the rest in details: a value there (a path or a
// name of 8 or more characters) that repeats a declared field's (the read-back assetPath of a widgetPath, actorName
// beside name) or one of the receipt's changes says nothing new, nor does an assetName those paths end in; the receipt
// read its fields from the full result before this.
TSharedPtr<FJsonObject> WithoutRepeatedValues(const TSharedPtr<FJsonObject>& Data, const TArray<FString>& Changes)
{
	const TSharedPtr<FJsonObject> Details = McpHandlerUtils::GetObjectFieldOrNull(Data, TEXT("details"));
	if (!Details) return Data;
	TArray<FString> Declared = Changes;
	for (const auto& Field : Data->Values)
	{
		if (Field.Value.IsValid() && Field.Value->Type == EJson::String) Declared.Add(Field.Value->AsString());
	}
	TSharedPtr<FJsonObject> Kept = MakeShared<FJsonObject>();
	for (const auto& Field : Details->Values)
	{
		const FString Key = McpJsonKey(Field.Key);
		const bool bString = Field.Value.IsValid() && Field.Value->Type == EJson::String;
		const FString Value = bString ? Field.Value->AsString() : FString();
		const bool bTail = bString && Key == TEXT("assetName");
		const bool bRepeat = bString && (bTail || Value.Len() >= 8) && Declared.ContainsByPredicate([&](const FString& Text)
		{
			return Text.Equals(Value, ESearchCase::CaseSensitive) || (bTail && Text.EndsWith(TEXT("/") + Value, ESearchCase::CaseSensitive));
		});
		if (!bRepeat) Kept->SetField(Key, Field.Value);
	}
	TSharedPtr<FJsonObject> Out = Copy(Data);
	if (Kept->Values.Num() > 0) Out->SetObjectField(TEXT("details"), Kept);
	else Out->RemoveField(TEXT("details"));
	return Out;
}

TArray<FString> StringItems(const FJsonArray* Items)
{
	TArray<FString> Out;
	if (!Items) return Out;
	for (const TSharedPtr<FJsonValue>& Item : *Items)
	{
		if (Item.IsValid() && Item->Type == EJson::String) Out.Add(Item->AsString());
	}
	return Out;
}

// The receipt's handles name what the call was about (an asset's path, an actor's ref): one the changes or the data shown
// already hold goes, one found nowhere else stays.
void DropNamedHandles(const TSharedPtr<FJsonObject>& Outcome, const TSharedPtr<FJsonObject>& Data, TArray<FString> Named)
{
	const FJsonArray* Handles = ArrayField(Outcome, TEXT("handles"));
	if (!Handles) return;
	for (const TSharedPtr<FJsonObject>& In : {Data, McpHandlerUtils::GetObjectFieldOrNull(Data, TEXT("details"))})
	{
		if (!In) continue;
		for (const auto& Field : In->Values)
		{
			if (Field.Value.IsValid() && Field.Value->Type == EJson::String) Named.Add(Field.Value->AsString());
		}
	}
	const FJsonArray Kept = Handles->FilterByPredicate([&Named](const TSharedPtr<FJsonValue>& Handle)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		FString Text;
		return !(Handle.IsValid() && Handle->TryGetObject(Object) &&
			((*Object)->TryGetStringField(TEXT("path"), Text) || (*Object)->TryGetStringField(TEXT("ref"), Text)) &&
			Named.ContainsByPredicate([&Text](const FString& Each) { return Each.Equals(Text, ESearchCase::CaseSensitive); }));
	});
	if (Kept.Num() > 0) Outcome->SetArrayField(TEXT("handles"), Kept);
	else Outcome->RemoveField(TEXT("handles"));
}

TSharedPtr<FJsonObject> ReceiptOutcome(const TSharedPtr<FJsonObject>& Receipt, const TSharedPtr<FJsonObject>& Reply)
{
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	for (const TCHAR* Field : ReceiptOutcomeLists)
	{
		const FJsonArray* List = ArrayField(Receipt, Field);
		if (List && List->Num() > 0) Out->SetArrayField(Field, *List);
	}
	if (const TSharedPtr<FJsonObject> Task = McpHandlerUtils::GetObjectFieldOrNull(Receipt, TEXT("task"))) Out->SetObjectField(TEXT("task"), Task);
	// The Play test the call's expectations became, or why none was kept (McpContracts).
	if (const TSharedPtr<FJsonObject> PlayTest = McpHandlerUtils::GetObjectFieldOrNull(Receipt, TEXT("playTest"))) Out->SetObjectField(TEXT("playTest"), PlayTest);
	// Whether a write took (Request/McpExecuteVerify.h): the verdict, and what differed when it did not.
	bool bVerified = false;
	if (Receipt->TryGetBoolField(TEXT("verified"), bVerified)) Out->SetBoolField(TEXT("verified"), bVerified);
	FString Behaviour;
	if (Receipt->TryGetStringField(TEXT("behaviour"), Behaviour)) Out->SetStringField(TEXT("behaviour"), Behaviour);
	if (const FJsonArray* Mismatches = ArrayField(Receipt, TEXT("mismatches"))) Out->SetArrayField(TEXT("mismatches"), *Mismatches);
	// Over the bridge the receipt's error repeats typedError; it is kept only for what it alone says.
	if (const TSharedPtr<FJsonObject> Error = McpHandlerUtils::GetObjectFieldOrNull(Receipt, TEXT("error")))
	{
		const TSharedPtr<FJsonObject> Typed = McpHandlerUtils::GetObjectFieldOrNull(Reply, TEXT("typedError"));
		TSharedPtr<FJsonObject> Kept = MakeShared<FJsonObject>();
		for (const auto& Field : Error->Values)
		{
			const FString Key = McpJsonKey(Field.Key);
			if (!SameField(Error, Key, Typed, Key) && !SameField(Error, Key, Reply, Key)) Kept->SetField(Key, Field.Value);
		}
		if (Kept->Values.Num() > 0) Out->SetObjectField(TEXT("error"), Kept);
	}
	return Out->Values.Num() > 0 ? Out : nullptr;
}

// The bridge frame's own fields.
const TCHAR* const DetailBookkeeping[] = {TEXT("type"), TEXT("requestId"), TEXT("liveRevisions")};

// What Unreal reported beside a refusal (typedError.unrealDetail here, the reply's result over stdio), less what
// the reply already says: its message, its code, an empty data, the frame's own fields. Partial results stay.
TSharedPtr<FJsonObject> CompactDetail(const TSharedPtr<FJsonObject>& Detail, const TSharedPtr<FJsonObject>& Reply)
{
	TSharedPtr<FJsonObject> Out = Copy(Detail);
	for (const TCHAR* Field : DetailBookkeeping) Out->RemoveField(Field);
	// A handler that said success while the gateway refused its output keeps saying so.
	if (SameField(Out, TEXT("success"), Reply, TEXT("success"))) Out->RemoveField(TEXT("success"));
	if (SameField(Out, TEXT("message"), Reply, TEXT("message"))) Out->RemoveField(TEXT("message"));
	if (SameField(Out, TEXT("error"), Reply, TEXT("message")) || SameField(Out, TEXT("error"), Reply, TEXT("errorCode")))
	{
		Out->RemoveField(TEXT("error"));
	}
	// The handler's own details (the unsaved packages, the offending parameter) sit in this object too: only the
	// repeats go.
	if (const TSharedPtr<FJsonObject> Error = McpHandlerUtils::GetObjectFieldOrNull(Out, TEXT("error")))
	{
		const TSharedPtr<FJsonObject> Kept = Copy(Error);
		if (SameField(Kept, TEXT("message"), Reply, TEXT("message"))) Kept->RemoveField(TEXT("message"));
		if (SameField(Kept, TEXT("code"), Reply, TEXT("errorCode"))) Kept->RemoveField(TEXT("code"));
		if (Kept->Values.Num() > 0) Out->SetObjectField(TEXT("error"), Kept);
		else Out->RemoveField(TEXT("error"));
	}
	const TSharedPtr<FJsonObject> Data = McpHandlerUtils::GetObjectFieldOrNull(Out, TEXT("data"));
	if (Data && Data->Values.Num() == 0) Out->RemoveField(TEXT("data"));
	if (const TSharedPtr<FJsonObject> Inner = McpHandlerUtils::GetObjectFieldOrNull(Out, TEXT("result")))
	{
		const TSharedPtr<FJsonObject> Kept = CompactDetail(Inner, Reply);
		if (Kept) Out->SetObjectField(TEXT("result"), Kept);
		else Out->RemoveField(TEXT("result"));
	}
	return Out->Values.Num() > 0 ? Out : nullptr;
}

TSharedPtr<FJsonObject> CompactTypedError(const TSharedPtr<FJsonObject>& Typed, const TSharedPtr<FJsonObject>& Reply)
{
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	for (const auto& Field : Typed->Values)
	{
		const FString Key = McpJsonKey(Field.Key);
		if (!SameField(Typed, Key, Reply, Key)) Out->SetField(Key, Field.Value);
	}
	if (SameField(Out, TEXT("handlerCode"), Reply, TEXT("errorCode"))) Out->RemoveField(TEXT("handlerCode"));
	const TSharedPtr<FJsonObject> Unreal = McpHandlerUtils::GetObjectFieldOrNull(Out, TEXT("unrealDetail"));
	if (!Unreal) return Out;
	const TSharedPtr<FJsonObject> Detail = CompactDetail(Unreal, Reply);
	if (Detail) Out->SetObjectField(TEXT("unrealDetail"), Detail);
	else Out->RemoveField(TEXT("unrealDetail"));
	return Out;
}

TSharedPtr<FJsonObject> CompactExecute(const TSharedPtr<FJsonObject>& Reply)
{
	TSharedPtr<FJsonObject> Out = Copy(Reply);
	for (const TCHAR* Field : LogOnlyExecuteFields) Out->RemoveField(Field);
	const TSharedPtr<FJsonObject> Migrated = McpHandlerUtils::GetObjectFieldOrNull(Reply, TEXT("migratedFrom"));
	const bool bTranslated = Reply->HasField(TEXT("resolvedFromAlias")) || (Migrated &&
		!(SameField(Migrated, TEXT("tool"), Reply, TEXT("tool")) && SameField(Migrated, TEXT("action"), Reply, TEXT("action"))));
	for (const TCHAR* Field : ResolvedIdentityFields)
	{
		if (bTranslated && Reply->HasField(Field)) Out->SetField(Field, Reply->TryGetField(Field));
	}
	Out->RemoveField(TEXT("migratedFrom"));
	Out->RemoveField(TEXT("resolvedFromAlias"));
	if (SameField(Out, TEXT("error"), Out, TEXT("message"))) Out->RemoveField(TEXT("error"));
	// A success's raw `result` only repeats `data`, its projection (stdio sends one; mirrored for parity).
	if (IsTrue(Out, TEXT("success")) && McpHandlerUtils::GetObjectFieldOrNull(Out, TEXT("data"))) Out->RemoveField(TEXT("result"));
	if (const TSharedPtr<FJsonObject> Detail = IsTrue(Out, TEXT("success")) ? nullptr : McpHandlerUtils::GetObjectFieldOrNull(Out, TEXT("result")))
	{
		const TSharedPtr<FJsonObject> Kept = CompactDetail(Detail, Out);
		if (Kept) Out->SetObjectField(TEXT("result"), Kept);
		else Out->RemoveField(TEXT("result"));
	}
	const TSharedPtr<FJsonObject> Receipt = McpHandlerUtils::GetObjectFieldOrNull(Reply, TEXT("receipt"));
	const TSharedPtr<FJsonObject> Outcome = Receipt ? ReceiptOutcome(Receipt, Reply) : nullptr;
	if (Outcome) Out->SetObjectField(TEXT("receipt"), Outcome);
	else Out->RemoveField(TEXT("receipt"));
	if (const TSharedPtr<FJsonObject> Typed = McpHandlerUtils::GetObjectFieldOrNull(Out, TEXT("typedError")))
	{
		Out->SetObjectField(TEXT("typedError"), CompactTypedError(Typed, Out));
	}
	const TArray<FString> Listed = StringItems(ArrayField(Outcome, TEXT("warnings")));
	const FJsonArray* TopWarnings = ArrayField(Out, TEXT("warnings"));
	if (TopWarnings && AllListed(*TopWarnings, Listed)) Out->RemoveField(TEXT("warnings"));
	if (const TSharedPtr<FJsonObject> Data = McpHandlerUtils::GetObjectFieldOrNull(Out, TEXT("data")))
	{
		const TArray<FString> Changes = StringItems(ArrayField(Outcome, TEXT("changes")));
		TSharedPtr<FJsonObject> Shown = WithoutListed(Data, TEXT("warnings"), Listed);
		for (const TCHAR* Field : ReceiptListedFields) Shown = WithoutListed(Shown, Field, Changes);
		Shown = WithoutRepeatedValues(Shown, Changes);
		if (SameField(Shown, TEXT("success"), Out, TEXT("success"))) Shown->RemoveField(TEXT("success"));
		if (SameField(Shown, TEXT("message"), Out, TEXT("message"))) Shown->RemoveField(TEXT("message"));
		Out->SetObjectField(TEXT("data"), Shown);
		if (Outcome) DropNamedHandles(Outcome, Shown, Changes);
		if (Outcome && Outcome->Values.Num() == 0) Out->RemoveField(TEXT("receipt"));
	}
	return Out;
}
}

TSharedPtr<FJsonObject> McpJsonRpcReply::MakeCompactReply(const TSharedPtr<FJsonObject>& Reply)
{
	FString Operation;
	if (!Reply.IsValid() || !Reply->TryGetStringField(TEXT("operation"), Operation)) return Reply;
	const TSharedPtr<FJsonObject> Shown = Operation.Equals(TEXT("execute"), ESearchCase::CaseSensitive) ? McpJsonRpcReplyFields::CompactExecute(Reply)
		: Operation.Equals(TEXT("describe"), ESearchCase::CaseSensitive) ? McpJsonRpcReplyFields::CompactDescribe(Reply)
		: Operation.Equals(TEXT("search"), ESearchCase::CaseSensitive) ? McpJsonRpcReplyFields::CompactSearch(Reply) : nullptr;
	if (!Shown) return Reply;
	Shown->RemoveField(TEXT("operation"));   // the request named it
	return Shown;
}
