// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Inventory/Economy/McpEconomy.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Domains/Inventory/Economy/McpEconomyReader.h"
#include "Domains/Inventory/McpGenericDataAsset.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpEconomyTest, "EngineWire.Inventory.Economy",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
McpEconomy::FExchange Make(const TCHAR* Name, const TCHAR* Kind, TArray<McpEconomy::FStack> In, TArray<McpEconomy::FStack> Out)
{
    McpEconomy::FExchange Exchange;
    Exchange.Name = Name;
    Exchange.Kind = Kind;
    Exchange.Inputs = MoveTemp(In);
    Exchange.Outputs = MoveTemp(Out);
    return Exchange;
}

// Items 0 gold, 1 ore, 2 bar. A slime drops 5 gold; the smith sells ore for 10 gold, smelts 2 ore into 1 bar, and
// buys a bar for BarPrice gold.
McpEconomy::FProblem Smithy(double BarPrice)
{
    McpEconomy::FProblem Problem;
    Problem.Items = {TEXT("gold"), TEXT("ore"), TEXT("bar")};
    Problem.Exchanges = {
        Make(TEXT("slime"), TEXT("loot"), {}, {{0, 5}}),
        Make(TEXT("buy ore"), TEXT("buy"), {{0, 10}}, {{1, 1}}),
        Make(TEXT("smelt"), TEXT("recipe"), {{1, 2}}, {{2, 1}}),
        Make(TEXT("sell bar"), TEXT("sell"), {{2, 1}}, {{0, BarPrice}}),
    };
    Problem.Terminal = {0};
    return Problem;
}
} // namespace

// Known answers. Two ore cost 20 gold and make one bar: sold for 15 the loop loses, for 25 it gains 5 gold a bar, and
// the loop runs buy ore twice for each smelt and sale. The slime is a faucet, never part of a loop, and makes every
// item obtainable. A gem that only a recipe needing a missing crystal makes is unobtainable and that recipe dead; the
// crystal, taken by nothing and never terminal, has no sink. A trade of 1 apple for 2 pears and 1 pear for 1 apple
// gains apples from nothing but trades: arbitrage with no gold at all.
bool FMcpEconomyTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const McpEconomy::FResult Fair = McpEconomy::Analyze(Smithy(15));
    TestTrue(TEXT("a bar sold for 15: no arbitrage"), Fair.Error.IsEmpty() && !Fair.bArbitrage);
    TestTrue(TEXT("the slime is the one faucet"), Fair.Faucets == TArray<int32>({0}));
    TestTrue(TEXT("every item obtainable, nothing dead"), Fair.Obtainable == TArray<bool>({true, true, true}) && Fair.DeadExchanges.Num() == 0);

    const McpEconomy::FResult Rich = McpEconomy::Analyze(Smithy(25));
    TestTrue(TEXT("a bar sold for 25: arbitrage"), Rich.bArbitrage);
    double BuyTimes = 0.0;
    double SmeltTimes = 0.0;
    for (const McpEconomy::FLoopRun& Run : Rich.Loop)
    {
        BuyTimes = Run.Exchange == 1 ? Run.Times : BuyTimes;
        SmeltTimes = Run.Exchange == 2 ? Run.Times : SmeltTimes;
        TestTrue(TEXT("the slime is never in the loop"), Run.Exchange != 0);
    }
    TestTrue(TEXT("buy ore twice per smelt"), FMath::IsNearlyEqual(BuyTimes, 2.0 * SmeltTimes, 1e-6));
    TestTrue(TEXT("gaining 5 gold per bar"), Rich.Gain.Num() == 1 && Rich.Gain[0].Item == 0 && FMath::IsNearlyEqual(Rich.Gain[0].Quantity / SmeltTimes, 5.0, 1e-6));

    McpEconomy::FProblem Gem = Smithy(15);
    Gem.Items.Append({TEXT("gem"), TEXT("crystal")});
    Gem.Exchanges.Add(Make(TEXT("cut gem"), TEXT("recipe"), {{4, 1}, {2, 1}}, {{3, 1}}));
    const McpEconomy::FResult Missing = McpEconomy::Analyze(Gem);
    TestTrue(TEXT("the gem is unobtainable"), !Missing.Obtainable[3] && !Missing.Obtainable[4]);
    TestTrue(TEXT("its recipe is dead"), Missing.DeadExchanges == TArray<int32>({4}));
    TestTrue(TEXT("the gem has no sink, the crystal has one"), Missing.NoSink == TArray<int32>({3}));

    McpEconomy::FProblem Fruit;
    Fruit.Items = {TEXT("apple"), TEXT("pear")};
    Fruit.Exchanges = {Make(TEXT("apple for pears"), TEXT("trade"), {{0, 1}}, {{1, 2}}),
                       Make(TEXT("pear for apple"), TEXT("trade"), {{1, 1}}, {{0, 1}})};
    Fruit.Start = {0};
    TestTrue(TEXT("trades alone can gain: arbitrage"), McpEconomy::Analyze(Fruit).bArbitrage);

    // The same trades with nothing to start from: neither fruit is ever held, so the loop is never played.
    McpEconomy::FProblem Barren = Fruit;
    Barren.Start.Reset();
    const McpEconomy::FResult Closed = McpEconomy::Analyze(Barren);
    TestTrue(TEXT("trades between items no one holds are dead"), Closed.DeadExchanges == TArray<int32>({0, 1}));
    TestFalse(TEXT("and their loop is no arbitrage"), Closed.bArbitrage);

    McpEconomy::FProblem Broken = Fruit;
    Broken.Exchanges[0].Outputs[0].Item = 9;
    TestFalse(TEXT("an item out of range is refused"), McpEconomy::Analyze(Broken).Error.IsEmpty());

    // A loot table's entries as read: one of weight 0 is never drawn, so it gives nothing.
    UMcpGenericDataAsset* Table = NewObject<UMcpGenericDataAsset>();
    Table->Properties.Add(TEXT("LootEntry_0"), TEXT("ItemPath=/Game/Ore;Weight=1.0;MinQuantity=1;MaxQuantity=3"));
    Table->Properties.Add(TEXT("LootEntry_1"), TEXT("ItemPath=/Game/Gem;Weight=0.0;MinQuantity=1;MaxQuantity=1"));
    McpEconomyAudit::FReader Reader;
    McpEconomyAudit::ReadAsset(Reader, *Table, FString());
    const bool bOne = Reader.Problem.Exchanges.Num() == 1 && Reader.Problem.Exchanges[0].Outputs.Num() == 1;
    TestTrue(TEXT("a loot table gives what can be drawn, by its mean quantity"), bOne && Reader.Paths[Reader.Problem.Exchanges[0].Outputs[0].Item] == TEXT("/Game/Ore") &&
             Reader.Problem.Exchanges[0].Outputs[0].Quantity == 2.0);
    return true;
}
#endif
