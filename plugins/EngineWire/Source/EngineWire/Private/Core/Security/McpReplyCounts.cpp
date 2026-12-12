#include "Core/Security/McpReplyJudge.h"

// The counts beside a list a reply lost entries of (McpReplyJudge::Recount): a count is judged by the list it sits
// beside, since a number names no content the judge can read.
namespace McpReplyJudge
{
namespace
{
constexpr int32 CountsSeveral = -2;

// Whether Key counts the list named List: <list>Count or <one>Count. A plural in -es may lose the whole ending (matches,
// matchCount) or only its s (names, nameCount).
bool CountsList(const FString& Key, const FString& List)
{
	const FString One = List.EndsWith(TEXT("ies")) ? List.LeftChop(3) + TEXT("y") : List.EndsWith(TEXT("s")) ? List.LeftChop(1) : List;
	const FString Short = List.EndsWith(TEXT("es")) ? List.LeftChop(2) : One;
	return Key == List + TEXT("Count") || Key == One + TEXT("Count") || Key == Short + TEXT("Count");
}

// The cut list a numeric field counts by its key: <list>Count or <one>Count named for that list alone (CountsSeveral
// when another list beside it, cut or not, has a name it may count too: match and matches), and count, total or
// totalCount beside one cut list (CountsSeveral beside more, or beside another list as long as the count, which it may
// be counting); INDEX_NONE for any other field.
int32 CountedList(const FString& Key, double Value, const TArray<FCut>& Cuts, const FJsonObject& Object)
{
	const int32 Named = Cuts.IndexOfByPredicate([&Key](const FCut& Cut) { return CountsList(Key, Cut.Key); });
	if (Named != INDEX_NONE)
	{
		for (const auto& Field : Object.Values)
		{
			const FString List(*Field.Key);
			if (List != Cuts[Named].Key && Field.Value.IsValid() && Field.Value->Type == EJson::Array && CountsList(Key, List))
			{
				return CountsSeveral;
			}
		}
		const int32 Later = Cuts.IndexOfByPredicate([&](const FCut& Cut) { return Cut.Key != Cuts[Named].Key && CountsList(Key, Cut.Key); });
		return Later == INDEX_NONE ? Named : CountsSeveral;
	}
	if (Key != TEXT("count") && Key != TEXT("total") && Key != TEXT("totalCount"))
	{
		return INDEX_NONE;
	}
	if (Cuts.Num() != 1)
	{
		return CountsSeveral;
	}
	for (const auto& Field : Object.Values)
	{
		if (FString(*Field.Key) != Cuts[0].Key && Field.Value.IsValid() && Field.Value->Type == EJson::Array &&
			Field.Value->AsArray().Num() == Value)
		{
			return CountsSeveral;
		}
	}
	return 0;
}
} // namespace

void Recount(const TSharedPtr<FJsonObject>& Object, const TArray<FCut>& Cuts)
{
	TArray<TPair<FString, int32>> Left;
	TArray<FString> Withheld;
	for (const auto& Field : Object->Values)
	{
		const FString Key(*Field.Key);
		const int32 At = Field.Value.IsValid() && Field.Value->Type == EJson::Number
			? CountedList(Key, Field.Value->AsNumber(), Cuts, *Object) : INDEX_NONE;
		if (At >= 0 && Field.Value->AsNumber() == Cuts[At].Was)
		{
			Left.Emplace(Key, Cuts[At].Now);
		}
		else if (At != INDEX_NONE)
		{
			Withheld.Add(Key);
		}
	}
	for (const TPair<FString, int32>& Each : Left)
	{
		Object->SetNumberField(Each.Key, Each.Value);
	}
	for (const FString& Key : Withheld)
	{
		Object->RemoveField(Key);
	}
}
} // namespace McpReplyJudge
