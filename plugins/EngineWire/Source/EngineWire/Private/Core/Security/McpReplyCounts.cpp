#include "Core/Security/McpReplyJudge.h"

// The counts beside a list a reply lost entries of (McpReplyJudge::Recount): a count is judged by the list it sits
// beside, since a number names no content the judge can read.
namespace McpReplyJudge
{
namespace
{
constexpr int32 CountsSeveral = -2;

// The cut list a numeric field counts by its key: <list>Count or <one>Count, and count or totalCount beside one cut
// list (CountsSeveral beside more); INDEX_NONE for any other field.
int32 CountedList(const FString& Key, const TArray<FCut>& Cuts)
{
	for (int32 At = 0; At < Cuts.Num(); ++At)
	{
		const FString& List = Cuts[At].Key;
		const FString One = List.EndsWith(TEXT("ies")) ? List.LeftChop(3) + TEXT("y") : List.EndsWith(TEXT("s")) ? List.LeftChop(1) : List;
		if (Key == List + TEXT("Count") || Key == One + TEXT("Count"))
		{
			return At;
		}
	}
	if (Key != TEXT("count") && Key != TEXT("totalCount"))
	{
		return INDEX_NONE;
	}
	return Cuts.Num() == 1 ? 0 : CountsSeveral;
}
} // namespace

void Recount(const TSharedPtr<FJsonObject>& Object, const TArray<FCut>& Cuts)
{
	TArray<TPair<FString, int32>> Left;
	TArray<FString> Withheld;
	for (const auto& Field : Object->Values)
	{
		const FString Key(*Field.Key);
		const int32 At = Field.Value.IsValid() && Field.Value->Type == EJson::Number ? CountedList(Key, Cuts) : INDEX_NONE;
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
