// Copyright (c) 2025 EngineWire Contributors
//
// manage_ai's Mass entity config actions, by reflection. Linked against MassSpawner they made EngineWire.uplugin list
// MassGameplay, and every project with EngineWire loaded Mass, ZoneGraph and PoseSearch and ran Mass's processors in each
// frame of Play, with no Mass entity in it.

#include "Domains/AI/McpAIContext.h"
#include "Foundation/HandlerUtils/McpOptionalModule.h"

#include "Foundation/BridgeHelpers/Reflection/McpClassResolve.h"
#include "UObject/UnrealType.h"

namespace McpAIHandlers
{
namespace
{
// UMassEntityConfigAsset's Config, an FMassEntityConfig: its Parent and Traits. The engine's SetParentAsset and AddTrait
// write these two fields and nothing else.
struct FMassConfigFields
{
    UClass* Asset = nullptr;
    FStructProperty* Config = nullptr;
    FObjectProperty* Parent = nullptr;
    FArrayProperty* Traits = nullptr;
    FObjectProperty* Trait = nullptr; // one item of Traits; its PropertyClass is UMassEntityTraitBase

    bool Resolve()
    {
        Asset = McpLoadOptionalModule(TEXT("MassSpawner")) ? FindObject<UClass>(nullptr, TEXT("/Script/MassSpawner.MassEntityConfigAsset")) : nullptr;
        Config = Asset ? CastField<FStructProperty>(Asset->FindPropertyByName(TEXT("Config"))) : nullptr;
        Parent = Config ? CastField<FObjectProperty>(Config->Struct->FindPropertyByName(TEXT("Parent"))) : nullptr;
        Traits = Config ? CastField<FArrayProperty>(Config->Struct->FindPropertyByName(TEXT("Traits"))) : nullptr;
        Trait = Traits ? CastField<FObjectProperty>(Traits->Inner) : nullptr;
        return Parent && Trait;
    }
    void* ValueIn(const FProperty& Field, UObject& ConfigAsset) const
    {
        return Field.ContainerPtrToValuePtr<void>(Config->ContainerPtrToValuePtr<void>(&ConfigAsset));
    }
    UObject* ParentOf(UObject& ConfigAsset) const { return Parent->GetObjectPropertyValue(ValueIn(*Parent, ConfigAsset)); }
    TArray<UObject*> TraitsOf(UObject& ConfigAsset) const
    {
        FScriptArrayHelper List(Traits, ValueIn(*Traits, ConfigAsset));
        TArray<UObject*> Out;
        for (int32 Index = 0; Index < List.Num(); ++Index)
        {
            Out.Add(Trait->GetObjectPropertyValue(List.GetRawPtr(Index)));
        }
        return Out;
    }
    UObject* Load(const FString& Path) const
    {
        UObject* Loaded = LoadObject<UObject>(nullptr, *Path);
        return Loaded && Loaded->IsA(Asset) ? Loaded : nullptr;
    }
};

const TCHAR* const MassIsOff = TEXT("Mass is not available in this project: enable the MassGameplay plugin (system_control enable_plugin) and restart the editor. Nothing was changed.");
} // namespace

// Implements the "create_mass_entity_config" action.
bool HandleCreateMassEntityConfig(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    FMassConfigFields Fields;
    if (!Fields.Resolve())
    {
        Self->SendAutomationError(RequestingSocket, RequestId, MassIsOff, TEXT("MASS_PLUGIN_NOT_ENABLED"));
        return true;
    }

    const FString Name = GetJsonStringField(Payload, TEXT("name"));
    const FString Path = GetJsonStringField(Payload, TEXT("path"), TEXT("/Game/AI/Mass"));
    if (Name.IsEmpty())
    {
        Self->SendAutomationError(RequestingSocket, RequestId, TEXT("Mass Entity Config name is required"), TEXT("INVALID_PARAMS"));
        return true;
    }

    // CreatePackage and NewObject rebuilt an asset already at the path, or crashed on another class.
    FString Error;
    FString Code;
    UObject* ConfigAsset = CreateAIAssetOfClass(Fields.Asset, Path, Name, TEXT("Mass Entity Config"), Error, Code);
    if (!ConfigAsset)
    {
        Self->SendAutomationError(RequestingSocket, RequestId, Error, Code);
        return true;
    }

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("configPath"), ConfigAsset->GetOutermost()->GetName());
    Result->SetNumberField(TEXT("traitCount"), 0);
    Result->SetBoolField(TEXT("saved"), McpSafeAssetSave(ConfigAsset));
    McpHandlerUtils::AddVerification(Result, ConfigAsset);
    Self->SendAutomationResponse(RequestingSocket, RequestId, true, TEXT("Config created"), Result);
    return true;
}

