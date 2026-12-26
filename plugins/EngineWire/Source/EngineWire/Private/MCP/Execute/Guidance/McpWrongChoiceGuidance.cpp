#include "MCP/Execute/Guidance/McpWrongChoiceGuidance.h"

#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewayGuidance.h"
#include "MCP/Gateway/Search/McpSearchSupport.h"

TSharedPtr<FJsonObject> McpWrongChoiceNextCall(const FMcpCapabilityRecord& Record, const FString& ParentTool, const FString& Action,
	const TSharedPtr<FJsonObject>& Sent, FString& OutHint)
{
	FString Word;
	if (Record.DispatchBySelector.IsEmpty() || !Sent.IsValid() || !Sent->TryGetStringField(Record.DispatchBySelector, Word) || Word.IsEmpty())
	{
		return nullptr;
	}
	for (const TPair<FString, FString>& Choice : Record.DispatchByActions)
	{
		if (Choice.Key.Contains(Word) || Word.Contains(Choice.Key) || GatewayLevenshtein(Choice.Key.ToLower(), Word.ToLower()) <= 2)
		{
			return nullptr;
		}
	}
	// Only of a read: a next call that changes something is the caller's to make.
	if (const TArray<FString>* Answering = Record.DispatchByOutputsBy.Find(Word); Answering && Answering->Num() > 0 && Record.Effect == TEXT("read"))
	{
		const TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
		Params->Values = Sent->Values;
		Params->SetStringField(Record.DispatchBySelector, (*Answering)[0]);
		const TSharedPtr<FJsonObject> Options = MakeShared<FJsonObject>();
		Options->SetArrayField(TEXT("select"), McpHandlerUtils::ToJsonStringArray({Word}));
		const TSharedPtr<FJsonObject> Reading = GatewayBuildNextCall(TEXT("execute"), ParentTool, Action, FString());
		Reading->SetObjectField(TEXT("params"), Params);
		Reading->SetObjectField(TEXT("options"), Options);
		OutHint = FString::Printf(TEXT("'%s' is a field of what %s '%s' answers."), *Word, *Record.DispatchBySelector, *(*Answering)[0]);
		return Reading;
	}
	FString Verb, Noun;
	McpCapabilityPublicAction(Record).Split(TEXT("_"), &Verb, &Noun);
	const FString Query = (Noun + TEXT(" ") + Word).Replace(TEXT("_"), TEXT(" ")).TrimStart();
	FMcpUnknownActionGuide Guide;
	Guide.NextCall = GatewayBuildNextCall(TEXT("search"), FString(), FString(), FString());
	Guide.NextCall->SetStringField(TEXT("query"), Query);
	McpSearchSupport::SuggestBySearch(Guide);
	OutHint = Guide.Suggestions.Num() == 0 ? FString::Printf(TEXT("Another capability may do that: search '%s'."), *Query)
		: FString::Printf(TEXT("Another capability may do that: a search for '%s' finds %s."), *Query, *FString::Join(Guide.Suggestions, TEXT(", ")));
	return Guide.NextCall;
}
