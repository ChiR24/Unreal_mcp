// Copyright (c) 2025 EngineWire Contributors
//
// manage_ai verify_quests (T017): the quests, inline or a Data Table's rows, read into McpQuestGraph and searched.

#include "Domains/AI/Quests/McpQuestHandler.h"

#include "Domains/AI/Quests/McpQuestGraph.h"
#include "EngineWireSubsystem.h"
#include "Foundation/Data/McpTableFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "HAL/PlatformTime.h"

namespace McpQuests
{
namespace
{
int32 FactOf(TArray<FString>& Facts, const FString& Name)
{
    const int32 Known = Facts.IndexOfByPredicate([&Name](const FString& Fact) { return Fact.Equals(Name, ESearchCase::IgnoreCase); });
    return Known != INDEX_NONE ? Known : Facts.Add(Name);
}

TArray<int32> FactsOf(TArray<FString>& Facts, const TArray<FString>& Names)
{
    TArray<int32> Out;
    for (const FString& Name : Names)
    {
        Out.AddUnique(FactOf(Facts, Name));
    }
    return Out;
}

bool Flag(const TSharedPtr<FJsonObject>& Item, const TCHAR* Field, bool bDefault)
{
    const TSharedPtr<FJsonValue> Value = McpTableFields::Get(Item, Field);
    bool bOut = bDefault;
    double Number = 0.0;
    if (Value.IsValid() && !Value->TryGetBool(bOut) && Value->TryGetNumber(Number))
    {
        bOut = Number != 0.0;
    }
    return bOut;
}

TArray<TSharedPtr<FJsonValue>> Names(const McpQuestGraph::FProblem& Problem, const TArray<int32>& Quests)
{
    TArray<TSharedPtr<FJsonValue>> Out;
    for (const int32 Quest : Quests)
    {
        Out.Add(MakeShared<FJsonValueString>(Problem.Quests[Quest].Name));
    }
    return Out;
}
} // namespace

bool Verify(const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FJsonObject>& OutResult, FString& OutMessage, FString& OutCode)
{
    const double Began = FPlatformTime::Seconds();
    TArray<TSharedPtr<FJsonObject>> Items;
    if (!McpTableFields::ItemsFrom(Payload, TEXT("quests"), Items, OutMessage, OutCode))
    {
        return false;
    }
    McpQuestGraph::FProblem Problem;
    for (const TSharedPtr<FJsonObject>& Item : Items)
    {
        McpQuestGraph::FQuest& Quest = Problem.Quests.AddDefaulted_GetRef();
        Quest.Name = McpTableFields::GetText(Item, TEXT("name"));
        Quest.Requires = FactsOf(Problem.Facts, McpTableFields::GetList(Item, TEXT("requires")));
        Quest.Forbids = FactsOf(Problem.Facts, McpTableFields::GetList(Item, TEXT("forbids")));
        Quest.Grants = FactsOf(Problem.Facts, McpTableFields::GetList(Item, TEXT("grants")));
        Quest.Revokes = FactsOf(Problem.Facts, McpTableFields::GetList(Item, TEXT("revokes")));
        Quest.bRequired = Flag(Item, TEXT("required"), true);
        Quest.bRepeatable = Flag(Item, TEXT("repeatable"), false);
        if (Quest.Name.IsEmpty())
        {
            OutMessage = FString::Printf(TEXT("Quest %d has no name."), Problem.Quests.Num() - 1);
            OutCode = TEXT("INVALID_ARGUMENT");
            return false;
        }
    }
    if (Problem.Quests.Num() == 0 || Problem.Quests.Num() > 200)
    {
        OutMessage = FString::Printf(TEXT("%d quests: give 1 to 200."), Problem.Quests.Num());
        OutCode = TEXT("INVALID_ARGUMENT");
        return false;
    }
    Problem.Start = FactsOf(Problem.Facts, McpHandlerUtils::GetStringArrayField(Payload, TEXT("startFacts")));
    double MaxStates = 1000000.0;
    Payload->TryGetNumberField(TEXT("maxStates"), MaxStates);
    Problem.MaxStates = int32(FMath::Clamp(MaxStates, 1000.0, 4000000.0));
    const McpQuestGraph::FResult Result = McpQuestGraph::Check(Problem);
    if (!Result.Error.IsEmpty())
    {
        OutMessage = Result.Error;
        OutCode = TEXT("INVALID_ARGUMENT");
        return false;
    }

    OutResult = MakeShared<FJsonObject>();
    TArray<TSharedPtr<FJsonValue>> Rows;
    TArray<FString> Unreachable;
    TArray<FString> Stranded;
    int32 Shortest = INDEX_NONE;
    for (int32 Index = 0; Index < Problem.Quests.Num(); ++Index)
    {
        const McpQuestGraph::FQuest& Quest = Problem.Quests[Index];
        const McpQuestGraph::FQuestResult& Out = Result.Quests[Index];
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("name"), Quest.Name);
        Row->SetBoolField(TEXT("required"), Quest.bRequired);
        Row->SetBoolField(TEXT("reachable"), Out.bReachable);
        if (Out.bReachable)
        {
            Row->SetArrayField(TEXT("play"), Names(Problem, Out.Witness));
        }
        else if (Quest.bRequired && Result.bExhausted)
        {
            Unreachable.Add(Quest.Name);
        }
        if (Out.bSoftLock)
        {
            Row->SetArrayField(TEXT("softLockPlay"), Names(Problem, Out.SoftLock));
            if (Quest.bRequired)
            {
                Stranded.Add(Quest.Name);
                Shortest = Shortest == INDEX_NONE || Out.SoftLock.Num() < Result.Quests[Shortest].SoftLock.Num() ? Index : Shortest;
            }
        }
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    const TCHAR* Verdict = !Result.bExhausted ? TEXT("inconclusive") : Unreachable.Num() + Stranded.Num() > 0 ? TEXT("issues") : TEXT("sound");
    OutResult->SetStringField(TEXT("verdict"), Verdict);
    OutResult->SetArrayField(TEXT("quests"), Rows);
    OutResult->SetArrayField(TEXT("unreachable"), McpHandlerUtils::ToJsonStringArray(Unreachable));
    OutResult->SetArrayField(TEXT("stranded"), McpHandlerUtils::ToJsonStringArray(Stranded));
    OutResult->SetNumberField(TEXT("facts"), Problem.Facts.Num());
    OutResult->SetNumberField(TEXT("states"), Result.States);
    OutResult->SetBoolField(TEXT("exhausted"), Result.bExhausted);
    OutResult->SetNumberField(TEXT("ms"), FMath::RoundToDouble((FPlatformTime::Seconds() - Began) * 1000.0));
    if (!Result.bExhausted)
    {
        OutMessage = FString::Printf(TEXT("Inconclusive: the search stopped at %d states before every order of play was tried."), Result.States);
    }
    else if (Unreachable.Num() > 0)
    {
        OutMessage = FString::Printf(TEXT("%d required quest(s) can never be finished: %s."), Unreachable.Num(), *FString::Join(Unreachable, TEXT(", ")));
    }
    else if (Shortest != INDEX_NONE)
    {
        TArray<FString> Play;
        for (const int32 Quest : Result.Quests[Shortest].SoftLock)
        {
            Play.Add(Problem.Quests[Quest].Name);
        }
        OutMessage = FString::Printf(TEXT("Soft-lock: after %s, %s can no longer be finished (%d required quest(s) can be stranded)."),
                                     *FString::Join(Play, TEXT(", ")), *Problem.Quests[Shortest].Name, Stranded.Num());
    }
    else
    {
        OutMessage = FString::Printf(TEXT("Every required quest can be finished in every order of play (%d states searched)."), Result.States);
    }
    return true;
}

bool HandleVerifyQuests(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                        TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    TSharedPtr<FJsonObject> Result;
    FString Message;
    FString Code;
    if (!Verify(Payload, Result, Message, Code))
    {
        Bridge->SendAutomationError(Socket, RequestId, Message, Code);
        return true;
    }
    Bridge->SendAutomationResponse(Socket, RequestId, true, Message, Result);
    return true;
}
} // namespace McpQuests
