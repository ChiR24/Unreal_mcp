// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Input/Audit/McpInputAudit.h"

#include "Foundation/Datalog/McpRuleSets.h"

namespace McpInputAudit
{
namespace
{
void Report(TArray<FIssue>& Out, const TCHAR* Kind, const FString& Key, TArray<int32> Actions, TArray<int32> Contexts, const FString& Detail)
{
    Actions.Sort();
    Contexts.Sort();
    const bool bKnown = Out.ContainsByPredicate([&](const FIssue& Issue)
    {
        return Issue.Kind == Kind && Issue.Key == Key && Issue.Actions == Actions && Issue.Contexts == Contexts;
    });
    if (!bKnown)
    {
        Out.Add({Kind, Key, MoveTemp(Actions), MoveTemp(Contexts), Detail});
    }
}

McpDatalog::FFactSet FactsOf(const FProblem& Problem)
{
    using McpDatalog::FValue;
    McpDatalog::FFactSet Facts;
    const auto N = [](int64 V) { return FValue::Number(V); };
    const auto S = [](const FString& V) { return FValue::Symbol(V); };
    for (int32 B = 0; B < Problem.Bindings.Num(); ++B)
    {
        const FBinding& Binding = Problem.Bindings[B];
        Facts.Add(TEXT("binding"), {N(B), N(Binding.Context), N(Binding.Action), S(Binding.Key), N(Binding.bGamepad), N(Binding.Chord),
                                    S(Binding.Triggers), S(Binding.MappableName)});
    }
    for (int32 Action = 0; Action < Problem.Consumes.Num(); ++Action)
    {
        if (Problem.Consumes[Action])
        {
            Facts.Add(TEXT("consumes"), {N(Action)});
        }
    }
    for (int32 Set = 0; Set < Problem.Sets.Num(); ++Set)
    {
        for (int32 J = 0; J < Problem.Sets[Set].Num(); ++J)
        {
            Facts.Add(TEXT("set_use"), {N(Set), N(J), N(Problem.Sets[Set][J].Context), N(Problem.Sets[Set][J].Priority)});
        }
    }
    return Facts;
}

// A finding the rules derived, with the place the audit lists it at.
struct FOccurrence
{
    TArray<int64> Order;
    FIssue Issue;
};

// The rows of Relation keyed by their first columns joined as text, with the rest of each row.
TMultiMap<FString, TArray<McpDatalog::FValue>> ByPrefix(const McpDatalog::FEngine& Rules, const TCHAR* Relation, int32 Columns)
{
    using McpDatalog::FValue;
    TMultiMap<FString, TArray<FValue>> Out;
    for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, Relation))
    {
        TArray<FString> Key;
        for (int32 Col = 0; Col < Columns; ++Col)
        {
            Key.Add(Row[Col].ToString());
        }
        Out.Add(FString::Join(Key, TEXT("|")), TArray<FValue>(Row.GetData() + Columns, Row.Num() - Columns));
    }
    return Out;
}

FString KeyOf(std::initializer_list<McpDatalog::FValue> Values)
{
    TArray<FString> Key;
    for (const McpDatalog::FValue& Value : Values)
    {
        Key.Add(Value.ToString());
    }
    return FString::Join(Key, TEXT("|"));
}

TArray<int32> Numbers(const TMultiMap<FString, TArray<McpDatalog::FValue>>& Map, const FString& Key, int32 Column = 0)
{
    TArray<int32> Out;
    for (auto It = Map.CreateConstKeyIterator(Key); It; ++It)
    {
        Out.AddUnique(int32(It.Value()[Column].Int));
    }
    return Out;
}

