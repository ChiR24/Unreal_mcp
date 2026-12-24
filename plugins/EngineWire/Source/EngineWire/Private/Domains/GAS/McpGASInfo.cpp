#include "Domains/GAS/McpGASAbilityReflect.h"
#include "Domains/GAS/McpGASPayloadFields.h"
#include "Domains/GAS/McpGASRequestContext.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "AttributeSet.h"
#include "Engine/Blueprint.h"
#include "GameplayCueNotify_Actor.h"
#include "GameplayCueNotify_Static.h"
#include "GameplayEffect.h"

namespace McpGASHandlers
{
bool HandleGASInfo(const FGASRequestContext& Context, const FString& SubAction)
{
    UEngineWireSubsystem* Bridge = Context.Subsystem;
    const FString& RequestId = Context.RequestId;
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket = Context.RequestingSocket;
    const FString& AssetPath = Context.AssetPath;

    if (SubAction == TEXT("get_gas_info"))
    {
        if (AssetPath.IsEmpty())
        {
            Bridge->SendAutomationError(RequestingSocket, RequestId, TEXT("Missing assetPath."), TEXT("INVALID_ARGUMENT"));
            return true;
        }

        UObject* Asset = LoadObject<UObject>(nullptr, *AssetPath);
        if (!Asset)
        {
            Bridge->SendAutomationError(RequestingSocket, RequestId,
                FString::Printf(TEXT("Asset not found: %s"), *AssetPath), TEXT("NOT_FOUND"));
            return true;
        }

        TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
        Result->SetStringField(TEXT("assetPath"), AssetPath);
        Result->SetStringField(TEXT("assetName"), Asset->GetName());
        Result->SetStringField(TEXT("class"), Asset->GetClass()->GetName());

        if (UBlueprint* Blueprint = Cast<UBlueprint>(Asset))
        {
            Result->SetStringField(TEXT("type"), TEXT("Blueprint"));
            if (Blueprint->GeneratedClass)
            {
                Result->SetStringField(TEXT("generatedClass"), Blueprint->GeneratedClass->GetName());

                UClass* ParentClass = Blueprint->ParentClass;
                if (ParentClass)
                {
                    Result->SetStringField(TEXT("parentClass"), ParentClass->GetName());

                    if (ParentClass->IsChildOf(UGameplayAbility::StaticClass()))
                    {
                        Result->SetStringField(TEXT("gasType"), TEXT("GameplayAbility"));

                        UGameplayAbility* AbilityCDO = Cast<UGameplayAbility>(
                            Blueprint->GeneratedClass->GetDefaultObject());
                        if (AbilityCDO)
                        {
                            // Use reflection to read protected InstancingPolicy and NetExecutionPolicy
                            // Use string literals - GET_MEMBER_NAME_CHECKED doesn't work for protected members
                            TEnumAsByte<EGameplayAbilityInstancingPolicy::Type> InstPolicy;
                            TEnumAsByte<EGameplayAbilityNetExecutionPolicy::Type> NetPolicy;

                            // The contract declares these policies as enum names; emitting the
                            // raw numbers made every get_gas_info fail OUTPUT_SCHEMA_VIOLATION.
                            Result->SetStringField(TEXT("instancingPolicy"),
                                GetAbilityPropertyValue(AbilityCDO, FName(TEXT("InstancingPolicy")), InstPolicy)
                                    ? McpEnumName(InstPolicy.GetValue()) : FString(TEXT("Unknown")));
                            Result->SetStringField(TEXT("netExecutionPolicy"),
                                GetAbilityPropertyValue(AbilityCDO, FName(TEXT("NetExecutionPolicy")), NetPolicy)
                                    ? McpEnumName(NetPolicy.GetValue()) : FString(TEXT("Unknown")));
                        }
                    }
                    else if (ParentClass->IsChildOf(UGameplayEffect::StaticClass()))
                    {
                        Result->SetStringField(TEXT("gasType"), TEXT("GameplayEffect"));

                        UGameplayEffect* EffectCDO = Cast<UGameplayEffect>(
                            Blueprint->GeneratedClass->GetDefaultObject());
                        if (EffectCDO)
                        {
                            Result->SetStringField(TEXT("durationPolicy"), McpEnumName(EffectCDO->DurationPolicy));
                            // The duration and period create_gameplay_effect and set_effect_duration write: without them a
                            // caller could read that an effect lasts but not how long.
                            float Duration = 0.0f;
                            if (EffectCDO->DurationPolicy == EGameplayEffectDurationType::HasDuration &&
                                EffectCDO->DurationMagnitude.GetStaticMagnitudeIfPossible(0.0f, Duration))
                            {
                                Result->SetNumberField(TEXT("duration"), Duration);
                            }
                            const float Period = EffectCDO->Period.GetValueAtLevel(0.0f);
                            if (Period > 0.0f)
                            {
                                Result->SetNumberField(TEXT("period"), Period);
                            }
                            // StackingType is deprecated on 5.7+ and GetStackingType() is not exported.
                            PRAGMA_DISABLE_DEPRECATION_WARNINGS
                            Result->SetStringField(TEXT("stackingType"), McpEnumName(EffectCDO->StackingType));
                            PRAGMA_ENABLE_DEPRECATION_WARNINGS
                            Result->SetNumberField(TEXT("modifierCount"), EffectCDO->Modifiers.Num());
                            Result->SetNumberField(TEXT("cueCount"), EffectCDO->GameplayCues.Num());
                        }
                    }
                    else if (ParentClass->IsChildOf(UAttributeSet::StaticClass()))
                    {
                        Result->SetStringField(TEXT("gasType"), TEXT("AttributeSet"));
                    }
                    else if (ParentClass->IsChildOf(UGameplayCueNotify_Static::StaticClass()))
                    {
                        Result->SetStringField(TEXT("gasType"), TEXT("GameplayCueNotify_Static"));
                    }
                    else if (ParentClass->IsChildOf(AGameplayCueNotify_Actor::StaticClass()))
                    {
                        Result->SetStringField(TEXT("gasType"), TEXT("GameplayCueNotify_Actor"));
                    }
                }
            }
        }

        if (!Result->HasField(TEXT("gasType"))) // answered as read, with nothing read
        {
            Bridge->SendAutomationError(RequestingSocket, RequestId,
                FString::Printf(TEXT("%s is a %s, no gameplay ability, effect, attribute set or cue."), *AssetPath,
                    *GetJsonStringField(Result, TEXT("parentClass"), Asset->GetClass()->GetName())), TEXT("INVALID_ARGUMENT"));
            return true;
        }
        Bridge->SendAutomationResponse(RequestingSocket, RequestId, true, TEXT("GAS info retrieved"), Result);
        return true;
    }

    return false;
}
}
