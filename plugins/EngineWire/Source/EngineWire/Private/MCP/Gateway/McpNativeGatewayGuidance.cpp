// McpNativeGatewayGuidance.cpp — see header.

#include "MCP/Gateway/McpNativeGatewayGuidance.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "MCP/Execute/Guidance/McpWrongChoiceGuidance.h"
#include "MCP/Gateway/Describe/McpNativeGatewayDescribeMember.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/Search/McpSearchWordCache.h"

namespace
{
int32 CommonPrefixLength(const FString& Left, const FString& Right)
{
	const int32 Limit = FMath::Min(Left.Len(), Right.Len());
	int32 Shared = 0;
	while (Shared < Limit && Left[Shared] == Right[Shared]) ++Shared;
	return Shared;
}

/** An action's words as a search reads them: a plural is its singular, and remove is delete. */
FString ReadAsSearched(const FString& Action)
{
	return FString::Join(McpSearchWordsOf(Action).Words, TEXT(" "));
}
}

int32 GatewayLevenshtein(const FString& A, const FString& B)
{
	const int32 M = A.Len();
	const int32 N = B.Len();
	if (M == 0) return N;
	if (N == 0) return M;
	TArray<int32> Prev;
	Prev.SetNumUninitialized(N + 1);
	for (int32 j = 0; j <= N; ++j) Prev[j] = j;
	TArray<int32> Curr;
	Curr.SetNumUninitialized(N + 1);
	for (int32 i = 1; i <= M; ++i)
	{
		Curr[0] = i;
		for (int32 j = 1; j <= N; ++j)
		{
			const int32 Cost = (A[i - 1] == B[j - 1]) ? 0 : 1;
			Curr[j] = FMath::Min3(Prev[j] + 1, Curr[j - 1] + 1, Prev[j - 1] + Cost);
		}
		Swap(Prev, Curr);
	}
	return Prev[N];
}

int32 GatewaySharedWords(const FString& A, const FString& B)
{
	TArray<FString> Of[2]; // variableType and variable_type alike
	FName::NameToDisplayString(A, false).ToLower().ParseIntoArrayWS(Of[0]);
	FName::NameToDisplayString(B, false).ToLower().ParseIntoArrayWS(Of[1]);
	return Of[0].FilterByPredicate([&Of](const FString& Word) { return Word.Len() > 2 && Of[1].Contains(Word); }).Num();
}

TArray<FString> GatewayClosestMatches(const FString& Target, const TArray<FString>& Candidates, int32 Limit)
{
	if (Limit <= 0) return {};
	const FString T = Target.TrimStartAndEnd().ToLower();
	if (T.IsEmpty()) return TArray<FString>(Candidates.GetData(), FMath::Min(Candidates.Num(), Limit));
	struct FScored { FString Name; int32 Shared; int32 Score; int32 Prefix; };
	TArray<FScored> Scored;
	Scored.Reserve(Candidates.Num());
	for (const FString& C : Candidates)
	{
		const FString Lower = C.ToLower();
		int32 Score = GatewayLevenshtein(Lower, T);
		if (Lower.Contains(T, ESearchCase::CaseSensitive) || T.Contains(Lower, ESearchCase::CaseSensitive)) Score -= 4;
		Scored.Add({ C, GatewaySharedWords(Target, C), Score, CommonPrefixLength(Lower, T) });
	}
	// A whole word in common goes before letters: type is variableType, where edit has fewer to change.
	// Edit distance alone ties candidates a caller would never confuse, and the
	// shared prefix a typo keeps is the better discriminator. The trailing
	// ordinal comparison makes the order total, so the result never depends on
	// TArray::Sort being an unstable introsort or on catalog order.
	Scored.Sort([](const FScored& L, const FScored& R)
	{
		if (L.Shared != R.Shared) return L.Shared > R.Shared;
		if (L.Score != R.Score) return L.Score < R.Score;
		if (L.Prefix != R.Prefix) return L.Prefix > R.Prefix;
		return L.Name.Compare(R.Name, ESearchCase::CaseSensitive) < 0;
	});
	TArray<FString> Out;
	for (int32 i = 0; i < Scored.Num() && i < Limit; ++i) Out.Add(Scored[i].Name);
	return Out;
}

