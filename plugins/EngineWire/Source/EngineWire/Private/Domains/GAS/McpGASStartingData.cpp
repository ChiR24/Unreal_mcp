// Copyright (c) 2025 EngineWire Contributors
// add_asc_attribute_set: an Actor Blueprint's Ability System Component is given an attribute set through the engine's own
// starting data (UAbilitySystemComponent::DefaultStartingData), which makes the set when the component registers, before
// BeginPlay. The engine makes it only for an entry that also names a table of starting values (AttributeMetaData rows
// named "<SetClass>.<Attribute>"), so one is made with no rows, which leaves the set the values its own class gives it,
// unless the call names one.
#include "Domains/GAS/McpGASActionRouting.h"
#include "Domains/GAS/McpGASAscTemplates.h"
#include "Domains/GAS/McpGASEffectClassResolve.h"
#include "Domains/GAS/McpGASPayloadFields.h"
#include "Domains/GAS/McpGASRequestContext.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPLoadOrReply.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Safety/McpSafeOperations.h"
#include "EngineWireSubsystem.h"

#include "AttributeSet.h"
#include "Misc/PackageName.h"

namespace McpGASHandlers
{
bool HandleGASStartingData(const FGASRequestContext& Context, const FString& SubAction)
{
    if (SubAction != TEXT("add_asc_attribute_set"))
    {
        return false;
    }
    UEngineWireSubsystem* Bridge = Context.Subsystem;
    const auto Refuse = [&Context, Bridge](const FString& Message, const TCHAR* Code)
    {
        Bridge->SendAutomationError(Context.RequestingSocket, Context.RequestId, Message, Code);
        return true;
    };
    if (!RequireGASBlueprintPath(Context))
    {
        return true;
    }
    UBlueprint* Blueprint = McpLoadBlueprintOrReply(Bridge, Context.RequestingSocket, Context.RequestId, Context.BlueprintPath);
    if (!Blueprint)
    {
        return true;
    }
    if (!Blueprint->SimpleConstructionScript)
    {
        return Refuse(FString::Printf(TEXT("%s is not an Actor Blueprint, so it holds no components. Nothing was changed."), *Blueprint->GetName()), TEXT("INVALID_TARGET"));
    }
    const FString SetPath = GetJsonStringField(Context.Payload, TEXT("attributeSetPath"));
    // Any spelling the rest of the tool takes for a class: a Blueprint's asset path, its class path, a native class.
    UClass* SetClass = ResolveGASClass(SetPath, UAttributeSet::StaticClass());
    if (!SetClass || SetClass->HasAnyClassFlags(CLASS_Abstract))
    {
        return Refuse(FString::Printf(TEXT("'%s' is not an AttributeSet: send the path of an AttributeSet Blueprint (create_gas_asset with kind "
            "attribute_set makes one) or of a native AttributeSet class. Nothing was changed."), *SetPath), TEXT("INVALID_ARGUMENT"));
    }
    const FString Wanted = GetJsonStringField(Context.Payload, TEXT("componentName"));
    FString ComponentName, From;
    UAbilitySystemComponent* Template = FindAscTemplate(Blueprint, Wanted, ComponentName, From);
    if (!Template)
    {
        return From.IsEmpty()
            ? Refuse(FString::Printf(TEXT("%s has no Ability System Component%s: add one first (configure_asc with setting add_component). Nothing was changed."),
                *Blueprint->GetName(), Wanted.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" named %s"), *Wanted)), TEXT("NOT_FOUND"))
            : Refuse(FString::Printf(TEXT("The Ability System Component of %s comes from its parent Blueprint %s, which holds its starting data: "
                "send that Blueprint as blueprintPath. Nothing was changed."), *Blueprint->GetName(), *From), TEXT("INVALID_TARGET"));
    }
    const auto EntryOf = [SetClass](UAbilitySystemComponent* Component)
    {
        return Component->DefaultStartingData.FindByPredicate([SetClass](const FAttributeDefaults& Each) { return Each.Attributes == SetClass; });
    };
    const auto Reply = [&Context, Bridge, Blueprint, SetClass](const FString& Component, const UAbilitySystemComponent* Asc, const UDataTable* Given,
        bool bMade, bool bAlready)
    {
        TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
        Result->SetStringField(TEXT("componentName"), Component);
        Result->SetStringField(TEXT("attributeSetClass"), SetClass->GetPathName());
        Result->SetStringField(TEXT("startingTablePath"), Given->GetPathName());
        Result->SetBoolField(TEXT("startingTableCreated"), bMade);
        Result->SetNumberField(TEXT("startingRows"), Given->GetRowMap().Num());
        TArray<TSharedPtr<FJsonValue>> Sets;
        for (const FAttributeDefaults& Each : Asc->DefaultStartingData)
        {
            Sets.Add(MakeShared<FJsonValueString>(Each.Attributes ? Each.Attributes->GetPathName() : FString()));
        }
        Result->SetArrayField(TEXT("attributeSets"), Sets);
        if (bAlready)
        {
            Result->SetBoolField(TEXT("alreadyExists"), true);
            McpHandlerUtils::MarkNoAssetsChanged(Result);
        }
        McpHandlerUtils::AddVerification(Result, Blueprint);
        Bridge->SendAutomationResponse(Context.RequestingSocket, Context.RequestId, true, FString::Printf(TEXT("%s's %s %s %s when it registers; its "
            "starting values are the rows of %s (%d: an attribute with no row keeps the value its set gives it)."), *Blueprint->GetName(), *Component,
            bAlready ? TEXT("already makes") : TEXT("makes"), *SetClass->GetName(), *Given->GetName(), Given->GetRowMap().Num()), Result);
        return true;
    };

    const FString NamedTable = GetJsonStringField(Context.Payload, TEXT("startingTablePath"));
    FAttributeDefaults* Entry = EntryOf(Template);
    if (Entry && Entry->DefaultStartingTable && NamedTable.IsEmpty())
    {
        return Reply(ComponentName, Template, Entry->DefaultStartingTable, false, true);
    }
    // Beside the set when it is an asset, else (a native set) beside the Blueprint.
    const FString SetPackage = SetClass->GetOutermost()->GetName();
    FString SetName = SetClass->GetName();
    SetName.RemoveFromEnd(TEXT("_C"));
    const FString Package = !NamedTable.IsEmpty() ? FPackageName::ObjectPathToPackageName(NamedTable)
        : FPackageName::GetLongPackagePath(SetPackage.StartsWith(TEXT("/Script/")) ? Blueprint->GetPackage()->GetName() : SetPackage)
            / FString::Printf(TEXT("DT_%s_Start"), *SetName);
    bool bTableCreated = false;
    FString Error, Code;
    UDataTable* Table = StartingTableAt(Package, bTableCreated, Error, Code);
    if (!Table)
    {
        return Refuse(Error + TEXT(" Nothing was changed."), *Code);
    }
    if (Entry && Entry->DefaultStartingTable == Table)
    {
        return Reply(ComponentName, Template, Table, false, true);
    }
    if (bTableCreated && !McpSafeOperations::McpSafeAssetSave(Table))
    {
        // Not left in memory: the next call would take it for a table that was there, and never save it.
        const FString TablePath = Table->GetPathName();
        McpSafeOperations::McpDeleteAssetAndFile(TablePath);
        return Refuse(FString::Printf(TEXT("The starting-value table %s could not be written to disk (read-only, or held by source control), so the "
            "Blueprint was left as it was."), *TablePath), TEXT("SAVE_FAILED"));
    }

    Context.BlueprintCleanBefore = Blueprint->GetPackage()->IsDirty() ? 0 : 1;
    const bool bHadEntry = Entry != nullptr;
    UDataTable* TableBefore = nullptr;
    if (Entry)
    {
        TableBefore = Entry->DefaultStartingTable;
    }
    Template->Modify();
    if (!Entry)
    {
        Entry = &Template->DefaultStartingData.AddDefaulted_GetRef();
        Entry->Attributes = SetClass;
    }
    Entry->DefaultStartingTable = Table;
    // Compiling makes the class default object anew, so the component is found again each time it is read.
    const auto Now = [Blueprint, &ComponentName]()
    {
        FString Name, Parent;
        return FindAscTemplate(Blueprint, ComponentName, Name, Parent);
    };
    const auto Holds = [&Now, &EntryOf, Table]()
    {
        UAbilitySystemComponent* Component = Now();
        const FAttributeDefaults* Kept = Component ? EntryOf(Component) : nullptr;
        return Kept && Kept->DefaultStartingTable == Table;
    };
    const auto TakeBack = [&Now, SetClass, bHadEntry, TableBefore]()
    {
        UAbilitySystemComponent* Component = Now();
        if (!Component)
        {
            return false;
        }
        for (int32 At = Component->DefaultStartingData.Num() - 1; At >= 0; --At)
        {
            if (Component->DefaultStartingData[At].Attributes != SetClass)
            {
                continue;
            }
            if (bHadEntry)
            {
                Component->DefaultStartingData[At].DefaultStartingTable = TableBefore;
            }
            else
            {
                Component->DefaultStartingData.RemoveAt(At);
            }
        }
        return true;
    };
    if (!CommitGASBlueprintEdit(Context, Blueprint, TEXT("The attribute set"), Holds, TakeBack))
    {
        // Refused, and said so: the table this call made goes with it (nothing holds it once the edit is taken back).
        if (bTableCreated)
        {
            McpSafeOperations::McpDeleteAssetAndFile(Table->GetPathName());
        }
        return true;
    }
    return Reply(ComponentName, Now(), Table, bTableCreated, false);
}
} // namespace McpGASHandlers
