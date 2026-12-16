#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/GAS/McpGASAbilityReflect.h"
#include "Domains/GAS/McpGASEffectNotes.h"
#include "Domains/GAS/McpGASPayloadFields.h"
#include "Domains/GAS/McpGASRequestContext.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Dom/JsonValue.h"
#include "Engine/Blueprint.h"
#include "GameplayEffect.h"
#include "Kismet2/BlueprintEditorUtils.h"
#if MCP_HAS_GE_GRANTED_TAGS
#include "GameplayEffectComponents/ImmunityGameplayEffectComponent.h"
#include "GameplayEffectComponents/TargetTagRequirementsGameplayEffectComponent.h"
#include "GameplayEffectComponents/TargetTagsGameplayEffectComponent.h"
#endif

namespace McpGASHandlers
{
bool HandleGASEffectsStackingTags(const FGASRequestContext& Context, const FString& SubAction)
{
    UEngineWireSubsystem* Bridge = Context.Subsystem;
    const FString& RequestId = Context.RequestId;
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket = Context.RequestingSocket;
    const TSharedPtr<FJsonObject>& Payload = Context.Payload;
    const FString& BlueprintPath = Context.BlueprintPath;

    if (SubAction == TEXT("set_effect_stacking"))
    {
        if (!RequireGASBlueprintPath(Context))
        {
            return true;
        }

        UBlueprint* Blueprint = nullptr;
        UGameplayEffect* EffectCDO = LoadGASBlueprintCDO<UGameplayEffect>(Context, Blueprint, TEXT("GameplayEffect"));
        if (!EffectCDO)
        {
            return true;
        }

        const FString StackingType = GetJsonStringField(Payload, TEXT("stackingType"));
        const FString StackDurationRefreshPolicy = GetJsonStringField(Payload, TEXT("stackDurationRefreshPolicy"));
        const FString StackPeriodResetPolicy = GetJsonStringField(Payload, TEXT("stackPeriodResetPolicy"));
        const FString StackExpirationPolicy = GetJsonStringField(Payload, TEXT("stackExpirationPolicy"));

        // Parse every policy into scratch first, then write: an unknown value used to be skipped while it
        // was echoed back as applied. StackingType is deprecated on 5.7+ but is still the field that holds it.
        PRAGMA_DISABLE_DEPRECATION_WARNINGS
        auto NewStackingType = EffectCDO->StackingType;
        PRAGMA_ENABLE_DEPRECATION_WARNINGS
        auto NewRefresh = EffectCDO->StackDurationRefreshPolicy;
        auto NewReset = EffectCDO->StackPeriodResetPolicy;
        auto NewExpiration = EffectCDO->StackExpirationPolicy;
        TArray<FString> Invalid;
        if (!StackingType.IsEmpty() && !McpParseEnum(StackingType, NewStackingType)) { Invalid.Add(TEXT("stackingType=") + StackingType); }
        if (!StackDurationRefreshPolicy.IsEmpty() && !McpParseEnum(StackDurationRefreshPolicy, NewRefresh)) { Invalid.Add(TEXT("stackDurationRefreshPolicy=") + StackDurationRefreshPolicy); }
        if (!StackPeriodResetPolicy.IsEmpty() && !McpParseEnum(StackPeriodResetPolicy, NewReset)) { Invalid.Add(TEXT("stackPeriodResetPolicy=") + StackPeriodResetPolicy); }
        if (!StackExpirationPolicy.IsEmpty() && !McpParseEnum(StackExpirationPolicy, NewExpiration)) { Invalid.Add(TEXT("stackExpirationPolicy=") + StackExpirationPolicy); }
        if (Invalid.Num() > 0)
        {
            Bridge->SendAutomationError(RequestingSocket, RequestId,
                FString::Printf(TEXT("Unknown stacking values: %s. Nothing was changed."), *FString::Join(Invalid, TEXT(", "))), TEXT("INVALID_ARGUMENT"));
            return true;
        }
        // Modify() before the CDO writes marks the package dirty; the effect's class
        // defaults are not transactional, so no undo entry is recorded, and the change journal skips default objects.
        FMcpOwnTransaction Step(FText::FromString(TEXT("Set Effect Stacking")));
        EffectCDO->Modify();
        PRAGMA_DISABLE_DEPRECATION_WARNINGS
        EffectCDO->StackingType = NewStackingType;
        PRAGMA_ENABLE_DEPRECATION_WARNINGS
        EffectCDO->StackDurationRefreshPolicy = NewRefresh;
        EffectCDO->StackPeriodResetPolicy = NewReset;
        EffectCDO->StackExpirationPolicy = NewExpiration;
        // An omitted stackLimitCount leaves the current limit (it used to reset to 1).
        double StackLimitValue = 0.0;
        if (Payload->TryGetNumberField(TEXT("stackLimitCount"), StackLimitValue))
        {
            EffectCDO->StackLimitCount = FMath::Max(0, static_cast<int32>(StackLimitValue));
        }
        const int32 StackLimit = EffectCDO->StackLimitCount;
        Step.Keep();

        if (!CommitGASBlueprintEdit(Context, Blueprint, TEXT("Stacking")))
        {
            return true;
        }

        TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
        Result->SetStringField(TEXT("blueprintPath"), BlueprintPath);
        Result->SetStringField(TEXT("stackingType"), McpEnumName(NewStackingType));
        Result->SetNumberField(TEXT("stackLimit"), StackLimit);
        if (!StackDurationRefreshPolicy.IsEmpty()) Result->SetStringField(TEXT("stackDurationRefreshPolicy"), StackDurationRefreshPolicy);
        if (!StackPeriodResetPolicy.IsEmpty()) Result->SetStringField(TEXT("stackPeriodResetPolicy"), StackPeriodResetPolicy);
        if (!StackExpirationPolicy.IsEmpty()) Result->SetStringField(TEXT("stackExpirationPolicy"), StackExpirationPolicy);
        // Read off the compiled class: what these settings do in play together with the others the effect holds.
        const UGameplayEffect* Compiled = Blueprint->GeneratedClass ? Cast<UGameplayEffect>(Blueprint->GeneratedClass->GetDefaultObject()) : nullptr;
        const FString Note = Compiled ? ApplicationExecutionNote(*Compiled) : FString();
        if (!Note.IsEmpty())
        {
            Result->SetStringField(TEXT("note"), Note);
        }
        Bridge->SendAutomationResponse(RequestingSocket, RequestId, true, TEXT("Stacking set"), Result);
        return true;
    }

    // set_effect_tags
    if (SubAction == TEXT("set_effect_tags"))
    {
        if (!RequireGASBlueprintPath(Context))
        {
            return true;
        }

        UBlueprint* Blueprint = nullptr;
        UGameplayEffect* EffectCDO = LoadGASBlueprintCDO<UGameplayEffect>(Context, Blueprint, TEXT("GameplayEffect"));
        if (!EffectCDO)
        {
            return true;
        }

        // Resolve every tag before writing any: an unregistered tag used to be skipped while the call still
        // answered "Effect tags set" (the defect set_ability_tags already refuses).
        TArray<FString> Unresolved;
        for (const TCHAR* Field : { TEXT("grantedTags"), TEXT("applicationRequiredTags"), TEXT("removalTags"), TEXT("immunityTags") })
        {
            const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
            if (Payload->TryGetArrayField(Field, Values) && Values)
            {
                for (const TSharedPtr<FJsonValue>& Value : *Values)
                {
                    if (!GetOrRequestTag(Value->AsString()).IsValid()) { Unresolved.Add(Value->AsString()); }
                }
            }
        }
        if (Unresolved.Num() > 0)
        {
            Bridge->SendAutomationError(RequestingSocket, RequestId,
                FString::Printf(TEXT("Gameplay tag(s) not registered in this project: %s. Register them with manage_gas register_gameplay_tags first, then retry. Nothing was changed."),
                    *FString::Join(Unresolved, TEXT(", "))),
                TEXT("GAMEPLAY_TAG_NOT_REGISTERED"));
            return true;
        }

        // An instant effect grants nothing (it is never active), and from 5.3 its compile fails on granted tags.
        const TArray<TSharedPtr<FJsonValue>>* Granted = nullptr;
        if (Payload->TryGetArrayField(TEXT("grantedTags"), Granted) && Granted && !Granted->IsEmpty()
            && EffectCDO->DurationPolicy == EGameplayEffectDurationType::Instant)
        {
            Bridge->SendAutomationError(RequestingSocket, RequestId, TEXT("The effect is Instant, and an instant effect grants no "
                "tags (it is never active on the target): make it HasDuration or Infinite with set_effect_duration first. "
                "Nothing was changed."), TEXT("INSTANT_EFFECT_GRANTS_NO_TAGS"));
            return true;
        }

        // Each tag array into where the effect reads it (grantedTags are echoed back as tagsAdded).
        // The CDO is Modify()'d before each write (and, from 5.3, the tag component too), which marks the package dirty;
        // the class defaults are not transactional (no undo entry) and the change journal skips default objects.
        FMcpOwnTransaction Step(FText::FromString(TEXT("Set Effect Tags")));
        const auto AddTags = [&Payload, EffectCDO](const TCHAR* Field, TFunctionRef<void(const FGameplayTagContainer&)> Add)
        {
            TArray<FString> Added;
            FGameplayTagContainer Tags;
            const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
            if (Payload->TryGetArrayField(Field, Values) && Values)
            {
                for (const TSharedPtr<FJsonValue>& Value : *Values)
                {
                    Tags.AddTag(GetOrRequestTag(Value->AsString()));
                    Added.Add(Value->AsString());
                }
            }
            if (!Tags.IsEmpty())
            {
                EffectCDO->Modify();
                Add(Tags);
            }
            return Added;
        };
#if MCP_HAS_GE_GRANTED_TAGS
        // From 5.3 an effect reads its tags from its components. The old fields are only the upgrade path for effects
        // saved before, cleared on save, so tags written there were lost. Written as the effect editor writes them.
        const TArray<FString> TagsAdded = AddTags(TEXT("grantedTags"), [EffectCDO](const FGameplayTagContainer& Tags)
        {
            UTargetTagsGameplayEffectComponent& Granted = EffectCDO->FindOrAddComponent<UTargetTagsGameplayEffectComponent>();
            Granted.Modify();
            FInheritedTagContainer Changes = Granted.GetConfiguredTargetTagChanges();
            for (const FGameplayTag& Tag : Tags) { Changes.AddTag(Tag); }
            Granted.SetAndApplyTargetTagChanges(Changes);
        });
        AddTags(TEXT("applicationRequiredTags"), [EffectCDO](const FGameplayTagContainer& Tags)
        {
            UTargetTagRequirementsGameplayEffectComponent& Requirements = EffectCDO->FindOrAddComponent<UTargetTagRequirementsGameplayEffectComponent>();
            Requirements.Modify();
            Requirements.ApplicationTagRequirements.RequireTags.AppendTags(Tags);
        });
        AddTags(TEXT("removalTags"), [EffectCDO](const FGameplayTagContainer& Tags)
        {
            UTargetTagRequirementsGameplayEffectComponent& Requirements = EffectCDO->FindOrAddComponent<UTargetTagRequirementsGameplayEffectComponent>();
            Requirements.Modify();
            Requirements.RemovalTagRequirements.RequireTags.AppendTags(Tags);
        });
        // Immune to effects whose source has all of them, as the old GrantedApplicationImmunityTags.RequireTags meant.
        AddTags(TEXT("immunityTags"), [EffectCDO](const FGameplayTagContainer& Tags)
        {
            // A query for the same tags is not added twice: a repeat call states the same immunity.
            FGameplayEffectQuery Query;
            Query.SourceTagQuery = FGameplayTagQuery::MakeQuery_MatchAllTags(Tags);
            UImmunityGameplayEffectComponent& Immunity = EffectCDO->FindOrAddComponent<UImmunityGameplayEffectComponent>();
            Immunity.Modify();
            TArray<FGameplayEffectQuery>& Queries = Immunity.ImmunityQueries;
            if (!Queries.ContainsByPredicate([&Query](const FGameplayEffectQuery& Had) { return Had.SourceTagQuery == Query.SourceTagQuery; }))
            {
                Queries.Add(MoveTemp(Query));
            }
        });
#else
        const TArray<FString> TagsAdded = AddTags(TEXT("grantedTags"),
            [EffectCDO](const FGameplayTagContainer& Tags) { for (const FGameplayTag& Tag : Tags) { EffectCDO->InheritableOwnedTagsContainer.AddTag(Tag); } });
        AddTags(TEXT("applicationRequiredTags"),
            [EffectCDO](const FGameplayTagContainer& Tags) { EffectCDO->ApplicationTagRequirements.RequireTags.AppendTags(Tags); });
        AddTags(TEXT("removalTags"),
            [EffectCDO](const FGameplayTagContainer& Tags) { EffectCDO->RemovalTagRequirements.RequireTags.AppendTags(Tags); });
        AddTags(TEXT("immunityTags"),
            [EffectCDO](const FGameplayTagContainer& Tags) { EffectCDO->GrantedApplicationImmunityTags.RequireTags.AppendTags(Tags); });
#endif
        Step.Keep();

        if (!CommitGASBlueprintEdit(Context, Blueprint, TEXT("Effect tags")))
        {
            return true;
        }

        TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
        Result->SetStringField(TEXT("blueprintPath"), BlueprintPath);
        TArray<TSharedPtr<FJsonValue>> TagsJsonArray = McpHandlerUtils::ToJsonStringArray(TagsAdded);
        Result->SetArrayField(TEXT("tagsAdded"), TagsJsonArray);
        Bridge->SendAutomationResponse(RequestingSocket, RequestId, true, TEXT("Effect tags set"), Result);
        return true;
    }

    return false;
}
}
