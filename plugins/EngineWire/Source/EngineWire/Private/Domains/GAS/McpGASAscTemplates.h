// Copyright (c) 2025 EngineWire Contributors
// What add_asc_attribute_set reads before it changes anything (McpGASStartingData.cpp): the Ability System Component a
// Blueprint holds, and the table of starting values at a path.
#pragma once

#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "AbilitySystemComponent.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Blueprint.h"
#include "Engine/DataTable.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "GameFramework/Actor.h"

namespace McpGASHandlers
{
// The Ability System Component this Blueprint's actors get, as the Blueprint itself holds it: its own (a construction
// script node's template), else one a native parent class declares (on this Blueprint's class default object). Null
// with OutFrom set when a parent Blueprint adds it: its starting data is that Blueprint's to hold.
inline UAbilitySystemComponent* FindAscTemplate(UBlueprint* Blueprint, const FString& Wanted, FString& OutName, FString& OutFrom)
{
    const auto Own = [&Wanted, &OutName](const UBlueprint* Holder) -> UAbilitySystemComponent*
    {
        if (!Holder->SimpleConstructionScript)
        {
            return nullptr;
        }
        for (USCS_Node* Node : Holder->SimpleConstructionScript->GetAllNodes())
        {
            UAbilitySystemComponent* Template = Node ? Cast<UAbilitySystemComponent>(Node->ComponentTemplate) : nullptr;
            if (Template && (Wanted.IsEmpty() || Node->GetVariableName().ToString() == Wanted))
            {
                OutName = Node->GetVariableName().ToString();
                return Template;
            }
        }
        return nullptr;
    };
    if (UAbilitySystemComponent* Template = Own(Blueprint))
    {
        return Template;
    }
    for (const UClass* Parent = Blueprint->ParentClass; Parent; Parent = Parent->GetSuperClass())
    {
        const UBlueprint* ParentBlueprint = UBlueprint::GetBlueprintFromClass(Parent);
        if (ParentBlueprint && Own(ParentBlueprint))
        {
            OutFrom = ParentBlueprint->GetPathName();
            return nullptr;
        }
    }
    AActor* Defaults = Blueprint->GeneratedClass ? Cast<AActor>(Blueprint->GeneratedClass->GetDefaultObject()) : nullptr;
    TInlineComponentArray<UAbilitySystemComponent*> Declared;
    if (Defaults)
    {
        Defaults->GetComponents(Declared);
    }
    for (UAbilitySystemComponent* Component : Declared)
    {
        if (Wanted.IsEmpty() || Component->GetName() == Wanted)
        {
            OutName = Component->GetName();
            return Component;
        }
    }
    return nullptr;
}

// The table of starting values at Package: the one there when it holds AttributeMetaData rows, else a new one with no
// rows. Null with the refusal in OutError and OutCode when the path holds something else or cannot take an asset.
inline UDataTable* StartingTableAt(const FString& Package, bool& bOutCreated, FString& OutError, FString& OutCode)
{
    if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(Package))
    {
        OutCode = TEXT("PATH_NOT_PERMITTED");
        OutError = FString::Printf(TEXT("%s is outside the paths this caller may use."), *Package);
        return nullptr;
    }
    UScriptStruct* RowStruct = FindObject<UScriptStruct>(nullptr, TEXT("/Script/GameplayAbilities.AttributeMetaData"));
    if (UObject* There = StaticLoadObject(UObject::StaticClass(), nullptr, *Package, nullptr, LOAD_NoWarn | LOAD_Quiet))
    {
        UDataTable* Table = Cast<UDataTable>(There);
        if (Table && RowStruct && Table->RowStruct == RowStruct)
        {
            return Table;
        }
        OutCode = TEXT("INVALID_ARGUMENT");
        OutError = FString::Printf(TEXT("%s is not a data table of AttributeMetaData rows (the engine reads starting values from rows named <SetClass>.<Attribute>); "
            "name such a table, a path that holds nothing, or leave startingTablePath out."), *Package);
        return nullptr;
    }
    FString Folder, Name, Full;
    if (!RowStruct || !Package.Split(TEXT("/"), &Folder, &Name, ESearchCase::CaseSensitive, ESearchDir::FromEnd) ||
        !ValidateAssetCreationPath(Folder, SanitizeAssetName(Name), Full, OutError))
    {
        OutCode = TEXT("INVALID_PATH");
        OutError = OutError.IsEmpty() ? FString::Printf(TEXT("%s is not a path a starting-value table can be made at."), *Package) : OutError;
        return nullptr;
    }
    UPackage* Made = McpCreatePackageForNewAsset(Full, OutError, OutCode);
    UDataTable* Table = Made ? NewObject<UDataTable>(Made, FName(*SanitizeAssetName(Name)), RF_Public | RF_Standalone | RF_Transactional) : nullptr;
    if (!Table)
    {
        return nullptr;
    }
    Table->RowStruct = RowStruct;
    Table->OnDataTableChanged();
    FAssetRegistryModule::AssetCreated(Table);
    bOutCreated = true;
    return Table;
}
} // namespace McpGASHandlers
