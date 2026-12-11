// Copyright (c) 2025 EngineWire Contributors
//
// The user's brief pinned per room for the editor session (McpInteriorBrief.h): each call's brief joined with the one
// pinned before, so a later call is judged against it too. A call that brings no brief pins nothing.
#include "Domains/Environment/Interiors/McpInteriorBrief.h"

#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "UObject/Package.h"

namespace McpInterior
{
namespace
{
TMap<FString, TArray<FBriefRule>> Pins; // per level and room, for the editor session
} // namespace

bool PinBrief(UWorld* World, const FRoom& Room, const TSharedPtr<FJsonObject>& Payload, const TArray<FBriefRule>& Given, TArray<FBriefRule>& Out, FString& Why)
{
    const FString Floor = GetJsonStringField(Payload, TEXT("roomActor"), TEXT(""));
    const FString Key = (World ? World->GetOutermost()->GetName() : FString()) + TEXT("|") +
                        (Floor.IsEmpty() ? FString::Printf(TEXT("%.0f,%.0f,%.0f,%.0f"), Room.Min.X, Room.Min.Y, Room.Max.X, Room.Max.Y) : Floor);
    const bool bReset = GetJsonBoolField(Payload, TEXT("briefReset"), false);
    const TArray<FBriefRule>* Had = bReset ? nullptr : Pins.Find(Key);
    Out = Had ? *Had : TArray<FBriefRule>();
    for (const FBriefRule& Rule : Given)
    {
        if (!Out.ContainsByPredicate([&](const FBriefRule& Old) { return Old.Text == Rule.Text; })) Out.Add(Rule);
    }
    // mcp-cap: input brief (the call is refused and the pinned brief left as it was)
    if (Out.Num() > MaxBriefRules)
    {
        Why = FString::Printf(TEXT("The room's brief would hold %d rules, more than %d: send briefReset with the rules that still stand."), Out.Num(), MaxBriefRules);
        return false;
    }
    if (bReset) Pins.Remove(Key);
    if (Out.Num() > 0) Pins.Add(Key, Out);
    return true;
}
} // namespace McpInterior
