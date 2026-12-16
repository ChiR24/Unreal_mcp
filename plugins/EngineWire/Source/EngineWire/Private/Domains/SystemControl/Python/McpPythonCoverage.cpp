// A Python script's editor calls against the capability catalog, and the capability gap log (see McpPythonCoverage.h).

#include "Domains/SystemControl/Python/McpPythonCoverage.h"

#include "Internationalization/Regex.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewaySearch.h"
#include "MCP/Gateway/McpNativeGatewaySearchMatch.h"
#include "MCP/Gateway/Search/McpSearchPlanners.h"
#include "MCP/Gateway/Search/McpSearchRerank.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"

namespace McpPythonCoverage
{
namespace
{
constexpr int32 MaxCalls = 64;
const TCHAR* const SelfId = TEXT("system_control.execute_python");

// A reflected name as Python spells it: an underscore before a capital that follows a lower-case letter, or that
// starts a word after a run of capitals (HTTPRequest is http_request), all lower case.
FString Pythonize(const FString& Name)
{
	FString Out;
	for (int32 Index = 0; Index < Name.Len(); ++Index)
	{
		const TCHAR Ch = Name[Index];
		if (FChar::IsUpper(Ch) && Index > 0)
		{
			const TCHAR Prev = Name[Index - 1];
			const bool bWordAfterCapitals = FChar::IsUpper(Prev) && Index + 1 < Name.Len() && FChar::IsLower(Name[Index + 1]);
			if (FChar::IsLower(Prev) || bWordAfterCapitals) Out.AppendChar(TEXT('_'));
		}
		Out.AppendChar(FChar::ToLower(Ch));
	}
	return Out;
}

void AddNames(TSet<FString>& Names, const FString& Meta)
{
	TArray<FString> Parts;
	Meta.ParseIntoArray(Parts, TEXT(";"));
	for (const FString& Part : Parts) Names.Add(Pythonize(Part.TrimStartAndEnd()));
}

// Every reflected function's Python names: its own, its ScriptName and the method names ScriptMethod gives it.
const TSet<FString>& ReflectedNames()
{
	static TSet<FString> Names;
	if (Names.Num() > 0) return Names;
	for (TObjectIterator<UFunction> It; It; ++It)
	{
		const UFunction* Function = *It;
		Names.Add(Pythonize(Function->GetName()));
#if WITH_EDITORONLY_DATA
		if (Function->HasMetaData(TEXT("ScriptName"))) AddNames(Names, Function->GetMetaData(TEXT("ScriptName")));
		if (Function->HasMetaData(TEXT("ScriptMethod"))) AddNames(Names, Function->GetMetaData(TEXT("ScriptMethod")));
#endif
	}
	return Names;
}
// Python's own methods (list.append, dict.items, str.join), whose names some reflected function also has, and the
// calls that only reach an object to work on (a subsystem, an asset loaded by path): neither is editor work.
bool IsPlumbing(const FString& Name)
{
	static const TSet<FString> Names = {
		TEXT("append"), TEXT("extend"), TEXT("insert"), TEXT("remove"), TEXT("pop"), TEXT("clear"), TEXT("index"),
		TEXT("count"), TEXT("sort"), TEXT("reverse"), TEXT("copy"), TEXT("keys"), TEXT("values"), TEXT("items"),
		TEXT("get"), TEXT("update"), TEXT("setdefault"), TEXT("join"), TEXT("split"), TEXT("strip"), TEXT("replace"),
		TEXT("format"), TEXT("startswith"), TEXT("endswith"), TEXT("lower"), TEXT("upper"), TEXT("find"), TEXT("add"),
		TEXT("discard"), TEXT("union"), TEXT("read"), TEXT("write"), TEXT("close"), TEXT("encode"), TEXT("decode"),
		TEXT("load_asset"), TEXT("load_object"), TEXT("load_class"), TEXT("find_object"), TEXT("find_asset"),
		TEXT("get_default_object"), TEXT("static_class"), TEXT("cast")};
	return Names.Contains(Name) || Name.EndsWith(TEXT("_subsystem"));
}
} // namespace

TArray<FString> EditorCalls(const FString& Code)
{
	const TSet<FString>& Reflected = ReflectedNames();
	TArray<FString> Calls;
	FRegexMatcher Matcher(FRegexPattern(TEXT("\\.\\s*([A-Za-z_][A-Za-z0-9_]*)\\s*\\(")), Code);
	while (Matcher.FindNext() && Calls.Num() < MaxCalls)
	{
		const FString Name = Matcher.GetCaptureGroup(1);
		if (FChar::IsLower(Name[0]) && Reflected.Contains(Name) && !IsPlumbing(Name)) Calls.AddUnique(Name);
	}
	return Calls;
}

FString CallQuery(const FString& Call)
{
	TArray<FString> Parts;
	Call.ParseIntoArray(Parts, TEXT("_"));
	TArray<FString> Words;
	for (FString Part : Parts)
	{
		if (Part == TEXT("k2")) continue;  // K2_SetActorLocation: Blueprint's own prefix
		// scale3d, location2d: the dimension is no word a request uses.
		while (Part.Len() > 1 && (FChar::IsDigit(Part[Part.Len() - 1]) || (Part.EndsWith(TEXT("d")) && Part.Len() > 2 && FChar::IsDigit(Part[Part.Len() - 2]))))
		{
			Part.LeftChopInline(1);
		}
		if (!Part.IsEmpty() && !FChar::IsDigit(Part[0])) Words.Add(Part);
	}
	return FString::Join(Words, TEXT(" "));
}

void Cover(const TArray<FString>& Calls, TArray<TSharedPtr<FJsonValue>>& Covered, TArray<FString>& Uncovered)
{
	const FMcpCapabilityStore& Store = FMcpCapabilityStore::Get();
	if (!Store.IsReady())
	{
		Uncovered.Append(Calls);
		return;
	}
	const TArray<FMcpCapabilityRecord>& Records = Store.GetRecords();
	for (const FString& Call : Calls)
	{
		const FString Query = CallQuery(Call);
		TArray<FString> AllWords;
		McpSearchWords(Query, AllWords);
		TArray<FString> ContentWords;
		McpSearchContentWords(AllWords, ContentWords);
		TArray<FMcpRerankCandidate> Candidates;
		for (int32 Index = 0; Index < Records.Num(); ++Index)
		{
			if (Records[Index].Id != SelfId) Candidates.AddDefaulted_GetRef().Record = Index;
		}
		const auto ByScore = [](const FMcpRerankCandidate& L, const FMcpRerankCandidate& R) { return L.Score > R.Score; };
		// A call's name is a short, literal request, and the lexical ranking is the one McpSearchConfidentRatioPercent
		// is calibrated on: the hybrid's fused probabilities sit close together for a short request (a Sequencer
		// spawnable "from class" scored half of control_actor spawn for spawn_actor_from_class), so its 30% was no
		// measured bound there. A call is covered when the lexical first record is clear by that bound and the hybrid
		// ranking, when the encoder is warm, puts the same record first. That is the hybrid ranking before the
		// cross-encoder's read: a call's name names its action, and on the plain probes (short requests that name one)
		// that read moved a first record the lexical ranking held clear below another 14 times, wrongly in 13 (it puts
		// the Sequencer spawnable above control_actor spawn for spawn_actor_from_class).
		TArray<FMcpRerankCandidate> Hybrid = Candidates;
		bool bHybrid = false;
		if (!ContentWords.IsEmpty())
		{
			McpSearchRankCandidates(Store, Query, AllWords, ContentWords, Candidates, EMcpSearchRanking::Lexical);
			bHybrid = McpSearchRankCandidates(Store, Query, AllWords, ContentWords, Hybrid, EMcpSearchRanking::Hybrid);
		}
		Candidates.Sort(ByScore);
		Hybrid.Sort(ByScore);
		const bool bClear = ContentWords.Num() > 0 && Candidates.Num() > 0 && Candidates[0].Score > 0 &&
			(Candidates.Num() == 1 || Candidates[1].Score * 100 <= Candidates[0].Score * McpSearchConfidentRatioPercent) &&
			(!bHybrid || (Hybrid.Num() > 0 && Hybrid[0].Record == Candidates[0].Record));
		if (!bClear)
		{
			Uncovered.Add(Call);
			continue;
		}
		const FMcpCapabilityRecord& Record = Records[Candidates[0].Record];
		TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("call"), Call);
		Row->SetStringField(TEXT("capability"), Record.Id);
		Row->SetStringField(TEXT("does"), McpSearchPlanners::Does(Record));
		Covered.Add(MakeShared<FJsonValueObject>(Row));
	}
}
} // namespace McpPythonCoverage
