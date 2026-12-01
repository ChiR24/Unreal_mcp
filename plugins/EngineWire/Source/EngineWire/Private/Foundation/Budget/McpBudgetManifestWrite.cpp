// Copyright (c) 2025 EngineWire Contributors
//
// The budget manifest written in one canonical form, so a manifest kept in source control diffs cleanly, and resolved
// for a platform over the engine defaults (McpBudgetManifest.h).

#include "Foundation/Budget/McpBudgetManifest.h"

#include "Dom/JsonValue.h"
#include "Policies/PrettyJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"

namespace McpBudgetManifest
{
namespace
{
TSharedRef<FJsonObject> BudgetsToJson(const FBudgets& Budgets)
{
    TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
    for (const FFieldSpec& Field : Fields())
    {
        if (const double* Value = Budgets.Find(Field.Name))
        {
            if (Field.bBool)
            {
                Json->SetBoolField(Field.Name, *Value != 0.0);
            }
            else
            {
                Json->SetField(Field.Name, MakeShared<FJsonValueNumberString>(ShortestNumber(*Value)));
            }
        }
    }
    return Json;
}
} // namespace

TSharedRef<FJsonObject> ToJson(const FManifest& Manifest)
{
    TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
    Json->SetNumberField(TEXT("version"), Version);
    if (!Manifest.DefaultPlatform.IsEmpty())
    {
        Json->SetStringField(TEXT("defaultPlatform"), Manifest.DefaultPlatform);
    }
    Json->SetObjectField(TEXT("budgets"), BudgetsToJson(Manifest.Budgets));
    if (Manifest.Platforms.Num() > 0)
    {
        TArray<FString> Names;
        Manifest.Platforms.GetKeys(Names);
        Names.Sort([](const FString& L, const FString& R) { return L.Compare(R, ESearchCase::CaseSensitive) < 0; });
        TSharedRef<FJsonObject> Platforms = MakeShared<FJsonObject>();
        for (const FString& Name : Names)
        {
            Platforms->SetObjectField(Name, BudgetsToJson(Manifest.Platforms.FindChecked(Name)));
        }
        Json->SetObjectField(TEXT("platforms"), Platforms);
    }
    return Json;
}

FString Serialize(const FManifest& Manifest)
{
    FString Text;
    const TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&Text);
    FJsonSerializer::Serialize(ToJson(Manifest), Writer);
    return Text.Replace(TEXT("\t"), TEXT("  ")) + TEXT("\n");
}

bool Resolve(const FManifest& Manifest, const FString& Platform, const TMap<FString, FValue>& Defaults, FResolved& Out,
             FString& OutError)
{
    Out = FResolved();
    Out.Platform = Platform.IsEmpty() ? Manifest.DefaultPlatform : Platform;
    const FBudgets* Overrides = Out.Platform.IsEmpty() ? nullptr : Manifest.Platforms.Find(Out.Platform);
    if (!Out.Platform.IsEmpty() && !Overrides)
    {
        TArray<FString> Names;
        Manifest.Platforms.GetKeys(Names);
        OutError = Names.Num() == 0 ? FString::Printf(TEXT("The manifest lists no platforms, so %s has no budgets of its own: leave platform out for the base budgets."), *Out.Platform)
                                    : FString::Printf(TEXT("The manifest has no platform %s; it lists %s."), *Out.Platform, *FString::Join(Names, TEXT(", ")));
        return false;
    }
    for (const FFieldSpec& Field : Fields())
    {
        if (const double* Own = Overrides ? Overrides->Find(Field.Name) : nullptr)
        {
            Out.Values.Add(Field.Name, FValue{*Own, TEXT("platform"), FString()});
        }
        else if (const double* Base = Manifest.Budgets.Find(Field.Name))
        {
            Out.Values.Add(Field.Name, FValue{*Base, TEXT("manifest"), FString()});
        }
        else if (const FValue* Default = Defaults.Find(Field.Name))
        {
            Out.Values.Add(Field.Name, *Default);
        }
    }
    return true;
}

TSharedRef<FJsonObject> ResolvedToJson(const FResolved& Resolved)
{
    TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
    for (const FFieldSpec& Field : Fields())
    {
        const FValue* Value = Resolved.Values.Find(Field.Name);
        if (!Value)
        {
            continue;
        }
        TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
        if (Field.bBool)
        {
            Entry->SetBoolField(TEXT("value"), Value->Value != 0.0);
        }
        else
        {
            Entry->SetNumberField(TEXT("value"), Value->Value);
        }
        Entry->SetStringField(TEXT("source"), Value->Source);
        if (!Value->From.IsEmpty())
        {
            Entry->SetStringField(TEXT("from"), Value->From);
        }
        Json->SetObjectField(Field.Name, Entry);
    }
    return Json;
}
} // namespace McpBudgetManifest
