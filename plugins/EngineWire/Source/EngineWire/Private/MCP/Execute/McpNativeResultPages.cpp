// McpNativeResultPages.cpp — a result too large for one reply, paged instead of refused. When one top-level array is
// what makes it too big, the items that fit go out with a page block, and the rest waits here briefly for the same
// principal, capability and params to read with options.pageCursor, without the handler running again. When the size
// is spread over several arrays, so that the others alone are too large for a reply, every array pages in turn, in
// the result's own order (a material's parameters, expressions and connections). Each page is the capability's own
// output with a slice of each paged array, so it still meets the declared output schema. A cursor names the kept
// result and the offset its page starts at, so reading it again (a retry, or an idempotent replay of the first call)
// returns the same page instead of the one after.

#include "MCP/Execute/McpNativeGatewayReceipt.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "MCP/Execute/McpNativeReceiptRedaction.h"
#include "MCP/Execute/Request/McpExecuteSelectPage.h"
#include "MCP/Execute/Results/McpResultPageTables.h"

#include "HAL/CriticalSection.h"
#include "HAL/PlatformTime.h"
#include "Misc/Guid.h"
#include "Misc/ScopeLock.h"

namespace
{
constexpr double McpPageTtlSeconds = 300.0;
constexpr int32 McpMaxKeptPages = 8;

struct FMcpKeptResult
{
	FMcpPageOwner Owner;
	TSharedPtr<FJsonObject> Rest;
	TArray<FString> Fields; // the arrays paged, in the result's order: the largest alone, or every one
	TArray<int32> Starts; // where each of them begins in Items
	TArray<TSharedPtr<FJsonValue>> Items; // their items, one array after another
	TArray<int64> Sizes; // each item's characters as the caller reads it: whole, or what the owner's select and omit keep
	TSet<int32> Issued; // the offsets this result's pages handed out
	double Expires = 0.0;
	int64 Budget = 0; // the first page's: a later page never takes more, so options.maxReplyChars holds to the end
};

FCriticalSection& McpPagesMutex()
{
	static FCriticalSection Mutex;
	return Mutex;
}

TMap<FString, FMcpKeptResult>& McpKeptPages()
{
	static TMap<FString, FMcpKeptResult> Kept;
	return Kept;
}

TArray<FString>& McpKeptOrder()
{
	static TArray<FString> Order;
	return Order;
}

int64 McpObjectChars(const TSharedPtr<FJsonObject>& Object)
{
	int64 Chars = 0;
	McpSerializedResultExceeds(Object, MAX_int32, &Chars);
	return Chars;
}

// The page block and its continuation call (the first call's own routing, params, select and omit, a cursor and the field name), kept
// out of the items' share of the budget. A fixed 2000 left no room at all under a small options.maxReplyChars. With
// several arrays paged, each also costs its name twice: an array a page has no items of goes out empty, and the lists
// block has a row for it, with the list's own handle.
int64 McpPageOverheadChars(const FMcpKeptResult& Entry)
{
	int64 Chars = 600 + (Entry.Owner.Call.IsValid() ? McpObjectChars(Entry.Owner.Call) : 0)
		+ (Entry.Owner.ReadAs.IsValid() ? McpObjectChars(Entry.Owner.ReadAs) : 0);
	for (int32 List = 0; Entry.Fields.Num() > 1 && List < Entry.Fields.Num(); ++List)
	{
		Chars += 2 * Entry.Fields[List].Len() + 130;
	}
	return Chars;
}

// Keeps Fields of Result (Rest is everything else); false when the rest alone, or one item alone, is too large for a reply.
// Sizes are what the caller reads (McpExecuteSelectPage.h): under select and omit a page holds as many rows as their
// kept fields fill, under options.maxReplyChars too, where a page of whole rows held one asset name at 1,200.
// The first page also names each list's columns (First), so an item has to fit beside them.
bool McpKeepArrays(const TSharedPtr<FJsonObject>& Result, const TArray<FString>& Fields, int64 Budget, const FMcpPageOwner& Owner,
                   FMcpKeptResult& Entry, McpResultPageTables::FFirstPage& First)
{
	Entry.Owner = Owner;
	Entry.Fields = Fields;
	Entry.Budget = Budget;
	Entry.Rest = MakeShared<FJsonObject>();
	Entry.Rest->Values = Result->Values;
	for (const FString& Field : Fields)
	{
		Entry.Starts.Add(Entry.Items.Num());
		Entry.Items.Append(Result->GetArrayField(Field));
		Entry.Rest->RemoveField(Field);
	}
	const int64 Room = Budget - McpExecuteSelect::CharsRead(Owner.ReadAs, Entry.Rest) - McpPageOverheadChars(Entry)
		- First.Name(Entry.Items, Entry.Starts, Budget);
	int64 Least = 0;
	for (int32 Index = 0, List = -1; Index < Entry.Items.Num(); ++Index)
	{
		while (List + 1 < Entry.Starts.Num() && Index >= Entry.Starts[List + 1])
		{
			++List;
			// A row none of whose fields are kept still reads {} where other rows of its list keep some: counted as
			// nothing, a page of a field few rows have came out at several times its ceiling.
			Least = Owner.ReadAs.IsValid() && McpExecuteSelect::ListCharsRead(Owner.ReadAs, Fields[List], Result->GetArrayField(Fields[List])) > 0 ? 2 : 0;
		}
		const int64 Chars = FMath::Max(Least, McpExecuteSelect::ItemCharsRead(Owner.ReadAs, Fields[List], Entry.Items[Index]));
		if (Chars + 1 > Room)
		{
			return false;
		}
		Entry.Sizes.Add(Chars);
	}
	return true;
}

// Caller holds McpPagesMutex. Takes at least one item (every item was checked to fit alone), so paging advances.
// Extra: what the page carries beyond a later one's share (the first page's columns and queryCall).
void McpSlicePage(FMcpKeptResult& Entry, const FString& Id, int32 Offset, int64 Budget, double Now, FMcpResultPage& Out, int64 Extra = 0)
{
	const int64 Room = Budget - McpExecuteSelect::CharsRead(Entry.Owner.ReadAs, Entry.Rest) - McpPageOverheadChars(Entry) - Extra;
	int64 Used = 0;
	int32 End = Offset;
	while (End < Entry.Items.Num() && (End == Offset || Used + Entry.Sizes[End] + 1 <= Room))
	{
		Used += Entry.Sizes[End] + 1;
		++End;
	}
	Out.Result = MakeShared<FJsonObject>();
	Out.Result->Values = Entry.Rest->Values;
	Out.Page = MakeShared<FJsonObject>();
	// field, offset, returned, total and handle name the first array this page has items of; with several arrays paged,
	// lists says where the page stands in each (an array it has no items of goes out empty).
	TArray<TSharedPtr<FJsonValue>> Lists;
	for (int32 List = 0; List < Entry.Fields.Num(); ++List)
	{
		const int32 Start = Entry.Starts[List];
		const int32 Stop = List + 1 < Entry.Starts.Num() ? Entry.Starts[List + 1] : Entry.Items.Num();
		const int32 From = FMath::Clamp(Offset, Start, Stop);
		const int32 To = FMath::Clamp(End, Start, Stop);
		Out.Result->SetArrayField(Entry.Fields[List], TArray<TSharedPtr<FJsonValue>>(Entry.Items.GetData() + From, To - From));
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("field"), Entry.Fields[List]);
		Row->SetNumberField(TEXT("offset"), From - Start);
		Row->SetNumberField(TEXT("returned"), To - From);
		Row->SetNumberField(TEXT("total"), Stop - Start);
		McpResultPageTables::NameHandle(*Row, Id, Entry.Fields.Num(), List);
		if (!Out.Page->HasField(TEXT("field")) && To > From)
		{
			Out.Page->Values.Append(Row->Values);
		}
		Lists.Add(MakeShared<FJsonValueObject>(Row));
	}
	if (Lists.Num() > 1)
	{
		Out.Page->SetArrayField(TEXT("lists"), Lists);
	}
	if (End < Entry.Items.Num())
	{
		// The same call with the cursor reads the next page; params are checked against the first call's.
		const FString Cursor = Id + TEXT(":") + FString::FromInt(End);
		Entry.Issued.Add(End);
		// With the first call's select and omit: sent as it stands, the continuation call read whole rows, on a page
		// sized for the few fields the first page kept of each (a list read by name came back 141 names, then 141 rows).
		TSharedPtr<FJsonObject> Options = MakeShared<FJsonObject>();
		if (Entry.Owner.ReadAs.IsValid()) Options->Values = Entry.Owner.ReadAs->Values;
		Options->SetStringField(TEXT("pageCursor"), Cursor);
		TSharedPtr<FJsonObject> NextCall = MakeShared<FJsonObject>();
		NextCall->SetStringField(TEXT("operation"), TEXT("execute"));
		if (Entry.Owner.Call.IsValid())
		{
			NextCall->Values.Append(Entry.Owner.Call->Values);
		}
		NextCall->SetObjectField(TEXT("options"), Options);
		Out.Page->SetStringField(TEXT("cursor"), Cursor);
		Out.Page->SetObjectField(TEXT("nextCall"), NextCall);
	}
	Entry.Expires = Now + McpPageTtlSeconds;
}
// An array the output schema holds to a length (a [width, height] pair, a tuple, a list of at least N) is no list of
// rows: a slice of it would break the contract every page has to meet, so it stays whole on every page. A slice of the
// largest list has one item at least; a list paged in turn can have none on a page.
bool McpArrayPageable(const TSharedPtr<FJsonObject>& OutputSchema, const FString& Field, bool bSliceMayBeEmpty)
{
	const TSharedPtr<FJsonObject>* Properties = nullptr;
	const TSharedPtr<FJsonObject>* Property = nullptr;
	if (!OutputSchema.IsValid() || !OutputSchema->TryGetObjectField(TEXT("properties"), Properties) || !Properties
		|| !(*Properties)->TryGetObjectField(Field, Property) || !Property)
	{
		return true;
	}
	const TArray<TSharedPtr<FJsonValue>>* Tuple = nullptr;
	double MinItems = 0.0;
	(*Property)->TryGetNumberField(TEXT("minItems"), MinItems);
	return !(*Property)->HasField(TEXT("prefixItems")) && !(*Property)->TryGetArrayField(TEXT("items"), Tuple)
		&& MinItems < (bSliceMayBeEmpty ? 1.0 : 2.0);
}
} // namespace

