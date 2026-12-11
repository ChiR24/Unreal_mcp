#include "Domains/GAS/McpGASAbilitySetArrays.h"
#include "Domains/GAS/McpGASEffectClassResolve.h"
#include "Domains/GAS/McpGASPayloadFields.h"
#include "Domains/GAS/McpGASRequestContext.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Safety/McpSafeOperations.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpScopedEditorTransaction.h"

#include "Abilities/GameplayAbility.h"
#include "Dom/JsonValue.h"
#include "Engine/Blueprint.h"
#include "Kismet2/BlueprintEditorUtils.h"

namespace McpGASHandlers
{
bool HandleGASAbilitySets(const FGASRequestContext& Context, const FString& SubAction)
{
    UEngineWireSubsystem* Bridge = Context.Subsystem;
    const FString& RequestId = Context.RequestId;
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket = Context.RequestingSocket;
    const TSharedPtr<FJsonObject>& Payload = Context.Payload;

    if (SubAction == TEXT("add_ability"))
    {
        FString SetPath = GetJsonStringField(Payload, TEXT("setPath"));
        if (SetPath.IsEmpty())
        {
            Bridge->SendAutomationError(RequestingSocket, RequestId, TEXT("Missing setPath"), TEXT("INVALID_ARGUMENT"));
            return true;
        }

        FString AbilityPath = GetJsonStringField(Payload, TEXT("abilityPath"));
        if (AbilityPath.IsEmpty())
        {
            AbilityPath = GetJsonStringField(Payload, TEXT("abilityClass"));
        }
        if (AbilityPath.IsEmpty())
        {
            Bridge->SendAutomationError(RequestingSocket, RequestId, TEXT("Missing abilityPath or abilityClass"), TEXT("INVALID_ARGUMENT"));
            return true;
        }

        // The set is either the DataAsset Blueprint create_ability_set makes
        // (abilities live on its CDO) or a DataAsset instance of a native set
        // class (abilities live on the asset itself).
        UObject* SetAsset = LoadObject<UObject>(nullptr, *SetPath);
        if (!SetAsset)
        {
            Bridge->SendAutomationError(RequestingSocket, RequestId,
                FString::Printf(TEXT("Ability set not found: %s"), *SetPath), TEXT("NOT_FOUND"));
            return true;
        }

        UClass* AbilityClass = ResolveGASClass(AbilityPath, UGameplayAbility::StaticClass());
        if (!AbilityClass)
        {
            Bridge->SendAutomationError(RequestingSocket, RequestId,
                FString::Printf(TEXT("Invalid ability class: %s"), *AbilityPath), TEXT("INVALID_CLASS"));
            return true;
        }

        UBlueprint* SetBlueprint = Cast<UBlueprint>(SetAsset);
        UObject* Container = SetAsset;
        UStruct* ContainerType = SetAsset->GetClass();
        if (SetBlueprint)
        {
            if (!SetBlueprint->GeneratedClass)
            {
                McpSafeCompileBlueprint(SetBlueprint);
            }
            if (!SetBlueprint->GeneratedClass)
            {
                Bridge->SendAutomationError(RequestingSocket, RequestId,
                    FString::Printf(TEXT("Ability set Blueprint has no generated class: %s"), *SetPath), TEXT("COMPILE_FAILED"));
                return true;
            }
            Container = SetBlueprint->GeneratedClass->GetDefaultObject();
            ContainerType = SetBlueprint->GeneratedClass;
        }

        TArray<FString> ArrayNames;
        FGASAbilityArrayTarget Target = FindAbilityArrayTarget(ContainerType, AbilityClass, ArrayNames);
        // A freshly authored set may not have been compiled since its
        // GrantedAbilities variable was added; compile once and look again.
        if (!Target.IsValid() && SetBlueprint && McpSafeCompileBlueprint(SetBlueprint) && SetBlueprint->GeneratedClass)
        {
            Container = SetBlueprint->GeneratedClass->GetDefaultObject();
            ContainerType = SetBlueprint->GeneratedClass;
            ArrayNames.Reset();
            Target = FindAbilityArrayTarget(ContainerType, AbilityClass, ArrayNames);
        }
        if (!Target.IsValid() || !Container)
        {
            Bridge->SendAutomationError(RequestingSocket, RequestId,
                FString::Printf(TEXT("No class array on %s accepts %s. Array properties: [%s]"),
                    *ContainerType->GetName(), *AbilityClass->GetName(),
                    ArrayNames.Num() > 0 ? *FString::Join(ArrayNames, TEXT(", ")) : TEXT("none")),
                TEXT("PROPERTY_NOT_FOUND"));
            return true;
        }

        // The array lives on the set asset or its CDO. The gate gives the asset RF_Transactional as an asset editor
        // does; a Blueprint's CDO is created without it, so it is given it here. A set whose Modify() does not reach
        // the undo buffer is refused unchanged. A class already in the set changes nothing and opens no step.
        TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
        bool bAlreadyPresent = HasAbilityClass(Container, Target, AbilityClass);
        int32 AbilityCount = 0;
        if (bAlreadyPresent)
        {
            AbilityCount = AppendAbilityClass(Container, Target, AbilityClass, bAlreadyPresent);
        }
        else
        {
            if (SetBlueprint)
            {
                Container->SetFlags(RF_Transactional);
            }
            FMcpScopedEditorTransaction Step(FText::FromString(TEXT("Add Ability To Set")), EMcpMutationDurability::EditorStateOnly, {Container});
            if (!Step.IsRecordingUndo())
            {
                Bridge->SendAutomationError(RequestingSocket, RequestId, Step.GetRefusalDetail(), Step.GetRefusalCode());
                return true;
            }
            AbilityCount = AppendAbilityClass(Container, Target, AbilityClass, bAlreadyPresent);
            if (SetBlueprint)
            {
                FBlueprintEditorUtils::MarkBlueprintAsModified(SetBlueprint);
            }
            SetAsset->MarkPackageDirty();
            Step.DescribeInto(Result);
        } // the step closes before the save
        // A set that could not be written answered "Ability added to set", with only saved false to tell.
        if (!McpSafeAssetSave(SetAsset))
        {
            Bridge->SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("%s is in the set in this editor session, "
                "but %s could NOT be written to disk (file may be read-only or held by source control)."),
                *AbilityClass->GetName(), *SetPath), TEXT("SAVE_FAILED"));
            return true;
        }

        Result->SetStringField(TEXT("setPath"), SetPath);
        Result->SetStringField(TEXT("abilityPath"), AbilityPath);
        Result->SetStringField(TEXT("abilityClass"), AbilityClass->GetName());
        Result->SetStringField(TEXT("abilityClassPath"), AbilityClass->GetPathName());
        Result->SetStringField(TEXT("propertyName"), Target.Describe());
        Result->SetNumberField(TEXT("abilityCount"), AbilityCount);
        Result->SetBoolField(TEXT("added"), !bAlreadyPresent);
        Result->SetBoolField(TEXT("alreadyPresent"), bAlreadyPresent);
        Result->SetBoolField(TEXT("saved"), true);

        Bridge->SendAutomationResponse(RequestingSocket, RequestId, true,
            bAlreadyPresent ? TEXT("Ability already present in set") : TEXT("Ability added to set"), Result);
        return true;
    }

    return false;
}
}
