#include "Domains/GAS/McpGASAbilityReflect.h"
#include "Domains/GAS/McpGASPayloadFields.h"
#include "Domains/GAS/McpGASRequestContext.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "HAL/IConsoleManager.h"
#include "Kismet2/BlueprintEditorUtils.h"

namespace McpGASHandlers
{
namespace
{
// One policy of the ability: Field (else Default) parsed into TEnum by name, set
// on the default object's protected Property through reflection, committed with a read-back. What names the policy in
// the replies; Allowed lists the values an unknown one is refused with. A class without the property, or a value the
// recompiled class lost, answered "<What> set" all the same; an unknown value became the default while the caller's
// was echoed back as applied. A value that parses to the enumerator named Refused is refused with RefusedWhy before
// anything is written, however the caller spelled it.
template <typename TEnum>
bool SetAbilityPolicy(const FGASRequestContext& Context, const TCHAR* Field, const TCHAR* Default, const TCHAR* Property,
                      const TCHAR* What, const TCHAR* Allowed, const TCHAR* Refused = nullptr, const TCHAR* RefusedWhy = nullptr)
{
    if (!RequireGASBlueprintPath(Context))
    {
        return true;
    }
    const FString Policy = GetJsonStringField(Context.Payload, Field, Default);
    TEnum Value{};
    if (!McpParseEnum(Policy, Value))
    {
        Context.Subsystem->SendAutomationError(Context.RequestingSocket, Context.RequestId,
            FString::Printf(TEXT("Unknown %s '%s'; use %s."), Field, *Policy, Allowed), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    if (Refused && McpEnumName(Value) == Refused)
    {
        Context.Subsystem->SendAutomationError(Context.RequestingSocket, Context.RequestId, RefusedWhy, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    UBlueprint* Blueprint = nullptr;
    UGameplayAbility* AbilityCDO = LoadGASBlueprintCDO<UGameplayAbility>(Context, Blueprint, TEXT("GameplayAbility"));
    if (!AbilityCDO)
    {
        return true;
    }
    const TEnumAsByte<TEnum> Wanted(Value);
    // The value held before, put back if the compile refuses the new one: a refusal left it in the open Blueprint,
    // unsaved, whenever the Blueprint could not simply be read back from disk.
    TEnumAsByte<TEnum> Before{};
    // The write's undo step, closed before the commit's compile: Modify() records only into an open transaction.
    FMcpOwnTransaction Step(FText::FromString(What));
    if (!GetAbilityPropertyValue(AbilityCDO, FName(Property), Before) || !SetAbilityPropertyValue(AbilityCDO, FName(Property), Wanted))
    {
        Context.Subsystem->SendAutomationError(Context.RequestingSocket, Context.RequestId,
            FString::Printf(TEXT("This ability class has no %s property. Nothing was changed."), Property), TEXT("PROPERTY_NOT_FOUND"));
        return true;
    }
    Step.Keep();
    if (!CommitGASBlueprintEdit(Context, Blueprint, What, [&]
        {
            TEnumAsByte<TEnum> Held;
            return ReadCompiledAbilityValue(Blueprint, FName(Property), Held) && Held == Wanted;
        },
        [&]
        {
            // Compiling reinstanced the default object, so the one loaded above may be gone: write the current one.
            UGameplayAbility* Current = Blueprint->GeneratedClass ? Cast<UGameplayAbility>(Blueprint->GeneratedClass->GetDefaultObject()) : nullptr;
            return SetAbilityPropertyValue(Current, FName(Property), Before);
        }))
    {
        return true;
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("blueprintPath"), Context.BlueprintPath);
    Result->SetStringField(Field, McpEnumName(Value));
    Context.Subsystem->SendAutomationResponse(Context.RequestingSocket, Context.RequestId, true, FString::Printf(TEXT("%s set"), What),
                                              Result);
    return true;
}

// Whether this engine still runs NonInstanced abilities. UE 5.5 deprecated the policy: an ability that uses it fails
// data validation, so its Blueprint does not compile, unless the engine's fix-up switch
// AbilitySystem.Fix.AllowNonInstancedAbilities is on. An engine without that switch (before 5.5) takes it as a policy
// like the others.
bool EngineTakesNonInstanced()
{
    const IConsoleVariable* Allow = IConsoleManager::Get().FindConsoleVariable(TEXT("AbilitySystem.Fix.AllowNonInstancedAbilities"));
    return !Allow || Allow->GetInt() != 0;
}
} // namespace

bool HandleGASAbilityPolicies(const FGASRequestContext& Context, const FString& SubAction)
{
    if (SubAction == TEXT("set_activation_policy"))
    {
        return SetAbilityPolicy<EGameplayAbilityNetExecutionPolicy::Type>(Context, TEXT("activationPolicy"), TEXT("LocalPredicted"),
            TEXT("NetExecutionPolicy"), TEXT("Activation policy"), TEXT("LocalOnly, LocalPredicted, ServerOnly or ServerInitiated"));
    }
    if (SubAction == TEXT("set_instancing_policy"))
    {
        // NonInstanced is deprecated on newer engines: matched by its parsed name, so the deprecated enumerator is never
        // named in code. Where the engine refuses it, it is refused before anything is written: it used to be set, fail
        // the compile and stay in the open Blueprint.
        const bool bNonInstanced = EngineTakesNonInstanced();
        return SetAbilityPolicy<EGameplayAbilityInstancingPolicy::Type>(Context, TEXT("instancingPolicy"), TEXT("InstancedPerActor"),
            TEXT("InstancingPolicy"), TEXT("Instancing policy"),
            bNonInstanced ? TEXT("NonInstanced, InstancedPerActor or InstancedPerExecution") : TEXT("InstancedPerActor or InstancedPerExecution"),
            bNonInstanced ? nullptr : TEXT("NonInstanced"),
            TEXT("NonInstanced is deprecated on this engine (UE 5.5 and later): an ability that uses it does not compile unless "
                 "AbilitySystem.Fix.AllowNonInstancedAbilities is on. Use InstancedPerActor (one instance per actor, the "
                 "closest) or InstancedPerExecution. Nothing was changed."));
    }
    return false;
}
}
