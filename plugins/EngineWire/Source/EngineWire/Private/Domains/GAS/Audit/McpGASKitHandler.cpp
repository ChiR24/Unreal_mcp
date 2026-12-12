// Copyright (c) 2025 EngineWire Contributors
//
// manage_gas audit_gas (T051): the gameplay abilities and effects under path (Blueprints), read into McpGASKit.

#include "Domains/GAS/McpGASActionRouting.h"

#include "Abilities/GameplayAbility.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Domains/GAS/Audit/McpGASKitReader.h"
#include "Engine/Blueprint.h"
#include "Foundation/Data/McpTableFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsHeldAssets.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"
#include "GameplayEffect.h"
#include "HAL/PlatformTime.h"
#include "Misc/PackageName.h"

namespace McpGASHandlers
{
namespace
{
constexpr int32 MaxBlueprints = 2000;

// The classes of the Blueprints under Root that derive from Base, at most MaxBlueprints of them (bTruncated when more
// do). Each is matched by its native parent as the registry records it, so only the matching Blueprints are loaded and
// the cap counts only them; a path-restricted caller reads only those it may see (the path is /Game when omitted).
TArray<UClass*> BlueprintClasses(const FString& Root, const UClass* Base, bool& bTruncated)
{
    FARFilter Filter;
    Filter.PackagePaths.Add(FName(*Root));
    Filter.bRecursivePaths = true;
    MCP_AR_FILTER_ADD_CLASS(Filter, UBlueprint::StaticClass());
    TArray<FAssetData> Assets;
    McpHandlerUtils::GetHeldAssets(FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get(), Filter, Assets);
    TArray<UClass*> Out;
    for (const FAssetData& Asset : Assets)
    {
        const FString Parent = Asset.GetTagValueRef<FString>(FBlueprintTags::NativeParentClassPath);
        const UClass* Native = Parent.IsEmpty() ? nullptr : FindObject<UClass>(nullptr, *FPackageName::ExportTextPathToObjectPath(Parent));
        if (!Native || !Native->IsChildOf(Base))
        {
            continue;
        }
        if (Out.Num() == MaxBlueprints)
        {
            bTruncated = true;
            break;
        }
        const UBlueprint* Blueprint = Cast<UBlueprint>(Asset.GetAsset());
        UClass* Class = Blueprint ? Blueprint->GeneratedClass.Get() : nullptr;
        if (Class && Class->IsChildOf(Base) && !Class->HasAnyClassFlags(CLASS_Abstract))
        {
            Out.Add(Class);
        }
    }
    return Out;
}

void Numbers(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, TMap<FString, double>& Out)
{
    const TSharedPtr<FJsonObject>* Object = nullptr;
    if (Payload->TryGetObjectField(Field, Object) && Object)
    {
        for (const auto& Pair : (*Object)->Values)
        {
            double Value = 0.0;
            if (Pair.Value.IsValid() && Pair.Value->TryGetNumber(Value))
            {
                Out.Add(FString(Pair.Key), Value);
            }
        }
    }
}
} // namespace

bool HandleGASAudit(const FGASRequestContext& Context, const FString& SubAction)
{
    if (SubAction != TEXT("audit_gas"))
    {
        return false;
    }
    const double Began = FPlatformTime::Seconds();
    const TSharedPtr<FJsonObject>& Payload = Context.Payload;
    McpGASKitReader::FOptions Options;
    const FString Health = McpTableFields::GetText(Payload, TEXT("healthAttribute"));
    const FString Damage = McpTableFields::GetText(Payload, TEXT("damageAttribute"));
    Options.Health = Health.IsEmpty() ? Options.Health : Health;
    Options.Damage = Damage.IsEmpty() ? Options.Damage : Damage;

    McpGASKit::FProblem Problem;
    bool bTruncated = false;
    const TArray<UClass*> Abilities = BlueprintClasses(Context.Path, UGameplayAbility::StaticClass(), bTruncated);
    if (Abilities.Num() == 0)
    {
        Context.Subsystem->SendAutomationError(Context.RequestingSocket, Context.RequestId,
            FString::Printf(TEXT("No Gameplay Ability Blueprint under %s."), *Context.Path), TEXT("NOT_FOUND"));
        return true;
    }
    for (const UClass* Effect : BlueprintClasses(Context.Path, UGameplayEffect::StaticClass(), bTruncated))
    {
        for (const FString& Tag : McpGASKitReader::GrantedTags(*Effect->GetDefaultObject<UGameplayEffect>()))
        {
            Problem.Granted.AddUnique(Tag);
        }
    }
    Problem.Granted.Append(McpHandlerUtils::GetStringArrayField(Payload, TEXT("startTags")));
    McpGASKitReader::ReadAttributes(Problem);
    TMap<FString, double> CastTimes;
    Numbers(Payload, TEXT("castTimes"), CastTimes);
    for (const UClass* Class : Abilities)
    {
        McpGASKit::FAbility& Ability = Problem.Abilities.Add_GetRef(McpGASKitReader::ReadAbility(*Class->GetDefaultObject<UGameplayAbility>(), Options));
        const double* Cast = CastTimes.Find(Ability.Name);
        Ability.CastTime = Cast ? *Cast : 0.0;
    }
    Numbers(Payload, TEXT("regen"), Problem.Regen);
    TMap<FString, double> Pools;
    Numbers(Payload, TEXT("pools"), Pools);
    Problem.Pool.Append(Pools);
    Payload->TryGetNumberField(TEXT("fightSeconds"), Problem.FightSeconds);
    Payload->TryGetNumberField(TEXT("globalCooldown"), Problem.GlobalCooldown);
    const double* HealthPool = Problem.Pool.Find(Options.Health);
    Problem.TargetHealth = HealthPool ? *HealthPool : 0.0;
    Payload->TryGetNumberField(TEXT("targetHealth"), Problem.TargetHealth);

    const McpGASKit::FResult Result = McpGASKit::Audit(Problem);
    if (!Result.Error.IsEmpty())
    {
        Context.Subsystem->SendAutomationError(Context.RequestingSocket, Context.RequestId, Result.Error, TEXT("INTERNAL_ERROR"));
        return true;
    }
    TArray<TSharedPtr<FJsonValue>> Rows;
    int32 Defects = 0;
    for (const McpGASKit::FIssue& Issue : Result.Issues)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("kind"), Issue.Kind);
        Row->SetBoolField(TEXT("defect"), McpGASKit::IsDefect(Issue.Kind));
        Row->SetStringField(TEXT("ability"), Problem.Abilities[Issue.Ability].Name);
        Row->SetStringField(TEXT("detail"), Issue.Detail);
        Defects += McpGASKit::IsDefect(Issue.Kind) ? 1 : 0;
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    TArray<TSharedPtr<FJsonValue>> Kit;
    for (int32 Index = 0; Index < Problem.Abilities.Num(); ++Index)
    {
        const McpGASKit::FAbility& Ability = Problem.Abilities[Index];
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("ability"), Ability.Name);
        Row->SetNumberField(TEXT("damage"), Ability.Damage);
        Row->SetBoolField(TEXT("damageKnown"), Ability.bDamageKnown);
        Row->SetNumberField(TEXT("cooldown"), Ability.CooldownPolicy == TEXT("duration") ? Ability.Cooldown : 0.0);
        Row->SetNumberField(TEXT("perSecond"), Result.Rate.IsValidIndex(Index) ? Result.Rate[Index] : 0.0);
        Kit.Add(MakeShared<FJsonValueObject>(Row));
    }
    TSharedPtr<FJsonObject> Out = McpHandlerUtils::CreateResultObject();
    Out->SetStringField(TEXT("verdict"), Defects > 0 ? TEXT("issues") : TEXT("sound"));
    Out->SetArrayField(TEXT("issues"), Rows);
    Out->SetNumberField(TEXT("defects"), Defects);
    Out->SetArrayField(TEXT("abilities"), Kit);
    Out->SetBoolField(TEXT("rotation"), Result.bRotation);
    Out->SetNumberField(TEXT("dps"), Result.Dps);
    Out->SetArrayField(TEXT("limits"), McpHandlerUtils::ToJsonStringArray(Result.Limits));
    Out->SetNumberField(TEXT("targetHealth"), Problem.TargetHealth);
    Out->SetNumberField(TEXT("timeToKill"), Result.TimeToKill);
    Out->SetBoolField(TEXT("truncated"), bTruncated);
    Out->SetNumberField(TEXT("ms"), FMath::RoundToDouble((FPlatformTime::Seconds() - Began) * 1000.0));
    const FString Balance = Result.bRotation
        ? FString::Printf(TEXT(" The best sustained rotation deals %.1f damage a second (bound by %s)%s."), Result.Dps, *FString::Join(Result.Limits, TEXT(", ")),
                          Result.TimeToKill > 0.0 ? *FString::Printf(TEXT(" and kills %.0f health in %.1f s"), Problem.TargetHealth, Result.TimeToKill) : TEXT(""))
        : FString(TEXT(" No ability deals damage it can be credited with, so there is no rotation."));
    const FString Cut = bTruncated ? FString::Printf(TEXT(" Only the first %d ability and %d effect Blueprints were read: give a narrower path."), MaxBlueprints, MaxBlueprints)
                                   : FString();
    const FString Message = FString::Printf(TEXT("%d issue(s) and %d note(s) over %d abilities.%s%s"), Defects, Result.Issues.Num() - Defects, Problem.Abilities.Num(), *Balance, *Cut);
    Context.Subsystem->SendAutomationResponse(Context.RequestingSocket, Context.RequestId, true, Message, Out);
    return true;
}
} // namespace McpGASHandlers
