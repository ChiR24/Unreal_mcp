#include "MCP/Gateway/Search/McpSearchSupport.h"

#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "MCP/Execute/McpNativeGatewayCanonicalRecords.h"
#include "MCP/Gateway/McpNativeGatewayCanonicalJson.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewayGuidance.h"
#include "MCP/Gateway/McpNativeGatewaySearch.h"

namespace McpSearchSupport
{
bool HasExactly(const TArray<FString>& Values, const FString& Value)
{
	return Values.ContainsByPredicate([&Value](const FString& Entry) { return Entry.Equals(Value, ESearchCase::CaseSensitive); });
}

TSharedPtr<FJsonObject> GuidedFilterError(const FString& ErrorCode, const FString& Message, const TCHAR* Dimension,
	const FString& Target, const TArray<FString>& Candidates, const FString& Domain)
{
	TSharedPtr<FJsonObject> Error = GatewayError(TEXT("search"), ErrorCode, Message);
	const TArray<FString> Suggestions = GatewayClosestMatches(Target, Candidates, 3);
	Error->SetArrayField(TEXT("suggestions"), McpHandlerUtils::ToJsonStringArray(Suggestions));
	TSharedPtr<FJsonObject> Next = GatewayBuildNextCall(TEXT("search"), FString(), FString(), FString());
	if (!Domain.IsEmpty()) Next->SetStringField(TEXT("domain"), Domain);
	if (Suggestions.Num() > 0) Next->SetStringField(Dimension, Suggestions[0]);
	Error->SetObjectField(TEXT("nextCall"), Next);
	return Error;
}

bool RenderedLength(const TSharedPtr<FJsonObject>& View, int32& OutLength)
{
	FString Rendered;
	if (!McpCanonicalJsonObject(View, Rendered, /*bAllowFractions=*/true)) return false;
	OutLength = Rendered.Len();
	return true;
}

void SuggestBySearch(FMcpUnknownActionGuide& Guide)
{
	FMcpDiscoveryQuery Input;
	if (!Guide.NextCall.IsValid() || !Guide.NextCall->TryGetStringField(TEXT("query"), Input.Query)) return;
	const auto Find = [&Input](int32 Limit)
	{
		TArray<FString> Ids;
		Input.Limit = Limit;
		const TSharedPtr<FJsonObject> Page = McpGatewaySearchCapabilities(Input, FMcpCapabilityStore::Get(), [](const FString&) { return true; });
		const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
		if (!Page.IsValid() || !Page->TryGetArrayField(TEXT("results"), Rows)) return Ids;
		for (const TSharedPtr<FJsonValue>& Row : *Rows) Ids.Add(Row->AsObject()->GetStringField(TEXT("capability")));
		return Ids;
	};
	TArray<FString> Found = Find(3);
	// inspect.trace is a line trace, whatever the profiler calls a trace: the best the name's own space has goes first.
	Input.Tool = FMcpCanonicalRecordIndex::Get().ResolveToolNamespace(Guide.Space);
	Input.bHasTool = !Input.Tool.IsEmpty();
	const TArray<FString> Own = Input.bHasTool ? Find(1) : TArray<FString>();
	if (Own.Num() > 0)
	{
		Found.Remove(Own[0]);
		Found.Insert(Own[0], 0);
		Found.SetNum(FMath::Min(3, Found.Num()));
	}
	Guide.Suggestions = Found.Num() > 0 ? Found : Guide.Suggestions;
}

// The offset a nextCursor names, "c:<offset>". At most 9 digits, so the
// offset stays an int32: the catalog holds a few hundred records.
bool DecodeCursor(const FString& Cursor, int32& OutOffset)
{
	const FString Digits = Cursor.StartsWith(TEXT("c:"), ESearchCase::CaseSensitive) ? Cursor.RightChop(2) : FString();
	if (Digits.IsEmpty() || Digits.Len() > 9) return false;
	for (const TCHAR Ch : Digits)
	{
		if (Ch < TEXT('0') || Ch > TEXT('9')) return false;
	}
	OutOffset = FCString::Atoi(*Digits);
	return true;
}
} // namespace McpSearchSupport
