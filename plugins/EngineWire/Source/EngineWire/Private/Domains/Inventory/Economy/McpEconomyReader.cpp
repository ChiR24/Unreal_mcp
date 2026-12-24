// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Inventory/Economy/McpEconomyReader.h"

#include "Domains/Inventory/McpGenericDataAsset.h"
#include "Foundation/Data/McpTableFields.h"

namespace McpEconomyAudit
{
namespace
{
// "ItemPath=/Game/Ore;Quantity=2" (and Weight, MinQuantity, MaxQuantity) as a map.
TMap<FString, FString> Fields(const FString& Value)
{
    TMap<FString, FString> Out;
    TArray<FString> Parts;
    Value.ParseIntoArray(Parts, TEXT(";"), true);
    for (const FString& Part : Parts)
    {
        FString Key, Text;
        if (Part.Split(TEXT("="), &Key, &Text))
        {
            Out.Add(Key.TrimStartAndEnd(), Text.TrimStartAndEnd());
        }
    }
    return Out;
}
} // namespace

void ReadAsset(FReader& Reader, const UMcpGenericDataAsset& Asset, const FString& Currency)
{
    const FString Path = Asset.GetOutermost()->GetName();
    const FString* Output = Asset.Properties.Find(TEXT("OutputItemPath"));
    if (Output)
    {
        McpEconomy::FExchange& Recipe = Reader.Problem.Exchanges.AddDefaulted_GetRef();
        Recipe.Name = FPackageName::GetShortName(Path);
        Recipe.Kind = TEXT("recipe");
        const FString* Quantity = Asset.Properties.Find(TEXT("OutputQuantity"));
        Recipe.Outputs.Add({Reader.Item(*Output), Quantity ? FMath::Max(1.0, FCString::Atod(**Quantity)) : 1.0});
        for (const TPair<FString, FString>& Pair : Asset.Properties)
        {
            if (Pair.Key.StartsWith(TEXT("Ingredient_")))
            {
                const TMap<FString, FString> In = Fields(Pair.Value);
                const FString* Item = In.Find(TEXT("ItemPath"));
                const FString* Count = In.Find(TEXT("Quantity"));
                if (Item)
                {
                    Recipe.Inputs.Add({Reader.Item(*Item), Count ? FMath::Max(1.0, FCString::Atod(**Count)) : 1.0});
                }
            }
        }
        return;
    }
    bool bLoot = false;
    McpEconomy::FExchange Loot;
    Loot.Name = FPackageName::GetShortName(Path);
    Loot.Kind = TEXT("loot");
    for (const TPair<FString, FString>& Pair : Asset.Properties)
    {
        if (Pair.Key.StartsWith(TEXT("LootEntry_")))
        {
            bLoot = true;
            const TMap<FString, FString> Entry = Fields(Pair.Value);
            const FString* Item = Entry.Find(TEXT("ItemPath"));
            const FString* Min = Entry.Find(TEXT("MinQuantity"));
            const FString* Max = Entry.Find(TEXT("MaxQuantity"));
            const FString* Weight = Entry.Find(TEXT("Weight"));
            const double Mean = ((Min ? FCString::Atod(**Min) : 1.0) + (Max ? FCString::Atod(**Max) : 1.0)) / 2.0;
            // An entry of weight 0 stands in the table and is never drawn.
            if (Item && Mean > 0.0 && !(Weight && FCString::Atod(**Weight) <= 0.0))
            {
                Loot.Outputs.Add({Reader.Item(*Item), Mean});
            }
        }
    }
    if (bLoot)
    {
        Reader.Problem.Exchanges.Add(MoveTemp(Loot));
        return;
    }
    // An item: a vendor sells it for BuyPrice and buys it back for SellPrice, in the currency item.
    for (const TCHAR* Field : {TEXT("BuyPrice"), TEXT("SellPrice")})
    {
        const FString* Price = Asset.Properties.Find(Field);
        if (Price && Price->IsNumeric() && FCString::Atod(**Price) > 0.0 && !Currency.IsEmpty())
        {
            const bool bBuy = FCString::Strcmp(Field, TEXT("BuyPrice")) == 0;
            McpEconomy::FExchange& Trade = Reader.Problem.Exchanges.AddDefaulted_GetRef();
            Trade.Name = FString::Printf(TEXT("%s %s"), bBuy ? TEXT("buy") : TEXT("sell"), *FPackageName::GetShortName(Path));
            Trade.Kind = bBuy ? TEXT("buy") : TEXT("sell");
            const McpEconomy::FStack Money{Reader.Item(Currency), FCString::Atod(**Price)};
            const McpEconomy::FStack Goods{Reader.Item(Path), 1.0};
            Trade.Inputs.Add(bBuy ? Money : Goods);
            Trade.Outputs.Add(bBuy ? Goods : Money);
        }
    }
    Reader.Item(Path);
}

TArray<McpEconomy::FStack> StacksOf(FReader& Reader, const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
{
    TArray<McpEconomy::FStack> Out;
    const TSharedPtr<FJsonValue> Value = McpTableFields::Get(Object, Field);
    const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
    if (Value.IsValid() && Value->TryGetArray(Array) && Array)
    {
        for (const TSharedPtr<FJsonValue>& Entry : *Array)
        {
            const TSharedPtr<FJsonObject>* Stack = nullptr;
            if (Entry.IsValid() && Entry->TryGetObject(Stack) && Stack)
            {
                double Quantity = 1.0;
                (*Stack)->TryGetNumberField(TEXT("quantity"), Quantity);
                Out.Add({Reader.Item(McpTableFields::GetText(*Stack, TEXT("item"))), Quantity});
            }
        }
    }
    return Out;
}

} // namespace McpEconomyAudit