bool McpFirstResultPage(const TSharedPtr<FJsonObject>& Result, int64 Budget, const FMcpPageOwner& Owner, FMcpResultPage& Out,
                        bool bAcrossArrays, const TSharedPtr<FJsonObject>& OutputSchema)
{
	if (!Result.IsValid())
	{
		return false;
	}
	FString Largest;
	int64 LargestChars = -1;
	TArray<FString> Arrays;
	for (const auto& Pair : Result->Values)
	{
		const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
		if (!Pair.Value.IsValid() || !Pair.Value->TryGetArray(Array) || !Array || Array->Num() == 0)
		{
			continue;
		}
		const FString Key = McpJsonKey(Pair.Key);
		if (McpArrayPageable(OutputSchema, Key, true))
		{
			Arrays.Add(Key);
		}
		// The largest as the caller reads it: a longer list the select leaves out was taken, and the one it keeps not paged.
		const int64 Chars = Array->Num() < 2 || !McpArrayPageable(OutputSchema, Key, false) ? -1 : McpExecuteSelect::ListCharsRead(Owner.ReadAs, Key, *Array);
		if (Chars > LargestChars)
		{
			LargestChars = Chars;
			Largest = Key;
		}
	}
	// The largest array of two or more items pages alone. When the rest is still too large for a reply, every array
	// pages in turn (bAcrossArrays: where the result would otherwise be refused). Arrays held to a length stay whole.
	FMcpKeptResult Entry;
	McpResultPageTables::FFirstPage First;
	bool bKept = !Largest.IsEmpty() && McpKeepArrays(Result, {Largest}, Budget, Owner, Entry, First);
	if (!bKept && bAcrossArrays && Arrays.Num() > 1)
	{
		Entry = FMcpKeptResult();
		bKept = McpKeepArrays(Result, Arrays, Budget, Owner, Entry, First);
	}
	if (!bKept)
	{
		return false;
	}
	// The call that asks the kept rows a question goes beside nextCall: a model paged through 5000 actors by hand and
	// counted in its head while the handle sat unused, since nothing in the reply said what reads it.
	const FString Id = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens);
	First.OfferQuery(McpResultPageTables::Handle(Id, Entry.Fields.Num(), 0),
	                 Budget - McpExecuteSelect::CharsRead(Owner.ReadAs, Entry.Rest) - McpPageOverheadChars(Entry) - First.Chars, Entry.Sizes);
	// The tables hold whole rows inside a budget of their own: under select and omit Sizes say only what is read of them.
	TArray<int64> Whole;
	for (int32 Index = 0; Owner.ReadAs.IsValid() && Index < Entry.Items.Num(); ++Index) Whole.Add(McpExecuteSelect::ItemCharsRead(nullptr, FString(), Entry.Items[Index]));

	const double Now = FPlatformTime::Seconds();
	FScopeLock Lock(&McpPagesMutex());
	for (int32 Index = McpKeptOrder().Num() - 1; Index >= 0; --Index)
	{
		const FMcpKeptResult* Old = McpKeptPages().Find(McpKeptOrder()[Index]);
		if (!Old || Old->Expires <= Now)
		{
			McpKeptPages().Remove(McpKeptOrder()[Index]);
			McpKeptOrder().RemoveAt(Index);
		}
	}
	while (McpKeptOrder().Num() >= McpMaxKeptPages)
	{
		McpKeptPages().Remove(McpKeptOrder()[0]);
		McpKeptOrder().RemoveAt(0);
	}
	FMcpKeptResult& Stored = McpKeptPages().Add(Id, MoveTemp(Entry));
	McpKeptOrder().Add(Id);
	// Each paged list is also kept whole as a typed table under its handle: system_control query_result filters,
	// groups, aggregates or diffs it without the call running again. Kept before the page is cut, which names a handle
	// (and the first page the call that queries it) only for a table that is held.
	if (!McpResultPageTables::Keep(Id, Owner, Stored.Fields, Stored.Starts, Stored.Items, Whole.Num() > 0 ? Whole : Stored.Sizes)) First.QueryCall.Reset();
	McpSlicePage(Stored, Id, 0, Budget, Now, Out, First.Chars);
	First.Put(Out);
	// The image goes out once, with the first page: later pages have the flat budget, and an image kept in Rest left
	// them room for one item each while it was sent again with every page. The page copied Rest's values already.
	Stored.Rest->RemoveField(TEXT("imageBase64"));
	return true;
}

