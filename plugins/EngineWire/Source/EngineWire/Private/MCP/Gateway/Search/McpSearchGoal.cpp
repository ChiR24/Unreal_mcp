// search goal: the capabilities that do the whole task, beside those that match the query's few words (see the header).

#include "MCP/Gateway/Search/McpSearchGoal.h"

TSharedPtr<FJsonObject> McpSearchWithGoal(const TSharedPtr<FJsonObject>& Result, const FMcpDiscoveryQuery& Input,
	const FMcpCapabilityStore& Store, FMcpToolEnabledPredicate IsToolEnabled)
{
	bool bOk = false;
	const FString Goal = Input.Goal.Left(McpSearchMaxGoalChars).TrimStartAndEnd();
	if (Goal.IsEmpty() || !Result.IsValid() || !Result->TryGetBoolField(TEXT("success"), bOk) || !bOk || Input.Offset > 0 || Input.bHasCursor)
	{
		return Result;
	}
	// The rows a caller reads first on the query's own page are not listed twice.
	TSet<FString> Shown;
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	if (Result->TryGetArrayField(TEXT("results"), Rows) && Rows)
	{
		for (int32 Index = 0; Index < FMath::Min(Rows->Num(), McpSearchGoalRows); ++Index)
		{
			FString Id;
			if ((*Rows)[Index].IsValid() && (*Rows)[Index]->Type == EJson::Object && (*Rows)[Index]->AsObject()->TryGetStringField(TEXT("capability"), Id)) Shown.Add(Id);
		}
	}
	FMcpDiscoveryQuery ForGoal = Input;
	ForGoal.Query = Goal;
	ForGoal.Goal.Reset();
	ForGoal.Limit = McpSearchGoalRows + Shown.Num();
	ForGoal.bMayReadProject = false; // recipes come once, with the query
	ForGoal.Coercions.Reset();
	const TSharedPtr<FJsonObject> Ranked = McpGatewaySearchCapabilities(ForGoal, Store, IsToolEnabled);
	const TArray<TSharedPtr<FJsonValue>>* GoalRows = nullptr;
	if (!Ranked.IsValid() || !Ranked->TryGetArrayField(TEXT("results"), GoalRows) || !GoalRows)
	{
		return Result;
	}
	TArray<TSharedPtr<FJsonValue>> Listed;
	for (const TSharedPtr<FJsonValue>& Row : *GoalRows)
	{
		FString Id, Summary;
		if (!Row.IsValid() || Row->Type != EJson::Object || !Row->AsObject()->TryGetStringField(TEXT("capability"), Id) || Shown.Contains(Id)) continue;
		const TSharedPtr<FJsonObject> Source = Row->AsObject();
		TSharedPtr<FJsonObject> Item = MakeShared<FJsonObject>();
		Item->SetStringField(TEXT("capability"), Id);
		if (Source->TryGetStringField(TEXT("summary"), Summary)) Item->SetStringField(TEXT("summary"), Summary);
		const TSharedPtr<FJsonObject>* Next = nullptr;
		if (Source->TryGetObjectField(TEXT("nextCall"), Next) && Next) Item->SetObjectField(TEXT("nextCall"), *Next);
		Listed.Add(MakeShared<FJsonValueObject>(Item));
		if (Listed.Num() >= McpSearchGoalRows) break;
	}
	if (Listed.Num() == 0) return Result;
	Result->SetStringField(TEXT("goal"), Goal);
	Result->SetArrayField(TEXT("forGoal"), Listed);
	return Result;
}
