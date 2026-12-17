#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/GAS/McpGASAbilityReflect.h"
#include "Domains/GAS/McpGASBPCreation.h"
#include "Domains/GAS/McpGASEffectClassResolve.h"
#include "Domains/GAS/McpGASPayloadFields.h"
#include "Domains/GAS/McpGASRequestContext.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Safety/McpSafeOperations.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Dom/JsonValue.h"
#include "Engine/Blueprint.h"
#include "GameplayEffect.h"
#include "HAL/IConsoleManager.h"
#include "Kismet2/BlueprintEditorUtils.h"

namespace McpGASHandlers
{
bool HandleGASAbilityBasics(const FGASRequestContext& Context, const FString& SubAction)
{
    UEngineWireSubsystem* Bridge = Context.Subsystem;
    const FString& RequestId = Context.RequestId;
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket = Context.RequestingSocket;
    const TSharedPtr<FJsonObject>& Payload = Context.Payload;
    const FString& BlueprintPath = Context.BlueprintPath;

    if (SubAction == TEXT("create_gameplay_ability"))
    {
        bool bReusedExisting = false;
        const TSharedPtr<FJsonObject> Result = CreateGASAsset(Context, UGameplayAbility::StaticClass(), TEXT("GameplayAbility"),
            bReusedExisting, [](UBlueprint*) {});
        if (!Result)
        {
            return true;
        }
        Bridge->SendAutomationResponse(RequestingSocket, RequestId, true,
            bReusedExisting ? TEXT("Ability already exists") : TEXT("Ability created"), Result);
        return true;
    }

    // set_ability_costs / set_ability_cooldown: one GameplayEffect class on the ability CDO.
    const bool bCost = SubAction == TEXT("set_ability_costs");
    if (bCost || SubAction == TEXT("set_ability_cooldown"))
    {
        const TCHAR* PathKey = bCost ? TEXT("costEffectPath") : TEXT("cooldownEffectPath");
        const TCHAR* AssignedKey = bCost ? TEXT("costEffectAssigned") : TEXT("cooldownEffectAssigned");
        const TCHAR* Noun = bCost ? TEXT("Cost") : TEXT("Cooldown");
        if (!RequireGASBlueprintPath(Context))
        {
            return true;
        }
        const FString EffectPath = GetJsonStringField(Payload, PathKey);
        // An empty path used to answer success with nothing assigned.
        if (EffectPath.IsEmpty())
        {
            Bridge->SendAutomationError(RequestingSocket, RequestId,
                FString::Printf(TEXT("Missing %s: pass the GameplayEffect Blueprint to use."), PathKey), TEXT("INVALID_ARGUMENT"));
            return true;
        }

        UBlueprint* Blueprint = nullptr;
        UGameplayAbility* AbilityCDO = LoadGASBlueprintCDO<UGameplayAbility>(Context, Blueprint, TEXT("GameplayAbility"));
        if (!AbilityCDO)
        {
            return true;
        }

        UClass* EffectClass = ResolveGASClass(EffectPath, UGameplayEffect::StaticClass());
        if (!EffectClass)
        {
            Bridge->SendAutomationError(RequestingSocket, RequestId,
                FString::Printf(TEXT("%s GameplayEffect not found or invalid: %s"), Noun, *EffectPath), TEXT("ASSET_NOT_FOUND"));
            return true;
        }
#if MCP_HAS_GE_GRANTED_TAGS
        // The engine fails the ability's compile when its cooldown effect grants no tags (UGameplayAbility::IsDataValid,
        // unless AbilitySystem.WarnCooldownEffectWithoutTags is 0): refused here, before the ability is touched.
        const IConsoleVariable* WarnNoTags = IConsoleManager::Get().FindConsoleVariable(TEXT("AbilitySystem.WarnCooldownEffectWithoutTags"));
        const UGameplayEffect* EffectCDO = EffectClass->GetDefaultObject<UGameplayEffect>();
        if (!bCost && WarnNoTags && WarnNoTags->GetInt() > 0 && EffectCDO && EffectCDO->GetGrantedTags().IsEmpty())
        {
            Bridge->SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("%s grants no tags, and the engine "
                "refuses a cooldown effect that grants none (the cooldown is the tag it grants): give it one with "
                "set_effect_tags grantedTags. Nothing was changed."), *EffectClass->GetName()), TEXT("COOLDOWN_GRANTS_NO_TAGS"));
            return true;
        }
#endif
        // The properties are protected, so they are set by name through reflection.
        const FName ClassProperty(bCost ? TEXT("CostGameplayEffectClass") : TEXT("CooldownGameplayEffectClass"));
        // The write's undo step, closed before the commit's compile: Modify() records only into an open transaction.
        FMcpOwnTransaction Step(FText::FromString(bCost ? TEXT("Set Ability Cost") : TEXT("Set Ability Cooldown")));
        const bool bAssigned = SetAbilityPropertyValue(AbilityCDO, ClassProperty, TSubclassOf<UGameplayEffect>(EffectClass));
        if (!bAssigned)
        {
            Bridge->SendAutomationError(RequestingSocket, RequestId,
                FString::Printf(TEXT("%s GameplayEffect class property could not be written on this ability."), Noun), TEXT("PROPERTY_NOT_FOUND"));
            return true;
        }
        Step.Keep();
        if (!CommitGASBlueprintEdit(Context, Blueprint, bCost ? TEXT("Ability cost") : TEXT("Ability cooldown"), [&]
            {
                TSubclassOf<UGameplayEffect> Held;
                return ReadCompiledAbilityValue(Blueprint, ClassProperty, Held) && Held.Get() == EffectClass;
            }))
        {
            return true;
        }

        TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
        Result->SetStringField(TEXT("blueprintPath"), BlueprintPath);
        Result->SetStringField(PathKey, EffectPath);
        // The class the compiled ability holds, which a redirector or a Blueprint path may spell differently.
        Result->SetStringField(bCost ? TEXT("costEffectClass") : TEXT("cooldownEffectClass"), EffectClass->GetPathName());
        Result->SetBoolField(AssignedKey, true);
        Bridge->SendAutomationResponse(RequestingSocket, RequestId, true,
            bCost ? TEXT("Ability cost set") : TEXT("Ability cooldown set"), Result);
        return true;
    }

    return false;
}
}
