// Copyright (c) 2025 EngineWire Contributors

#include "MCP/Execute/Results/McpResultPageTables.h"

#include "MCP/Execute/McpNativeGatewayReceipt.h"
#include "MCP/Execute/Results/McpResultTables.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace McpResultPageTables
{
namespace
{
int64 JsonChars(const TArray<TSharedPtr<FJsonValue>>& Value)
{
    FString Out;
    const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
        TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
    FJsonSerializer::Serialize(Value, Writer);
    return Out.Len();
}

int64 JsonChars(const TSharedPtr<FJsonObject>& Value)
{
    FString Out;
    const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
        TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
    FJsonSerializer::Serialize(Value.ToSharedRef(), Writer);
    return Out.Len();
}

TArray<TSharedPtr<FJsonValue>> ListRows(const TArray<TSharedPtr<FJsonValue>>& Items, const TArray<int32>& Starts, int32 List)
{
    const int32 Stop = List + 1 < Starts.Num() ? Starts[List + 1] : Items.Num();
    return TArray<TSharedPtr<FJsonValue>>(Items.GetData() + Starts[List], Stop - Starts[List]);
}
} // namespace

FString Handle(const FString& Id, int32 Lists, int32 List)
{
    return Lists == 1 ? Id : FString::Printf(TEXT("%s.%d"), *Id, List + 1);
}

bool Keep(const FString& Id, const FMcpPageOwner& Owner, const TArray<FString>& Fields, const TArray<int32>& Starts,
          const TArray<TSharedPtr<FJsonValue>>& Items, const TArray<int64>& Sizes)
{
    bool bFirstHeld = false;
    for (int32 List = 0; List < Fields.Num(); ++List)
    {
        const int32 Stop = List + 1 < Starts.Num() ? Starts[List + 1] : Items.Num();
        int64 Chars = 0;
        for (int32 Index = Starts[List]; Index < Stop; ++Index)
        {
            Chars += Sizes[Index] + 1;
        }
        const bool bHeld = McpResultTables::Keep(Handle(Id, Fields.Num(), List), Owner.Principal, Owner.CapabilityId, Fields[List],
                                                 Owner.Call, ListRows(Items, Starts, List), Chars, Owner.CallerPathPrefixes);
        bFirstHeld = List == 0 ? bHeld : bFirstHeld;
    }
    return bFirstHeld;
}

void NameHandle(FJsonObject& Row, const FString& Id, int32 Lists, int32 List)
{
    const FString Named = Handle(Id, Lists, List);
    if (McpResultTables::Holds(Named))
    {
        Row.SetStringField(TEXT("handle"), Named);
    }
}

int64 FFirstPage::Name(const TArray<TSharedPtr<FJsonValue>>& Items, const TArray<int32>& Starts, int64 Budget)
{
    TArray<TArray<TSharedPtr<FJsonValue>>> Schemas;
    int64 SchemaChars = 0;
    for (int32 List = 0; List < Starts.Num(); ++List)
    {
        Schemas.Add(McpResultTables::SchemaJson(McpResultTables::SchemaOf(ListRows(Items, Starts, List))));
        SchemaChars += JsonChars(Schemas.Last()) + 20;
    }
    const bool bShown = SchemaChars * 4 <= Budget;
    Columns.Reset();
    for (const TArray<TSharedPtr<FJsonValue>>& Schema : Schemas)
    {
        TSharedPtr<FJsonObject> Block = MakeShared<FJsonObject>();
        if (bShown)
        {
            Block->SetArrayField(TEXT("schema"), Schema);
        }
        else
        {
            Block->SetNumberField(TEXT("schemaColumns"), Schema.Num());
        }
        Columns.Add(Block);
    }
    QueryCall.Reset();
    Chars = bShown ? SchemaChars : 40 * Starts.Num();
    return Chars;
}

void FFirstPage::OfferQuery(const FString& Handle, int64 Room, const TArray<int64>& Sizes)
{
    TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
    Params->SetStringField(TEXT("handle"), Handle);
    TSharedPtr<FJsonObject> Call = MakeShared<FJsonObject>();
    Call->SetStringField(TEXT("operation"), TEXT("execute"));
    Call->SetStringField(TEXT("tool"), TEXT("system_control"));
    Call->SetStringField(TEXT("action"), TEXT("query_result"));
    Call->SetObjectField(TEXT("params"), Params);
    Call->SetStringField(TEXT("note"), TEXT("Add where, orderBy, fields, groupBy with aggregates, diff or a rule to ask all rows at once."));
    const int64 CallChars = JsonChars(Call) + 14;
    int64 Largest = 0;
    for (const int64 Size : Sizes)
    {
        Largest = FMath::Max(Largest, Size);
    }
    if (Largest + 1 <= Room - CallChars)
    {
        QueryCall = Call;
        Chars += CallChars;
    }
}

void FFirstPage::Put(FMcpResultPage& Out) const
{
    const TArray<TSharedPtr<FJsonValue>>* Lists = nullptr;
    if (Columns.Num() == 1)
    {
        Out.Page->Values.Append(Columns[0]->Values);
    }
    else if (Out.Page->TryGetArrayField(TEXT("lists"), Lists) && Lists)
    {
        for (int32 List = 0; List < Lists->Num() && List < Columns.Num(); ++List)
        {
            (*Lists)[List]->AsObject()->Values.Append(Columns[List]->Values);
        }
    }
    if (QueryCall.IsValid())
    {
        Out.Page->SetObjectField(TEXT("queryCall"), QueryCall);
    }
}
} // namespace McpResultPageTables