TSharedPtr<FJsonObject> GatewayBuildNextCall(const FString& Operation, const FString& Tool, const FString& Action, const FString& Param)
{
	auto Next = MakeShared<FJsonObject>();
	Next->SetStringField(TEXT("operation"), Operation);
	if (!Tool.IsEmpty()) Next->SetStringField(TEXT("tool"), Tool);
	if (!Action.IsEmpty()) Next->SetStringField(TEXT("action"), Action);
	if (!Param.IsEmpty()) Next->SetStringField(TEXT("param"), Param);
	return Next;
}

FMcpUnknownActionGuide GatewayGuideUnknownAction(const FString& Tool, const FString& Action,
	const TArray<FString>& Actions, const TArray<FString>& OwningTools)
{
	FMcpUnknownActionGuide Guide;
	Guide.Suggestions = GatewayClosestMatches(Action, Actions, 3);
	TArray<FString> Others;
	for (const FString& Owner : OwningTools)
	{
		if (!Owner.Equals(Tool, ESearchCase::CaseSensitive)) Others.Add(Owner);
	}
	if (Others.Num() == 1)
	{
		Guide.Hint = FString::Printf(TEXT(" '%s' is a %s action."), *Action, *Others[0]);
		Guide.NextCall = GatewayBuildNextCall(TEXT("describe"), Others[0], Action, FString());
		return Guide;
	}
	const FString Trimmed = Action.TrimStartAndEnd();
	// Near in its verb alone it is another thing: add_instances was sent on to add_tag. Its words are searched for in the tool's own space.
	const FString Nearest = Guide.Suggestions.Num() > 0 ? ReadAsSearched(Guide.Suggestions[0]) : FString();
	if (!Trimmed.IsEmpty() && GatewayLevenshtein(Nearest, ReadAsSearched(Trimmed)) > 2)
	{
		Guide.Space = Tool;
		FString Query;
		for (int32 i = 0; i < Trimmed.Len(); ++i) Query.AppendChar(Trimmed[i] == TEXT('_') ? TEXT(' ') : Trimmed[i]);
		Guide.NextCall = GatewayBuildNextCall(TEXT("search"), FString(), FString(), FString());
		Guide.NextCall->SetStringField(TEXT("query"), Query);
		return Guide;
	}
	Guide.NextCall = GatewayBuildNextCall(TEXT("describe"), Tool,
		Guide.Suggestions.Num() > 0 ? Guide.Suggestions[0] : FString(), FString());
	return Guide;
}

