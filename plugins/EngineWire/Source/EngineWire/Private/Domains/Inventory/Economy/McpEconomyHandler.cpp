// Copyright (c) 2025 EngineWire Contributors
//
// manage_inventory audit_economy (T053): the game's exchanges read from the inventory assets under path (recipes, loot
// tables, items' BuyPrice and SellPrice in the currency item) and from exchanges[], judged by McpEconomy.

#include "Domains/Inventory/Economy/McpEconomyReader.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/Inventory/McpGenericDataAsset.h"
#include "Domains/Inventory/McpInventoryShared.h"
#include "Foundation/Data/McpTableFields.h"
#include "HAL/PlatformTime.h"

namespace McpEconomyAudit
{
namespace
{
TArray<TSharedPtr<FJsonValue>> ItemNames(const FReader& Reader, const TArray<int32>& Items)
{
    TArray<TSharedPtr<FJsonValue>> Out;
    for (const int32 Item : Items)
    {
        Out.Add(MakeShared<FJsonValueString>(Reader.Paths[Item]));
    }
    return Out;
}
} // namespace

bool Audit(const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FJsonObject>& OutResult, FString& OutMessage, FString& OutCode)
{
    const double Began = FPlatformTime::Seconds();
    FReader Reader;
    const FString Currency = McpTableFields::GetText(Payload, TEXT("currencyItem"));
    FString Root = McpTableFields::GetText(Payload, TEXT("path"));
    if (!Root.IsEmpty())
    {
        IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
        TArray<FAssetData> Assets;
        Registry.GetAssetsByPath(FName(*Root), Assets, true);
        for (const FAssetData& Data : Assets)
        {
            if (MCP_ASSET_DATA_GET_CLASS_PATH(Data).EndsWith(TEXT("McpGenericDataAsset")))
            {
                if (const UMcpGenericDataAsset* Asset = Cast<UMcpGenericDataAsset>(Data.GetAsset()))
                {
                    ReadAsset(Reader, *Asset, Currency);
                }
            }
        }
    }
    const TArray<TSharedPtr<FJsonValue>>* Inline = nullptr;
    if (Payload->TryGetArrayField(TEXT("exchanges"), Inline) && Inline)
    {
        for (const TSharedPtr<FJsonValue>& Value : *Inline)
        {
            const TSharedPtr<FJsonObject>* Object = nullptr;
            if (Value.IsValid() && Value->TryGetObject(Object) && Object)
            {
                McpEconomy::FExchange& Exchange = Reader.Problem.Exchanges.AddDefaulted_GetRef();
                Exchange.Name = McpTableFields::GetText(*Object, TEXT("name"));
                Exchange.Kind = McpTableFields::GetText(*Object, TEXT("kind"));
                Exchange.Inputs = StacksOf(Reader, *Object, TEXT("inputs"));
                Exchange.Outputs = StacksOf(Reader, *Object, TEXT("outputs"));
            }
        }
    }
    if (Reader.Problem.Exchanges.Num() == 0)
    {
        OutMessage = TEXT("No exchanges: give exchanges[] or path, a folder of the inventory assets create_inventory_asset makes.");
        OutCode = TEXT("INVALID_ARGUMENT");
        return false;
    }
    for (const FString& Name : McpHandlerUtils::GetStringArrayField(Payload, TEXT("startItems")))
    {
        Reader.Problem.Start.Add(Reader.Item(Name));
    }
    for (const FString& Name : McpHandlerUtils::GetStringArrayField(Payload, TEXT("terminalItems")))
    {
        Reader.Problem.Terminal.Add(Reader.Item(Name));
    }
    if (!Currency.IsEmpty())
    {
        Reader.Problem.Terminal.Add(Reader.Item(Currency));
    }
    const McpEconomy::FResult Result = McpEconomy::Analyze(Reader.Problem);
    if (!Result.Error.IsEmpty())
    {
        OutMessage = Result.Error;
        OutCode = TEXT("INVALID_ARGUMENT");
        return false;
    }
    OutResult = MakeShared<FJsonObject>();
    OutResult->SetStringField(TEXT("verdict"), Result.bArbitrage ? TEXT("arbitrage") : TEXT("balanced"));
    TArray<TSharedPtr<FJsonValue>> Loop;
    for (const McpEconomy::FLoopRun& Run : Result.Loop)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("exchange"), Reader.Problem.Exchanges[Run.Exchange].Name);
        Row->SetStringField(TEXT("kind"), Reader.Problem.Exchanges[Run.Exchange].Kind);
        Row->SetNumberField(TEXT("times"), FMath::RoundToDouble(Run.Times * 1000.0) / 1000.0);
        Loop.Add(MakeShared<FJsonValueObject>(Row));
    }
    OutResult->SetArrayField(TEXT("loop"), Loop);
    TArray<TSharedPtr<FJsonValue>> Gain;
    for (const McpEconomy::FStack& Stack : Result.Gain)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("item"), Reader.Paths[Stack.Item]);
        Row->SetNumberField(TEXT("quantity"), FMath::RoundToDouble(Stack.Quantity * 1000.0) / 1000.0);
        Gain.Add(MakeShared<FJsonValueObject>(Row));
    }
    OutResult->SetArrayField(TEXT("gain"), Gain);
    TArray<int32> Unobtainable;
    for (int32 Item = 0; Item < Result.Obtainable.Num(); ++Item)
    {
        if (!Result.Obtainable[Item])
        {
            Unobtainable.Add(Item);
        }
    }
    OutResult->SetArrayField(TEXT("unobtainable"), ItemNames(Reader, Unobtainable));
    OutResult->SetArrayField(TEXT("noSink"), ItemNames(Reader, Result.NoSink));
    TArray<FString> Dead;
    for (const int32 Exchange : Result.DeadExchanges)
    {
        Dead.Add(Reader.Problem.Exchanges[Exchange].Name);
    }
    OutResult->SetArrayField(TEXT("deadExchanges"), McpHandlerUtils::ToJsonStringArray(Dead));
    OutResult->SetNumberField(TEXT("faucets"), Result.Faucets.Num());
    OutResult->SetNumberField(TEXT("items"), Reader.Problem.Items.Num());
    OutResult->SetNumberField(TEXT("exchanges"), Reader.Problem.Exchanges.Num());
    OutResult->SetNumberField(TEXT("ms"), FMath::RoundToDouble((FPlatformTime::Seconds() - Began) * 1000.0));
    TArray<FString> Steps;
    for (const McpEconomy::FLoopRun& Run : Result.Loop)
    {
        Steps.Add(FString::Printf(TEXT("%s x%g"), *Reader.Problem.Exchanges[Run.Exchange].Name, FMath::RoundToDouble(Run.Times * 100.0) / 100.0));
    }
    OutMessage = Result.bArbitrage
        ? FString::Printf(TEXT("Arbitrage: %s gains without spending anything net."), *FString::Join(Steps, TEXT(", ")))
        : FString::Printf(TEXT("No arbitrage across %d exchanges; %d item(s) unobtainable, %d with no sink, %d dead exchange(s)."),
                          Reader.Problem.Exchanges.Num(), Unobtainable.Num(), Result.NoSink.Num(), Dead.Num());
    return true;
}
} // namespace McpEconomyAudit

bool HandleInventoryEconomyActions(UEngineWireSubsystem& Bridge, const FString& RequestId, const FString& SubAction,
                                   const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    if (SubAction != TEXT("audit_economy"))
    {
        return false;
    }
    TSharedPtr<FJsonObject> Result;
    FString Message;
    FString Code;
    if (!McpEconomyAudit::Audit(Payload, Result, Message, Code))
    {
        Bridge.SendAutomationError(RequestingSocket, RequestId, Message, Code);
        return true;
    }
    Bridge.SendAutomationResponse(RequestingSocket, RequestId, true, Message, Result);
    return true;
}