TArray<FOccurrence> Findings(const FProblem& Problem, const McpDatalog::FEngine& Rules)
{
    using McpDatalog::FValue;
    TArray<FOccurrence> Out;
    const auto Add = [&Out](TArray<int64> Order, const TCHAR* Kind, const FString& Key, TArray<int32> Actions, TArray<int32> Contexts, FString Detail)
    {
        Out.Add({MoveTemp(Order), {Kind, Key, MoveTemp(Actions), MoveTemp(Contexts), MoveTemp(Detail)}});
    };
    const TMultiMap<FString, TArray<FValue>> KeyIn = ByPrefix(Rules, TEXT("key_in"), 2);
    const TMultiMap<FString, TArray<FValue>> SigFirst = ByPrefix(Rules, TEXT("sig_first"), 3);
    const TMultiMap<FString, TArray<FValue>> SigActions = ByPrefix(Rules, TEXT("sig_actions"), 3);
    const TMultiMap<FString, TArray<FValue>> ActionsOn = ByPrefix(Rules, TEXT("actions_on"), 2);
    const TMultiMap<FString, TArray<FValue>> SetKey = ByPrefix(Rules, TEXT("set_key"), 2);
    const auto First = [](const TMultiMap<FString, TArray<FValue>>& Map, const FString& Key) { return Map.FindChecked(Key)[0].Int; };
    for (const TArray<FValue>& Row : Rules.Rows(TEXT("clash")))
    {
        const FString CK = KeyOf({Row[0], Row[1]});
        const FString& Key = Problem.Bindings[First(KeyIn, CK)].Key;
        Add({0, Row[0].Int, First(KeyIn, CK), First(SigFirst, KeyOf({Row[0], Row[1], Row[2]}))}, TEXT("clash"), Key,
            Numbers(SigActions, KeyOf({Row[0], Row[1], Row[2]})), {int32(Row[0].Int)},
            FString::Printf(TEXT("%s fires %d actions at once"), *Key, int32(Row[3].Int)));
    }
    for (const TArray<FValue>& Row : Rules.Rows(TEXT("split")))
    {
        const FString CK = KeyOf({Row[0], Row[1]});
        const FString& Key = Problem.Bindings[First(KeyIn, CK)].Key;
        Add({0, Row[0].Int, First(KeyIn, CK), 0}, TEXT("trigger_split"), Key, Numbers(ActionsOn, CK), {int32(Row[0].Int)},
            FString::Printf(TEXT("%s drives %d actions told apart only by their triggers"), *Key, int32(Row[2].Int)));
    }
    for (const bool bTie : {true, false})
    {
        for (const TArray<FValue>& Row : Rules.Rows(bTie ? TEXT("tie") : TEXT("shadowed")))
        {
            const TArray<FValue>& Set = SetKey.FindChecked(KeyOf({Row[0], Row[1]}));
            const FString& Key = Problem.Bindings[Set[0].Int].Key;
            const FBinding& Winner = Problem.Bindings[Row[2].Int];
            const FBinding& Other = Problem.Bindings[Row[3].Int];
            const int32 Top = int32(Set[1].Int);
            const TArray<int64> Order = {1, Row[0].Int, Set[0].Int, Row[2].Int, Row[3].Int};
            if (bTie)
            {
                Add(Order, TEXT("tie"), Key, {Winner.Action, Other.Action}, {Winner.Context, Other.Context},
                    FString::Printf(TEXT("%s is bound in two contexts at priority %d; which one wins is unspecified"), *Key, Top));
            }
            else
            {
                Add(Order, TEXT("shadowed"), Key, {Other.Action, Winner.Action}, {Other.Context, Winner.Context},
                    FString::Printf(TEXT("%s never reaches %s: %s (priority %d) consumes it first"), *Key, *Problem.Actions[Other.Action],
                                    *Problem.Actions[Winner.Action], Top));
            }
        }
    }
    for (const TArray<FValue>& Row : Rules.Rows(TEXT("broken_chord")))
    {
        const FBinding& Binding = Problem.Bindings[Row[0].Int];
        Add({2, Row[0].Int}, TEXT("broken_chord"), Binding.Key, {Binding.Action}, {Binding.Context},
            FString::Printf(TEXT("%s on %s waits for %s, which no context maps to a key"), *Problem.Actions[Binding.Action], *Binding.Key,
                            *Problem.Actions[Binding.Chord]));
    }
    const TMultiMap<FString, TArray<FValue>> Named = ByPrefix(Rules, TEXT("named"), 0);
    for (const TArray<FValue>& Row : Rules.Rows(TEXT("duplicate_name")))
    {
        TArray<int32> Actions, Contexts;
        for (const TPair<FString, TArray<FValue>>& Each : Named) // named(b, n, a, c) in binding order
        {
            if (Each.Value[1].Text.Equals(Row[0].Text, ESearchCase::CaseSensitive))
            {
                Actions.AddUnique(int32(Each.Value[2].Int));
                Contexts.AddUnique(int32(Each.Value[3].Int));
            }
        }
        Add({3, Row[1].Int}, TEXT("duplicate_name"), FString(), Actions, Contexts,
            FString::Printf(TEXT("player-mappable name %s is used by %d actions"), *Problem.Bindings[Row[1].Int].MappableName, Actions.Num()));
    }
    for (const TArray<FValue>& Row : Rules.Rows(TEXT("no_gamepad")))
    {
        Add({4, Row[0].Int}, TEXT("no_gamepad"), FString(), {int32(Row[0].Int)}, {},
            FString::Printf(TEXT("%s has keys but no gamepad button, while other actions have one"), *Problem.Actions[Row[0].Int]));
    }
    Out.Sort([](const FOccurrence& A, const FOccurrence& B)
    {
        for (int32 At = 0; At < FMath::Min(A.Order.Num(), B.Order.Num()); ++At)
        {
            if (A.Order[At] != B.Order[At])
            {
                return A.Order[At] < B.Order[At];
            }
        }
        return A.Order.Num() < B.Order.Num();
    });
    return Out;
}
} // namespace

bool IsDefect(const FString& Kind)
{
    return Kind != TEXT("trigger_split") && Kind != TEXT("no_gamepad");
}

TArray<FIssue> Audit(const FProblem& Problem, FString* OutError)
{
    TArray<FIssue> Out;
    McpDatalog::FEngine Rules;
    FString Error;
    if (!McpRuleSets::Run(TEXT("input"), FactsOf(Problem), Rules, Error))
    {
        if (OutError)
        {
            *OutError = Error;
        }
        return Out;
    }
    // A finding is listed once, where it is first found.
    for (FOccurrence& Each : Findings(Problem, Rules))
    {
        Report(Out, *Each.Issue.Kind, Each.Issue.Key, MoveTemp(Each.Issue.Actions), MoveTemp(Each.Issue.Contexts), Each.Issue.Detail);
    }
    return Out;
}
} // namespace McpInputAudit
