// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Blueprint.h"

namespace McpGraphCodeTestKit
{
using namespace McpGraphCode;

// Code written into Graph as write_graph_from_code writes it: why it was refused, empty when it was not. OutTaken: the
// takenAs of each form's row, joined.
inline FString WriteInto(UBlueprint* Blueprint, UEdGraph* Graph, const FString& Code, TArray<FString>& OutTaken)
{
    TArray<FSExpr> Forms;
    FString Error;
    OutTaken.Reset();
    if (!ParseSExpr(Code, Forms, Error))
    {
        return Error;
    }
    Write::OperatorHeadsToForms(Forms);
    Write::FGraphPlan Plan;
    Plan.Graph = Graph;
    for (int32 At = 0; At < Forms.Num(); ++At)
    {
        Plan.Forms.Add(At);
    }
    const TSet<FString> Titles = Write::CodeTitles(Forms);
    TArray<FMenuEntry> Candidates = MenuCandidates(Titles);
    TMap<UEdGraphNode*, int32> Made;
    TArray<TSharedPtr<FJsonValue>> Rows;
    if (!Write::PlanGraph(Forms, Plan, Error) || !Write::BuildForms(Blueprint, Forms, Candidates, Titles, Plan, Made, Rows, Error))
    {
        return Error;
    }
    for (const TSharedPtr<FJsonValue>& Row : Rows)
    {
        TArray<FString> Taken;
        Row->AsObject()->TryGetStringArrayField(TEXT("takenAs"), Taken);
        OutTaken.Add(FString::Join(Taken, TEXT(", ")));
    }
    return FString();
}
} // namespace McpGraphCodeTestKit
#endif