FString McpNextResultPage(const FString& Cursor, const FMcpPageOwner& Owner, int64 Budget, FMcpResultPage& Out)
{
	const double Now = FPlatformTime::Seconds();
	FScopeLock Lock(&McpPagesMutex());
	FString Id, OffsetText;
	Cursor.Split(TEXT(":"), &Id, &OffsetText, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	FMcpKeptResult* Entry = McpKeptPages().Find(Id);
	if (Entry && Entry->Expires <= Now)
	{
		McpKeptPages().Remove(Id);
		McpKeptOrder().Remove(Id);
		Entry = nullptr;
	}
	// Only an offset a page of this result issued: a whole number inside it, written as the cursor wrote it.
	const int32 Offset = FCString::Atoi(*OffsetText);
	if (!Entry || FString::FromInt(Offset) != OffsetText || Offset <= 0 || Offset >= Entry->Items.Num() || !Entry->Issued.Contains(Offset))
	{
		return TEXT("PAGE_CURSOR_EXPIRED");
	}
	if (!Entry->Owner.Principal.Equals(Owner.Principal, ESearchCase::CaseSensitive) ||
		!Entry->Owner.CapabilityId.Equals(Owner.CapabilityId, ESearchCase::CaseSensitive) ||
		!Entry->Owner.Fingerprint.Equals(Owner.Fingerprint, ESearchCase::CaseSensitive))
	{
		return TEXT("PAGE_CURSOR_MISMATCH");
	}
	McpSlicePage(*Entry, Id, Offset, FMath::Min(Budget, Entry->Budget), Now, Out);
	return FString();
}
