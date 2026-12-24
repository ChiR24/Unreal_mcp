#include "MCP/Execute/Guidance/McpRepeatedCallHint.h"

#include "Dom/JsonValue.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "HAL/PlatformTime.h"
#include "MCP/Execute/McpNativeGatewayCanonicalRecords.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "Misc/ScopeLock.h"

namespace McpRepeatedCallHint
{
namespace
{
constexpr int32 HintAt = 3;
/** Calls further apart than this are no run: the caller has long moved on. */
constexpr double RunSeconds = 900.0;
/** Runs kept, one a caller; past it the one idle longest goes. */
constexpr int32 MostCallers = 64;

struct FRun
{
	FString Call; // the capability and, for a family, its variant
	TSharedPtr<FJsonObject> Params;
	TArray<FString> Varied;
	int32 Count = 0;
	double At = 0.0;
};

FCriticalSection GMutex;
TMap<FString, FRun> GRuns;

FRun& RunOf(const FString& Caller)
{
	if (GRuns.Num() >= MostCallers && !GRuns.Contains(Caller))
	{
		const FString* Idle = nullptr;
		double Since = TNumericLimits<double>::Max();
		for (const TPair<FString, FRun>& Each : GRuns)
		{
			if (Each.Value.At < Since)
			{
				Since = Each.Value.At;
				Idle = &Each.Key;
			}
		}
		GRuns.Remove(FString(*Idle));
	}
	return GRuns.FindOrAdd(Caller);
}

TSharedPtr<FJsonObject> PropertiesOf(const FMcpCapabilityRecord& Record)
{
	return McpHandlerUtils::GetObjectFieldOrNull(Record.InputSchema, TEXT("properties"));
}

// The variant of a family Params runs: the value of its selector, else the selector's default.
FString Variant(const FMcpCapabilityRecord& Record, const TSharedPtr<FJsonObject>& Params)
{
	if (Record.DispatchBySelector.IsEmpty()) return FString();
	const FString Sent = GetJsonStringField(Params, Record.DispatchBySelector);
	const TSharedPtr<FJsonObject> Selector = McpHandlerUtils::GetObjectFieldOrNull(PropertiesOf(Record), Record.DispatchBySelector);
	return Sent.IsEmpty() && Selector.IsValid() ? GetJsonStringField(Selector, TEXT("default")) : Sent;
}

bool IsType(const TSharedPtr<FJsonObject>& Schema, const TCHAR* Type)
{
	FString Held;
	return Schema.IsValid() && Schema->TryGetStringField(TEXT("type"), Held) && Held.Equals(Type, ESearchCase::CaseSensitive);
}

// The names whose values differ between two calls, one sent by only one of them included.
void AddDifferences(const TSharedPtr<FJsonObject>& Before, const TSharedPtr<FJsonObject>& Now, TArray<FString>& Out)
{
	for (const auto& Field : Now->Values)
	{
		const FString Key = McpJsonKey(Field.Key);
		const TSharedPtr<FJsonValue> Old = Before->TryGetField(Key);
		if (!Old.IsValid() || !Field.Value.IsValid() || !FJsonValue::CompareEqual(*Old, *Field.Value)) Out.AddUnique(Key);
	}
	for (const auto& Field : Before->Values)
	{
		const FString Key = McpJsonKey(Field.Key);
		if (!Now->HasField(Key)) Out.AddUnique(Key);
	}
}

// Whether a list takes several of what a call names one of, which only its author can say: "Several actors in one call, in
// place of actorName". A list that merely has the name in its items means something else (the points of a spline have a
// location too, the watched actors of a motion read a name).
bool TakesSeveral(const TSharedPtr<FJsonObject>& List)
{
	const FString Says = GetJsonStringField(List, TEXT("description"));
	return Says.Contains(TEXT("one call")) || Says.Contains(TEXT("in place of"));
}

// Whether the calls that varied Varied can each become an item: the item has every one of those names, what it requires
// was sent, and one of the required names varied (one actor moved three times is no list of actors).
bool TakesEach(const TSharedPtr<FJsonObject>& Items, const TArray<FString>& Varied, const TSharedPtr<FJsonObject>& Params)
{
	const TSharedPtr<FJsonObject> Each = McpHandlerUtils::GetObjectFieldOrNull(Items, TEXT("properties"));
	const TArray<TSharedPtr<FJsonValue>>* Required = nullptr;
	if (!Each.IsValid() || !Items->TryGetArrayField(TEXT("required"), Required)) return false;
	return !Varied.ContainsByPredicate([&Each](const FString& Name) { return !Each->HasField(Name); }) &&
		!Required->ContainsByPredicate([&Params](const TSharedPtr<FJsonValue>& Name) { return !Params->HasField(Name->AsString()); }) &&
		Required->ContainsByPredicate([&Varied](const TSharedPtr<FJsonValue>& Name) { return Varied.Contains(Name->AsString()); });
}
} // namespace

FString FasterForm(const FMcpCapabilityRecord& Record, const TArray<FString>& Changed, const TSharedPtr<FJsonObject>& Params)
{
	const TSharedPtr<FJsonObject> Properties = PropertiesOf(Record);
	if (!Properties.IsValid() || !Params.IsValid()) return FString();
	const FString Member = Variant(Record, Params);
	const auto IsRead = [&Record, &Member](const FString& Name)
	{
		const TArray<FString>* ReadBy = Member.IsEmpty() ? nullptr : Record.DispatchByDeclaredBy.Find(Name);
		return !ReadBy || ReadBy->Contains(Member);
	};
	// A parameter the running variant does not read changed nothing, nor did how many rows an answer may list.
	const TArray<FString> Varied = Changed.FilterByPredicate([&IsRead](const FString& Name) { return IsRead(Name) && Name != TEXT("limit"); });
	if (Varied.Num() == 0) return FString();
	for (const auto& Field : Properties->Values)
	{
		const FString List = McpJsonKey(Field.Key);
		const TSharedPtr<FJsonObject> Schema = McpHandlerUtils::GetObjectFieldOrNull(Properties, List);
		const TSharedPtr<FJsonObject> Items = McpHandlerUtils::GetObjectFieldOrNull(Schema, TEXT("items"));
		if (!IsType(Schema, TEXT("array")) || !Items.IsValid() || Params->HasField(List) || !IsRead(List) || !TakesSeveral(Schema)) continue;
		if (TakesEach(Items, Varied, Params))
		{
			return FString::Printf(TEXT("%s takes a list of {%s}, so the rest can be one call"), *List, *FString::Join(Varied, TEXT(", ")));
		}
		if (Varied.Num() == 1 && List == Varied[0] + TEXT("s") && IsType(Items, TEXT("string")) &&
			IsType(McpHandlerUtils::GetObjectFieldOrNull(Properties, Varied[0]), TEXT("string")))
		{
			return FString::Printf(TEXT("%s takes a list, so the rest can be one call"), *List);
		}
	}
	return FString();
}

void Add(const FString& Caller, const FString& CapabilityId, const TSharedPtr<FJsonObject>& Params, bool bSuccess,
	const TSharedPtr<FJsonObject>& Receipt)
{
	const FMcpCapabilityRecord* Record = bSuccess ? FMcpCanonicalRecordIndex::Get().FindById(CapabilityId) : nullptr;
	if (!Record || !Receipt.IsValid() || !Params.IsValid()) return;
	const FString Call = CapabilityId + TEXT(" ") + Variant(*Record, Params);
	const double Now = FPlatformTime::Seconds();
	TArray<FString> Varied;
	{
		FScopeLock Lock(&GMutex);
		FRun& Run = RunOf(Caller);
		if (Run.Call != Call || !Run.Params.IsValid() || Now - Run.At > RunSeconds)
		{
			Run = FRun();
			Run.Call = Call;
			Run.Count = 1;
		}
		else
		{
			TArray<FString> Changed;
			AddDifferences(Run.Params, Params, Changed);
			for (const FString& Name : Changed) Run.Varied.AddUnique(Name);
			Run.Count += Changed.Num() > 0 ? 1 : 0;
			if (Changed.Num() > 0 && Run.Count == HintAt) Varied = Run.Varied;
		}
		Run.Params = Params;
		Run.At = Now;
	}
	const FString Form = Varied.Num() > 0 ? FasterForm(*Record, Varied, Params) : FString();
	if (!Form.IsEmpty())
	{
		Receipt->SetStringField(TEXT("hint"), FString::Printf(TEXT("%d calls in a row, each for one item: %s."), HintAt, *Form));
	}
}
} // namespace McpRepeatedCallHint
