// Copyright (c) 2025 EngineWire Contributors
//
// compile_soil_sinkage's plan (McpSoilDirector.h), every refusal made before the first write: a ground with a mesh at its
// root for the bodies to pass; soilFolder rooted as the material tools root it, with the soil's material there or room
// for it (a material made before is kept); the level the soil is laid in, inside the caller's paths; the director
// (McpPhysicsDirector::PlanDirector: its label, its own Blueprint unless the call names one, never a class that serves
// another actor, and the placed soil director of that label reused, or replaced when it runs another Blueprint); each
// body held up by no other soil director; and every component a body's change to Movable reaches, inside the caller's
// paths.

#include "Soil/McpSoilDirector.h"

#include "Components/PrimitiveComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "Misc/PackageName.h"

namespace McpSoil
{
namespace
{
/** The soil director other than Mine (the one this compile reuses or replaces) whose SoilBodies holds a component of
 *  Body, in any level loaded in World (hidden ones too); null when none. */
const AActor* SoilDriverOf(UWorld& World, const AActor& Body, const AActor* Mine)
{
    for (TActorIterator<AActor> It(&World, AActor::StaticClass(), EActorIteratorFlags::SkipPendingKill); It; ++It)
    {
        AActor* Each = *It;
        const FArrayProperty* Array = IsValid(Each) && Each != Mine && IsSoilDirector(*Each) ? CastField<FArrayProperty>(Each->GetClass()->FindPropertyByName(Vars::Bodies)) : nullptr;
        const FObjectPropertyBase* Inner = Array ? CastField<FObjectPropertyBase>(Array->Inner) : nullptr;
        if (!Inner)
        {
            continue;
        }
        FScriptArrayHelper Items(Array, Array->ContainerPtrToValuePtr<void>(Each));
        for (int32 Index = 0; Index < Items.Num(); ++Index)
        {
            const UActorComponent* Held = Cast<UActorComponent>(Inner->GetObjectPropertyValue(Items.GetRawPtr(Index)));
            if (Held && Held->GetOwner() == &Body)
            {
                return Each;
            }
        }
    }
    return nullptr;
}

/** BODY_IN_USE when another soil director already holds B up (named only when the caller may see it). */
bool SoilBodyFree(UWorld& World, const FBody& B, const AActor* Mine, FString& Why, FString& Code)
{
    const AActor* Driver = SoilDriverOf(World, *B.Actor, Mine);
    if (!Driver)
    {
        return true;
    }
    const FString Body = B.Actor->GetActorLabel();
    Code = TEXT("BODY_IN_USE");
    if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Driver))
    {
        Why = FString::Printf(TEXT("bodies: '%s' is already held up by a soil director in a level outside the paths this caller may see; a second soil would push it too. Nothing was written."), *Body);
        return false;
    }
    const FString Label = Driver->GetActorLabel();
    const FString Suffix = TEXT("_Director");
    const FString Rebuild = Label.EndsWith(Suffix, ESearchCase::CaseSensitive) ? FString::Printf(TEXT("rebuild that soil with actorName %s"), *Label.LeftChop(Suffix.Len()))
                                                                              : FString(TEXT("rebuild that soil with its own actorName"));
    Why = FString::Printf(TEXT("bodies: '%s' is already held up by the soil director %s: a second soil would push it too, so it would rest shallower than either proves. "
                               "Leave it out, %s, or delete %s first. Nothing was written."),
                          *Body, *Label, *Rebuild, *Label);
    return false;
}

/** soilFolder rooted as create_material roots it (so the material is found where it is made), and the material there:
 *  one already made (kept), or room for a new one (McpCheckNewAssetPath: a non-material asset there refuses). */
