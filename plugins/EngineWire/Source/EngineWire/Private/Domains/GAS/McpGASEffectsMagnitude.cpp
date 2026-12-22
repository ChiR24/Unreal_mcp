#include "Domains/GAS/McpGASBPCreation.h"
#include "Domains/GAS/McpGASEffectNotes.h"
#include "Domains/GAS/McpGASPayloadFields.h"
#include "Domains/GAS/McpGASRequestContext.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Safety/McpSafeOperations.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Engine/Blueprint.h"
#include "AttributeSet.h"
#include "GameplayEffect.h"
#include "UObject/UObjectIterator.h"
#include "Kismet2/BlueprintEditorUtils.h"

namespace McpGASHandlers
{
bool HandleGASEffectsMagnitude(const FGASRequestContext& Context, const FString& SubAction)
{
    UEngineWireSubsystem* Bridge = Context.Subsystem;
    const FString& RequestId = Context.RequestId;
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket = Context.RequestingSocket;
    const TSharedPtr<FJsonObject>& Payload = Context.Payload;
    const FString& BlueprintPath = Context.BlueprintPath;

    if (SubAction == TEXT("create_gameplay_effect"))
    {
        // A duration with no durationType was taken as Instant, which has no duration.
        const FString DurationType = GetJsonStringField(Payload, TEXT("durationType"),
            Payload->HasField(TEXT("duration")) ? TEXT("HasDuration") : TEXT("Instant"));
        // Checked before the asset exists: an unknown policy made an Instant effect and answered with the token asked for.
        EGameplayEffectDurationType Policy = EGameplayEffectDurationType::Instant;
        if (!McpParseEnum(DurationType, Policy))
        {
            Bridge->SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("Unsupported durationType '%s'. Expected one "
                "of: Instant, Infinite, HasDuration. Nothing was created."), *DurationType), TEXT("INVALID_ARGUMENT"));
            return true;
        }
        if (Policy == EGameplayEffectDurationType::HasDuration && !Payload->HasField(TEXT("duration"))) // left out, it lasted 0 seconds
        {
            Bridge->SendAutomationError(RequestingSocket, RequestId, TEXT("HasDuration needs duration, in seconds. Nothing was created."), TEXT("INVALID_ARGUMENT"));
            return true;
        }
        bool bReusedExisting = false;
        // A new effect gets its duration policy, and for a non-Instant one the requested duration and
        // period (both used to be dropped, so a "5 s, ticking every second" effect never ticked).
        const TSharedPtr<FJsonObject> Result = CreateGASAsset(Context, UGameplayEffect::StaticClass(), TEXT("GameplayEffect"),
            bReusedExisting, [Policy, &Payload](UBlueprint* Blueprint) {
                UGameplayEffect* EffectCDO = Blueprint->GeneratedClass
                    ? Cast<UGameplayEffect>(Blueprint->GeneratedClass->GetDefaultObject()) : nullptr;
                if (!EffectCDO)
                {
                    return;
                }
                EffectCDO->DurationPolicy = Policy;
                if (Policy == EGameplayEffectDurationType::Instant)
                {
                    return;
                }
                if (Payload->HasField(TEXT("duration")))
                {
                    EffectCDO->DurationMagnitude = FGameplayEffectModifierMagnitude(
                        FScalableFloat(static_cast<float>(GetJsonNumberField(Payload, TEXT("duration"), 0.0))));
                }
                if (Payload->HasField(TEXT("period")))
                {
                    EffectCDO->Period = FScalableFloat(static_cast<float>(GetJsonNumberField(Payload, TEXT("period"), 0.0)));
                }
            });
        if (!Result)
        {
            return true;
        }
        // An effect that already existed is left as it was, so the policy asked for is not what it has.
        if (!bReusedExisting)
        {
            Result->SetStringField(TEXT("durationType"), McpEnumName(Policy));
        }
        Bridge->SendAutomationResponse(RequestingSocket, RequestId, true,
            bReusedExisting ? TEXT("Effect already exists and was left as it is; set_effect_duration changes its duration.")
                            : TEXT("Effect created"), Result);
        return true;
    }

    // set_effect_duration
    if (SubAction == TEXT("set_effect_duration"))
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

        // A type left out is HasDuration when a duration is sent, else the one the effect has: taken as Instant, a call that only set
        // the period or executeOnApplication made a lasting effect Instant, which has neither.
        const bool bDurationSent = Payload->HasField(TEXT("duration"));
        FString DurationType = GetJsonStringField(Payload, TEXT("durationType"),
            bDurationSent ? FString(TEXT("HasDuration")) : McpEnumName(EffectCDO->DurationPolicy));
        float Duration = static_cast<float>(GetJsonNumberField(Payload, TEXT("duration"), 0.0));

        // Resolve the requested policy BEFORE touching the CDO. An unrecognized token used to fall through
        // every branch, leave the previous policy in place, pass a read-back that only checked that SOME
        // policy was present, and report success for a request that changed nothing.
        EGameplayEffectDurationType ExpectedPolicyValue = EGameplayEffectDurationType::Instant;
        if (!McpParseEnum(DurationType, ExpectedPolicyValue))
        {
            Bridge->SendAutomationError(RequestingSocket, RequestId,
                FString::Printf(TEXT("Unsupported durationType '%s'. Expected one of: Instant, Infinite, HasDuration. Nothing was changed."), *DurationType),
                TEXT("INVALID_ARGUMENT"));
            return true;
        }
        const FString ExpectedPolicy = McpEnumName(ExpectedPolicyValue);
        const bool bLasts = ExpectedPolicyValue == EGameplayEffectDurationType::HasDuration;
        if (bLasts && !bDurationSent && EffectCDO->DurationPolicy != EGameplayEffectDurationType::HasDuration)
        {
            Bridge->SendAutomationError(RequestingSocket, RequestId, TEXT("HasDuration needs duration, in seconds. Nothing was changed."), TEXT("INVALID_ARGUMENT"));
            return true;
        }

        // Modify() before the CDO writes marks the package dirty; the effect's class
        // defaults are not transactional, so no undo entry is recorded, and the change journal skips default objects.
        FMcpOwnTransaction Step(FText::FromString(TEXT("Set Effect Duration")));
        EffectCDO->Modify();
        EffectCDO->DurationPolicy = ExpectedPolicyValue;
        if (bLasts && bDurationSent)
        {
            EffectCDO->DurationMagnitude = FGameplayEffectModifierMagnitude(FScalableFloat(Duration));
        }

        // Period had NO write path anywhere in the codebase: create_gameplay_effect reads only
        // durationType, and this handler read only durationType/duration. A "damage over time" effect
        // authored through these tools therefore had Period 0 and never ticked -- it applied once and
        // stopped, which is a different effect from the one the caller asked for. Only meaningful for a
        // non-Instant policy, so it is applied but not invented for Instant.
        const bool bHasPeriod = Payload->HasField(TEXT("period"));
        float Period = static_cast<float>(GetJsonNumberField(Payload, TEXT("period"), 0.0));
        if (bHasPeriod && ExpectedPolicyValue != EGameplayEffectDurationType::Instant)
        {
            EffectCDO->Period = FScalableFloat(Period);
        }
        // Whether a periodic effect also executes as it is applied (the engine's default) or only once a period has
        // passed. A stacking effect whose period resets on application executes again at each one while this is on.
        bool bOnApplication = true;
        const bool bHasOnApplication = Payload->TryGetBoolField(TEXT("executeOnApplication"), bOnApplication)
            && ExpectedPolicyValue != EGameplayEffectDurationType::Instant;
        if (bHasOnApplication)
        {
            EffectCDO->bExecutePeriodicEffectOnApplication = bOnApplication;
        }

        FBlueprintEditorUtils::MarkBlueprintAsModified(Blueprint);
        Step.Keep();
        const bool bCompiled = McpSafeCompileBlueprint(Blueprint);

        // Read back policy AND period from the recompiled CDO rather than echoing the request --
        // periodApplied used to be computed from the request token, which is a prediction, not a
        // measurement. Save only after the read-back agrees.
        FString VerifiedPolicy;
        float VerifiedPeriod = 0.0f;
        float VerifiedDuration = 0.0f;
        bool bDurationReadable = false;
        bool bVerifiedOnApplication = bOnApplication;
        if (UClass* CompiledClass = Blueprint->GeneratedClass)
        {
            if (UGameplayEffect* CompiledCDO = Cast<UGameplayEffect>(CompiledClass->GetDefaultObject()))
            {
                VerifiedPolicy = McpEnumName(CompiledCDO->DurationPolicy);
                VerifiedPeriod = CompiledCDO->Period.GetValueAtLevel(0.0f);
                bDurationReadable = CompiledCDO->DurationMagnitude.GetStaticMagnitudeIfPossible(0.0f, VerifiedDuration);
                bVerifiedOnApplication = CompiledCDO->bExecutePeriodicEffectOnApplication;
            }
        }

        const bool bPeriodVerified = !bHasPeriod || ExpectedPolicyValue == EGameplayEffectDurationType::Instant ||
            FMath::IsNearlyEqual(VerifiedPeriod, Period, KINDA_SMALL_NUMBER);
        // Compare against what was REQUESTED, not merely that something is present: a leftover policy from
        // before this call is non-empty too.
        const bool bPolicyVerified = VerifiedPolicy == ExpectedPolicy;
        const bool bDurationVerified = !bLasts || !bDurationSent ||
            (bDurationReadable && FMath::IsNearlyEqual(VerifiedDuration, Duration, KINDA_SMALL_NUMBER));
        if (!bCompiled || !bPolicyVerified || !bDurationVerified || !bPeriodVerified || (bHasOnApplication && bVerifiedOnApplication != bOnApplication))
        {
            Bridge->SendAutomationError(RequestingSocket, RequestId,
                FString::Printf(TEXT("Duration/period could not be verified on the compiled class%s. The asset was NOT saved."),
                    GASCompileFailureNote(bCompiled)),
                TEXT("DURATION_NOT_APPLIED"));
            return true;
        }

        if (!SaveVerifiedGASBlueprint(Context, Blueprint, TEXT("Duration")))
        {
            return true;
        }

        TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
        Result->SetStringField(TEXT("blueprintPath"), BlueprintPath);
        Result->SetStringField(TEXT("durationType"), VerifiedPolicy);
        if (bLasts && bDurationReadable) // one set by caller, or read off an attribute, has no number here: 0 was answered
        {
            Result->SetNumberField(TEXT("duration"), VerifiedDuration); // read back from the compiled CDO
        }
        else if (!bLasts && bDurationSent) // it was answered as the effect's duration, which it has none of
        {
            McpHandlerUtils::AppendWarning(Result, FString::Printf(TEXT("duration was not set: %s effect has none, only a HasDuration one."),
                ExpectedPolicyValue == EGameplayEffectDurationType::Infinite ? TEXT("an Infinite") : TEXT("an Instant")));
        }
        if (bHasPeriod)
        {
            // Read back from the compiled CDO, not echoed from the request.
            Result->SetNumberField(TEXT("period"), VerifiedPeriod);
            Result->SetBoolField(TEXT("periodApplied"), ExpectedPolicyValue != EGameplayEffectDurationType::Instant && VerifiedPeriod > 0.0f);
        }
        if (VerifiedPeriod > 0.0f && ExpectedPolicyValue != EGameplayEffectDurationType::Instant)
        {
            Result->SetBoolField(TEXT("executeOnApplication"), bVerifiedOnApplication);
        }
        Result->SetStringField(TEXT("durationPolicy"), VerifiedPolicy);
        // Read off the compiled class: what these settings do in play together with the others the effect holds.
        const UGameplayEffect* Compiled = Blueprint->GeneratedClass ? Cast<UGameplayEffect>(Blueprint->GeneratedClass->GetDefaultObject()) : nullptr;
        const FString Note = Compiled ? ApplicationExecutionNote(*Compiled) : FString();
        if (!Note.IsEmpty())
        {
            Result->SetStringField(TEXT("note"), Note);
        }
        Result->SetBoolField(TEXT("verifiedOnCompiledClass"), true);
        Result->SetBoolField(TEXT("savedToDisk"), true);
        Bridge->SendAutomationResponse(RequestingSocket, RequestId, true, TEXT("Duration set"), Result);
        return true;
    }

    return false;
}
}