// Implements the "configure_mass_entity" action.
bool HandleConfigureMassEntity(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    const auto Fail = [&](const FString& Message, const TCHAR* Code)
    {
        Self->SendAutomationError(RequestingSocket, RequestId, Message, Code);
        return true;
    };
    const FString ConfigPath = GetJsonStringField(Payload, TEXT("configPath"));
    const FString ParentConfigPath = GetJsonStringField(Payload, TEXT("parentConfigPath"), TEXT(""));
    const FString TraitClassName = GetJsonStringField(Payload, TEXT("traitClass"));
    if (ConfigPath.IsEmpty())
    {
        return Fail(TEXT("configPath is required"), TEXT("INVALID_PARAMS"));
    }

    // Nothing to apply means nothing changes, and that must not read as
    // "configured". properties{...} lands on the config's trait objects.
    const TSharedPtr<FJsonObject>* PropertiesPtr = nullptr;
    const bool bHasProperties = Payload->TryGetObjectField(TEXT("properties"), PropertiesPtr)
        && PropertiesPtr && PropertiesPtr->IsValid() && (*PropertiesPtr)->Values.Num() > 0;
    if (ParentConfigPath.IsEmpty() && !bHasProperties && TraitClassName.IsEmpty())
    {
        return Fail(TEXT("Nothing to set: send traitClass (adds the trait when the config has none of it), properties{...} or parentConfigPath."), TEXT("INVALID_ARGUMENT"));
    }
    FMassConfigFields Fields;
    if (!Fields.Resolve())
    {
        return Fail(MassIsOff, TEXT("MASS_PLUGIN_NOT_ENABLED"));
    }
    UClass* TraitClass = TraitClassName.IsEmpty() ? nullptr : ResolveClassByName(TraitClassName);
    if (!TraitClassName.IsEmpty() && (!TraitClass || !TraitClass->IsChildOf(Fields.Trait->PropertyClass) || TraitClass->HasAnyClassFlags(CLASS_Abstract)))
    {
        return Fail(FString::Printf(TEXT("traitClass %s is not a Mass trait class that loads "
            "(a UMassEntityTraitBase subclass, such as MassMovementTrait). Nothing was changed."), *TraitClassName), TEXT("INVALID_ARGUMENT"));
    }

    UObject* ConfigAsset = Fields.Load(ConfigPath);
    if (!ConfigAsset)
    {
        return Fail(FString::Printf(TEXT("MassEntityConfigAsset not found: %s"), *ConfigPath), TEXT("NOT_FOUND"));
    }

    TArray<FString> Applied;
    TArray<FString> Failed;

    if (!ParentConfigPath.IsEmpty())
    {
        UObject* ParentConfig = Fields.Load(ParentConfigPath);
        if (!ParentConfig)
        {
            return Fail(FString::Printf(TEXT("Parent MassEntityConfigAsset not found: %s"), *ParentConfigPath), TEXT("NOT_FOUND"));
        }
        // A config made its own ancestor was accepted, and gathering its traits then walks the loop.
        int32 Depth = 0;
        for (UObject* Ancestor = ParentConfig; Ancestor && Depth < 64; Ancestor = Fields.ParentOf(*Ancestor), ++Depth)
        {
            if (Ancestor == ConfigAsset)
            {
                const FString Why = ParentConfig == ConfigAsset ? FString(TEXT("parentConfigPath names the config itself"))
                    : FString::Printf(TEXT("%s already derives from %s"), *ParentConfigPath, *ConfigPath);
                return Fail(FString::Printf(TEXT("%s; a config cannot be its own parent or ancestor. Nothing was changed."), *Why), TEXT("INVALID_ARGUMENT"));
            }
        }
        ConfigAsset->Modify();
        Fields.Parent->SetObjectPropertyValue(Fields.ValueIn(*Fields.Parent, *ConfigAsset), ParentConfig);
        Applied.Add(TEXT("parentConfigPath"));
    }

    // A traitClass the config has no trait of is added: a new config starts with none, and nothing could add one.
    const bool bTraitAdded = TraitClass && !Fields.TraitsOf(*ConfigAsset).ContainsByPredicate([TraitClass](const UObject* Trait)
        { return Trait && Trait->GetClass() == TraitClass; });
    if (bTraitAdded)
    {
        ConfigAsset->Modify();
        FScriptArrayHelper List(Fields.Traits, Fields.ValueIn(*Fields.Traits, *ConfigAsset));
        Fields.Trait->SetObjectPropertyValue(List.GetRawPtr(List.AddValue()), NewObject<UObject>(ConfigAsset, TraitClass, NAME_None, RF_Transactional));
        Applied.Add(TEXT("traitClass"));
    }

    // properties{...} go onto a trait: the one traitIndex/traitClass names, or the first trait that declares any of the
    // supplied names. Properties a trait added here does not take are listed in failed; the add itself stands.
    const TArray<UObject*> Traits = Fields.TraitsOf(*ConfigAsset);
    TArray<FString> TraitNames;
    for (const UObject* Trait : Traits)
    {
        TraitNames.Add(Trait ? Trait->GetClass()->GetName() : TEXT("None"));
    }
    FString TraitName = bTraitAdded ? TraitClass->GetName() : FString();
    if (bHasProperties)
    {
        const int32 TraitIndex = static_cast<int32>(GetJsonNumberField(Payload, TEXT("traitIndex"), -1));
        for (int32 Index = 0; Index < Traits.Num(); ++Index)
        {
            UObject* Trait = Traits[Index];
            if (!Trait || !(TraitIndex >= 0 ? Index == TraitIndex : (!TraitClass || Trait->GetClass() == TraitClass)))
            {
                continue;
            }
            const int32 Before = Applied.Num();
            Trait->Modify();
            ApplyAIJsonProperties(Trait->GetClass(), Trait, *PropertiesPtr, Applied, Failed);
            if (Applied.Num() > Before)
            {
                TraitName = TraitNames[Index];
                break;
            }
        }
        if (TraitName.IsEmpty())
        {
            return Fail(FString::Printf(TEXT("No trait on %s accepted the supplied properties (traits: %s)%s"), *ConfigPath,
                Traits.Num() > 0 ? *FString::Join(TraitNames, TEXT(", ")) : TEXT("none"),
                Failed.Num() > 0 ? *(TEXT("; failed: ") + FString::Join(Failed, TEXT("; "))) : TEXT("")), TEXT("PROPERTY_NOT_FOUND"));
        }
    }

    ConfigAsset->MarkPackageDirty();
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("configPath"), ConfigPath);
    Result->SetNumberField(TEXT("traitCount"), Traits.Num());
    Result->SetBoolField(TEXT("traitAdded"), bTraitAdded);
    Result->SetArrayField(TEXT("traits"), McpHandlerUtils::ToJsonStringArray(TraitNames));
    Result->SetArrayField(TEXT("applied"), McpHandlerUtils::ToJsonStringArray(Applied));
    Result->SetArrayField(TEXT("failed"), McpHandlerUtils::ToJsonStringArray(Failed));
    if (!TraitName.IsEmpty())
    {
        Result->SetStringField(TEXT("trait"), TraitName);
    }
    Result->SetBoolField(TEXT("saved"), McpSafeAssetSave(ConfigAsset));
    McpHandlerUtils::AddVerification(Result, ConfigAsset);
    Result->SetStringField(TEXT("message"), FString::Printf(TEXT("Mass entity config updated: %d field(s) applied"), Applied.Num()));
    Self->SendAutomationResponse(RequestingSocket, RequestId, true, TEXT("Mass entity config updated"), Result);
    return true;
}
}