bool SoilMaterialPlan(UWorld& World, const TSharedPtr<FJsonObject>& Payload, const FSpec& Spec, FSoilPlan& Out, FString& Why, FString& Code)
{
    const FString Given = GetJsonStringField(Payload, TEXT("soilFolder"), TEXT("/Game/Soil/") + FPackageName::GetShortName(World.GetOutermost()->GetName()));
    EMcpPathRejection Reason = EMcpPathRejection::None;
    FText Detail;
    FString Rooted;
    Out.Folder = McpClassifyProjectPath(Given, &Reason, &Detail, &Rooted, false);
    if (Out.Folder.IsEmpty())
    {
        Why = McpDescribePathRejection(TEXT("soilFolder"), Given, Reason, Detail, Rooted) + TEXT(" Nothing was written.");
        Code = Reason == EMcpPathRejection::OutsideCallerPaths ? TEXT("PATH_NOT_PERMITTED") : TEXT("INVALID_PATH");
        return false;
    }
    Out.MaterialPath = Out.Folder / SoilMaterialName(Spec.Soil.Name);
    if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(Out.MaterialPath))
    {
        Why = FString::Printf(TEXT("soilFolder: %s lies outside the paths this caller may write; nothing was written."), *Out.MaterialPath), Code = TEXT("PATH_NOT_PERMITTED");
        return false;
    }
    if (SoilMaterialAt(Out.MaterialPath) || McpCheckNewAssetPath(Out.MaterialPath, Why, Code))
    {
        Why.Reset(), Code.Reset();
        return true;
    }
    Why = Code == TEXT("ASSET_ALREADY_EXISTS") ? FString::Printf(TEXT("soilFolder: %s already holds an asset that is not a material; give another soilFolder. Nothing was written."), *Out.MaterialPath)
                                               : TEXT("soilFolder: ") + Why;
    return false;
}

/** PATH_NOT_PERMITTED when making a body Movable would change a component in a level outside the caller's paths. */
bool SoilReachPermitted(const FBody& B, FString& Why, FString& Code)
{
    for (const USceneComponent* Each : MobilityReach(*B.Actor->GetRootComponent()))
    {
        if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Each))
        {
            Why = FString::Printf(TEXT("bodies: '%s' carries an attached component in a level outside the paths this caller may write, which making it Movable would make Movable too; "
                                       "nothing was written."),
                                  *B.Actor->GetActorLabel());
            Code = TEXT("PATH_NOT_PERMITTED");
            return false;
        }
    }
    return true;
}
} // namespace

bool IsSoilDirector(const AActor& Actor)
{
    return Actor.Tags.Contains(FName(Tag)) && CastField<FArrayProperty>(Actor.GetClass()->FindPropertyByName(Vars::Bodies)) != nullptr;
}

bool PlanSoil(UWorld& World, const TSharedPtr<FJsonObject>& Payload, const FSpec& Spec, FSoilPlan& Out, FString& Why, FString& Code)
{
    Out.Prefix = GetJsonStringField(Payload, TEXT("actorName"));
    Out.Prefix = Out.Prefix.IsEmpty() ? FString(TEXT("Soil")) : Out.Prefix;
    if (!Cast<UPrimitiveComponent>(Spec.Ground->GetRootComponent()))
    {
        // each body's pass joins it to the ground's root: the collision the soil stands in for
        Why = FString::Printf(TEXT("ground: '%s' has no mesh at its root for the bodies to pass through (the soil holds them up instead); nothing was written."),
                              *Spec.Ground->GetActorLabel());
        Code = TEXT("INVALID_ARGUMENT");
        return false;
    }
    if (!LoadObject<UStaticMesh>(nullptr, SoilCubePath))
    {
        Why = TEXT("The engine's cube mesh, which the soil's cells and bedrock are made of, does not load; nothing was written."), Code = TEXT("SOIL_LOOK_FAILED");
        return false;
    }
    if (!SoilMaterialPlan(World, Payload, Spec, Out, Why, Code))
    {
        return false;
    }
    // the cells, the bedrock and the passes go in the editor's current level
    if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(World.GetCurrentLevel()))
    {
        Why = TEXT("The level the soil would be laid in (the editor's current level) is outside the paths this caller may write; nothing was written."), Code = TEXT("PATH_NOT_PERMITTED");
        return false;
    }
    McpPhysicsDirector::FDirectorAsk Ask;
    Ask.Name = Out.Prefix + TEXT("_Director");
    Ask.GivenPath = GetJsonStringField(Payload, TEXT("blueprintPath"));
    Ask.Root = TEXT("/Game/Soil");
    Ask.Role = SoilDirectorRole;
    Ask.IsKind = [](const AActor& Each) { return IsSoilDirector(Each); };
    if (!McpPhysicsDirector::PlanDirector(World, Ask, Out.Director, Why, Code))
    {
        return false;
    }
    const FString Package = FPackageName::ObjectPathToPackageName(Out.Director.Path);
    if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(Package))
    {
        Why = FString::Printf(TEXT("%s lies outside the paths this caller may write; nothing was written."), *Package), Code = TEXT("PATH_NOT_PERMITTED");
        return false;
    }
    for (const FBody& B : Spec.Bodies)
    {
        if (!SoilBodyFree(World, B, Out.Director.Existing.Get(), Why, Code) || !SoilReachPermitted(B, Why, Code))
        {
            return false;
        }
    }
    return true;
}
} // namespace McpSoil
