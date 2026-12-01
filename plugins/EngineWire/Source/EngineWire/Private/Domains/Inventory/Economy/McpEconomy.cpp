// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Inventory/Economy/McpEconomy.h"

#include "Foundation/Datalog/McpRuleSets.h"
#include "Foundation/Solvers/Linear/McpSimplex.h"

namespace McpEconomy
{
namespace
{
constexpr double Eps = 1.0e-7;

// Net change of each item per run of each exchange: Net[item][exchange].
TArray<TArray<double>> NetChange(const FProblem& Problem, const TArray<int32>& Columns)
{
    TArray<TArray<double>> Net;
    Net.SetNum(Problem.Items.Num());
    for (TArray<double>& Row : Net)
    {
        Row.SetNumZeroed(Columns.Num());
    }
    for (int32 Col = 0; Col < Columns.Num(); ++Col)
    {
        const FExchange& Exchange = Problem.Exchanges[Columns[Col]];
        for (const FStack& In : Exchange.Inputs)
        {
            Net[In.Item][Col] -= In.Quantity;
        }
        for (const FStack& Out : Exchange.Outputs)
        {
            Net[Out.Item][Col] += Out.Quantity;
        }
    }
    return Net;
}

// Over the exchanges that take something and can run: a dead exchange takes an input play never holds, so a loop
// through it (two trades between items nothing gives) is never played.
void FindArbitrage(const FProblem& Problem, FResult& Result)
{
    TArray<int32> Columns;
    for (int32 Exchange = 0; Exchange < Problem.Exchanges.Num(); ++Exchange)
    {
        if (Problem.Exchanges[Exchange].Inputs.Num() > 0 && !Result.DeadExchanges.Contains(Exchange))
        {
            Columns.Add(Exchange);
        }
    }
    if (Columns.Num() == 0)
    {
        return;
    }
    const TArray<TArray<double>> Net = NetChange(Problem, Columns);
    McpSimplex::FProgram Program;
    Program.Objective.SetNumZeroed(Columns.Num());
    for (const TArray<double>& Row : Net)
    {
        TArray<double> Negated;
        for (int32 Col = 0; Col < Columns.Num(); ++Col)
        {
            Program.Objective[Col] += Row[Col];
            Negated.Add(-Row[Col]);
        }
        Program.Rows.Add(MoveTemp(Negated)); // every stock ends no lower: -net <= 0
        Program.Bounds.Add(0.0);
    }
    for (int32 Col = 0; Col < Columns.Num(); ++Col)
    {
        TArray<double> Cap;
        Cap.SetNumZeroed(Columns.Num());
        Cap[Col] = 1.0;
        Program.Rows.Add(MoveTemp(Cap)); // run counts in [0, 1]
        Program.Bounds.Add(1.0);
    }
    const McpSimplex::FSolution Solution = McpSimplex::Maximize(Program);
    if (Solution.Status != McpSimplex::EStatus::Optimal || Solution.Value <= Eps)
    {
        return;
    }
    double Least = TNumericLimits<double>::Max();
    for (const double X : Solution.X)
    {
        Least = X > Eps ? FMath::Min(Least, X) : Least;
    }
    Result.bArbitrage = true;
    for (int32 Col = 0; Col < Columns.Num(); ++Col)
    {
        if (Solution.X[Col] > Eps)
        {
            Result.Loop.Add({Columns[Col], Solution.X[Col] / Least});
        }
    }
    for (int32 Item = 0; Item < Net.Num(); ++Item)
    {
        double Gain = 0.0;
        for (int32 Col = 0; Col < Columns.Num(); ++Col)
        {
            Gain += Net[Item][Col] * Solution.X[Col] / Least;
        }
        if (Gain > Eps)
        {
            Result.Gain.Add({Item, Gain});
        }
    }
}
} // namespace

FResult Analyze(const FProblem& Problem)
{
    FResult Result;
    const int32 NumItems = Problem.Items.Num();
    auto Valid = [NumItems](const TArray<FStack>& Stacks)
    {
        for (const FStack& Stack : Stacks)
        {
            if (Stack.Item < 0 || Stack.Item >= NumItems || !(Stack.Quantity > 0.0))
            {
                return false;
            }
        }
        return true;
    };
    for (const FExchange& Exchange : Problem.Exchanges)
    {
        if (!Valid(Exchange.Inputs) || !Valid(Exchange.Outputs))
        {
            Result.Error = FString::Printf(TEXT("exchange %s names an item out of range or a quantity that is not positive"), *Exchange.Name);
            return Result;
        }
    }
    using McpDatalog::FValue;
    McpDatalog::FFactSet Facts;
    for (int32 Item = 0; Item < NumItems; ++Item)
    {
        Facts.Add(TEXT("item"), {FValue::Number(Item)});
    }
    for (const int32 Item : Problem.Start)
    {
        Facts.Add(TEXT("start"), {FValue::Number(Item)});
    }
    for (const int32 Item : Problem.Terminal)
    {
        Facts.Add(TEXT("terminal"), {FValue::Number(Item)});
    }
    for (int32 Index = 0; Index < Problem.Exchanges.Num(); ++Index)
    {
        const FExchange& Exchange = Problem.Exchanges[Index];
        Facts.Add(TEXT("exchange"), {FValue::Number(Index)});
        Facts.Add(TEXT("inputs"), {FValue::Number(Index), FValue::Number(Exchange.Inputs.Num())});
        for (int32 K = 0; K < Exchange.Inputs.Num(); ++K)
        {
            Facts.Add(TEXT("input_at"), {FValue::Number(Index), FValue::Number(K), FValue::Number(Exchange.Inputs[K].Item)});
        }
        for (const FStack& Out : Exchange.Outputs)
        {
            Facts.Add(TEXT("output"), {FValue::Number(Index), FValue::Number(Out.Item)});
        }
    }
    McpDatalog::FEngine Rules;
    if (!McpRuleSets::Run(TEXT("economy"), Facts, Rules, Result.Error))
    {
        return Result;
    }
    Result.Obtainable.Init(false, NumItems);
    for (const TArray<FValue>& Row : Rules.Rows(TEXT("obtainable")))
    {
        Result.Obtainable[int32(Row[0].Int)] = true;
    }
    const auto Ids = [&Rules](const TCHAR* Relation)
    {
        TArray<int32> Out;
        for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, Relation))
        {
            Out.Add(int32(Row[0].Int));
        }
        return Out;
    };
    Result.Faucets = Ids(TEXT("faucet"));
    Result.DeadExchanges = Ids(TEXT("dead"));
    Result.NoSink = Ids(TEXT("no_sink"));
    FindArbitrage(Problem, Result);
    return Result;
}
} // namespace McpEconomy