FMcpUnknownActionGuide GatewayGuideUnknownCapability(const FString& Capability, const TArray<FString>& Ids)
{
	FMcpUnknownActionGuide Guide;
	const FString Id = Capability.TrimStartAndEnd();
	FString Action = Id;
	Id.Split(TEXT("."), nullptr, &Action, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	const auto ActionOf = [](const FString& Each) { FString Tail = Each; Each.Split(TEXT("."), nullptr, &Tail, ESearchCase::CaseSensitive, ESearchDir::FromEnd); return Tail.ToLower(); };
	// inspect.get_properties is inspect.get_property, not the action of that very name in another space.
	const auto Read = [&ActionOf](const FString& Each) { return ReadAsSearched(ActionOf(Each)); };
	const FString Wanted = Read(Id);
	for (const FString& Each : Ids)
	{
		if (Read(Each) == Wanted) Guide.Suggestions.Add(Each);
	}
	// The nearest spelling first among them (blueprint.create beats material.create for blueprints.create), three at most.
	Guide.Suggestions = Guide.Suggestions.Num() > 0 ? GatewayClosestMatches(Id, Guide.Suggestions, 3) : GatewayClosestMatches(Id, Ids, 3);
	// A verb alone acts on what its own space holds: asset.save was answered with manage_level.save, and the next call saved the
	// level. With what it was to act on it is searched for: save asset.
	const FString Space = Guide.Space = Id.LeftChop(Action.Len() + 1);
	FString Noun = Space;
	const bool bOfThings = Noun.RemoveFromStart(TEXT("manage_")) || (Space != TEXT("control_editor") && Space != TEXT("system_control") && Space != TEXT("inspect"));
	const bool bOther = bOfThings && !Action.Contains(TEXT("_")) && Ids.ContainsByPredicate([&Space](const FString& Each) { return Each.StartsWith(Space + TEXT(".")); }) &&
		!Guide.Suggestions.ContainsByPredicate([&Space](const FString& Each) { return Each.StartsWith(Space + TEXT(".")); });
	Noun.RemoveFromStart(TEXT("control_"));
	if (!bOther && Guide.Suggestions.Num() > 0 && GatewayLevenshtein(Read(Guide.Suggestions[0]), Wanted) <= 2)
	{
		Guide.NextCall = GatewayBuildNextCall(TEXT("describe"), FString(), FString(), FString());
		Guide.NextCall->SetStringField(TEXT("capability"), Guide.Suggestions[0]);
		return Guide;
	}
	Guide.NextCall = GatewayBuildNextCall(TEXT("search"), FString(), FString(), FString());
	Guide.NextCall->SetStringField(TEXT("query"), (Action + (bOther ? TEXT(" ") + Noun : FString())).Replace(TEXT("_"), TEXT(" ")).Replace(TEXT("."), TEXT(" ")));
	return Guide;
}

TSharedPtr<FJsonObject> GatewayEnableToolNextCall(const FString& ParentTool)
{
	TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
	Params->SetArrayField(TEXT("tools"), McpHandlerUtils::ToJsonStringArray({ ParentTool }));
	TSharedPtr<FJsonObject> Next = GatewayBuildNextCall(TEXT("configure"), FString(), TEXT("enable_tools"), FString());
	Next->SetObjectField(TEXT("params"), Params);
	return Next;
}

TSharedPtr<FJsonObject> GatewayDisabledCapabilityGuidance(const FString& ParentTool)
{
	TSharedPtr<FJsonObject> Guidance = MakeShared<FJsonObject>();
	Guidance->SetStringField(TEXT("tool"), ParentTool);
	Guidance->SetObjectField(TEXT("nextCall"), GatewayEnableToolNextCall(ParentTool));
	return Guidance;
}

TSharedPtr<FJsonObject> GatewaySchemaGuidance(
	const FString& ParentTool, const FString& Action, const FString& Pointer)
{
	TSharedPtr<FJsonObject> Guidance = MakeShared<FJsonObject>();
	Guidance->SetStringField(TEXT("tool"), ParentTool);
	Guidance->SetStringField(TEXT("action"), Action);
	if (!Pointer.IsEmpty())
	{
		Guidance->SetStringField(TEXT("pointer"), Pointer);
	}
	Guidance->SetObjectField(TEXT("nextCall"),
		GatewayBuildNextCall(TEXT("describe"), ParentTool, Action, FString()));
	return Guidance;
}

namespace
{
// The parameters wrapped in a second params object: the same call with the keys it holds moved up one level, for the
// caller to send as it is (it is validated like any other when it comes back). None when a moved key would replace
// one already beside it, or when params is no object.
TSharedPtr<FJsonObject> UnwrappedCall(const FString& ParentTool, const FString& Action, const TSharedPtr<FJsonObject>& Sent)
{
	const TSharedPtr<FJsonObject>* Inner = nullptr;
	if (!Sent.IsValid() || !Sent->TryGetObjectField(TEXT("params"), Inner) || !Inner) return nullptr;
	TSharedPtr<FJsonObject> Moved = MakeShared<FJsonObject>();
	for (const auto& Field : Sent->Values)
	{
		const FString Name = McpJsonKey(Field.Key);
		if (!Name.Equals(TEXT("params"), ESearchCase::CaseSensitive)) Moved->SetField(Name, Field.Value);
	}
	for (const auto& Field : (*Inner)->Values)
	{
		const FString Name = McpJsonKey(Field.Key);
		if (Moved->HasField(Name)) return nullptr;
		Moved->SetField(Name, Field.Value);
	}
	TSharedPtr<FJsonObject> Next = GatewayBuildNextCall(TEXT("execute"), ParentTool, Action, FString());
	Next->SetObjectField(TEXT("params"), Moved);
	return Next;
}
}

TSharedPtr<FJsonObject> GatewayActionProperties(const FMcpCapabilityRecord& Record, const FString& Action)
{
	const FString Member = McpDescribedMember(Record, Action);
	const TSharedPtr<FJsonObject> Read = MakeShared<FJsonObject>();
	const TSharedPtr<FJsonObject>* Properties = nullptr;
	if (Record.InputSchema.IsValid() && Record.InputSchema->TryGetObjectField(TEXT("properties"), Properties) && Properties)
	{
		for (const auto& Field : (*Properties)->Values)
		{
			const FString Name = McpJsonKey(Field.Key);
			const TArray<FString>* const Readers = Member.IsEmpty() ? nullptr : Record.DispatchByDeclaredBy.Find(Name);
			if (!Readers || Readers->Contains(Member)) Read->SetField(Name, Field.Value);
		}
	}
	return Read;
}

TSharedPtr<FJsonObject> GatewaySchemaViolationGuidance(const FString& ParentTool, const FString& Action,
	const FString& Pointer, const FMcpCapabilityRecord& Record, const TSharedPtr<FJsonObject>& Sent)
{
	if (const TSharedPtr<FJsonObject> Unwrapped = Pointer == TEXT("/params") ? UnwrappedCall(ParentTool, Action, Sent) : nullptr)
	{
		TSharedPtr<FJsonObject> Guidance = GatewaySchemaGuidance(ParentTool, Action, Pointer);
		Guidance->SetObjectField(TEXT("nextCall"), Unwrapped);
		return Guidance;
	}
	TArray<FString> Declared;
	const TSharedPtr<FJsonObject> Read = GatewayActionProperties(Record, Action);
	for (const auto& Field : Read->Values)
	{
		const FString Name = McpJsonKey(Field.Key);
		if (!Name.Equals(TEXT("action"), ESearchCase::CaseSensitive) && !Name.Equals(TEXT("subAction"), ESearchCase::CaseSensitive)) Declared.Add(Name);
	}
	Declared.Sort([](const FString& L, const FString& R) { return L.Compare(R, ESearchCase::CaseSensitive) < 0; });
	// The offending field is the pointer's last segment: "/locaton" for an undeclared one, "/location/x" for a value.
	TArray<FString> Segments;
	Pointer.ParseIntoArray(Segments, TEXT("/"), /*InCullEmpty=*/true);
	// A wrong value of a parameter that is there: the refusal says what it takes, and the names of others are no help.
	const bool bValue = Segments.Num() > 0 && Sent.IsValid() && Sent->HasField(Segments[0]) && Declared.Contains(Segments[0]);
	const TArray<FString> Suggestions = bValue ? TArray<FString>{Segments[0]} : GatewayClosestMatches(Segments.Num() > 0 ? Segments.Last() : FString(), Declared, 3);
	TSharedPtr<FJsonObject> Guidance = GatewaySchemaGuidance(ParentTool, Action, Pointer);
	if (!bValue)
	{
		Guidance->SetArrayField(TEXT("suggestions"), McpHandlerUtils::ToJsonStringArray(Suggestions));
		Guidance->SetArrayField(TEXT("allowedParameters"), McpHandlerUtils::ToJsonStringArray(Declared));
	}
	Guidance->SetObjectField(TEXT("nextCall"), GatewayBuildNextCall(TEXT("describe"), ParentTool, Action,
		Suggestions.Num() > 0 ? Suggestions[0] : FString()));
	// Of the offending choice of a family more can be said than where its contract is; hint is the refusal's to put into words.
	FString Hint;
	if (const TSharedPtr<FJsonObject> Meant = Pointer == TEXT("/") + Record.DispatchBySelector ? McpWrongChoiceNextCall(Record, ParentTool, Action, Sent, Hint) : nullptr)
	{
		Guidance->SetObjectField(TEXT("nextCall"), Meant);
		Guidance->SetStringField(TEXT("hint"), Hint);
	}
	return Guidance;
}
