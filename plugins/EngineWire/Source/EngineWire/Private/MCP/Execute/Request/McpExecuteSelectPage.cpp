// A reply's size as the caller reads it under options.select / omit (see the header).

#include "MCP/Execute/Request/McpExecuteSelectPage.h"
#include "MCP/Execute/Request/McpExecuteSelect.h"
#include "MCP/Execute/McpNativeReceiptRedaction.h"

namespace McpExecuteSelect
{
bool Trims(const TSharedPtr<FJsonObject>& Options)
{
	return Options.IsValid() && (Options->HasField(TEXT("select")) || Options->HasField(TEXT("omit")));
}

TSharedPtr<FJsonObject> TrimOptions(const TSharedPtr<FJsonObject>& Options)
{
	if (!Trims(Options))
	{
		return nullptr;
	}
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	for (const TCHAR* Key : {TEXT("select"), TEXT("omit")})
	{
		if (const TSharedPtr<FJsonValue> Value = Options->TryGetField(Key))
		{
			Out->SetField(Key, Value);
		}
	}
	return Out;
}

int64 CharsAsRead(const TSharedPtr<FJsonObject>& Options, const TSharedPtr<FJsonObject>& Data)
{
	if (!Trims(Options) || !Data.IsValid())
	{
		return -1;
	}
	TArray<FString> Ignored; // the warnings come once, when the receipt applies select itself
	int64 Chars = 0;
	McpSerializedResultExceeds(Apply(Options, Data, Ignored), 0, &Chars);
	return Chars;
}

int64 CharsRead(const TSharedPtr<FJsonObject>& Options, const TSharedPtr<FJsonObject>& Data)
{
	int64 Whole = 0;
	McpSerializedResultExceeds(Data, 0, &Whole);
	if (!Trims(Options) || !Data.IsValid())
	{
		return Whole;
	}
	const TSharedPtr<FJsonObject> Folded = MakeShared<FJsonObject>();
	Folded->SetObjectField(TEXT("details"), Data);
	// {"details": } around the part is 12 characters, which are not the part's own. A path that names a field alone reads it in
	// either place, so the larger of the two is the part's size, not their sum.
	return FMath::Min(Whole, FMath::Max(CharsAsRead(Options, Data), CharsAsRead(Options, Folded) - 12));
}

int64 ListCharsRead(const TSharedPtr<FJsonObject>& Options, const FString& Field, const TArray<TSharedPtr<FJsonValue>>& Items)
{
	// The items inside their list, as a path names them; {"<field>":[ ]} around them is the field's length and 7 characters.
	// A caller sizing a row outside its list passes an empty field: the holder takes a placeholder key instead, since an
	// empty one serializes as no key at all and the writer asserts (the count is the same, the key's length coming off).
	const FString Key = Field.IsEmpty() ? TEXT("row") : Field;
	const TSharedPtr<FJsonObject> Holder = MakeShared<FJsonObject>();
	Holder->SetArrayField(Key, Items);
	return FMath::Max<int64>(0, CharsRead(Options, Holder) - Key.Len() - 7);
}

int64 ItemCharsRead(const TSharedPtr<FJsonObject>& Options, const FString& Field, const TSharedPtr<FJsonValue>& Item)
{
	return ListCharsRead(Options, Field, {Item});
}
} // namespace McpExecuteSelect
