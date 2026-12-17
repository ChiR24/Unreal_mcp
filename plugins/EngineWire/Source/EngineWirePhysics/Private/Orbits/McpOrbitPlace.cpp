// Copyright (c) 2025 EngineWire Contributors
//
// compile_orbits' director (McpOrbitSpec.h). Before anything is written: which director and which Blueprint
// (McpPhysicsDirector::PlanDirector: reused when it runs that Blueprint, replaced when it runs another, refused when the
// name is another actor's), and that no other placed orbit director already moves one of the bodies (nor one the
// editor has not loaded refers to it). Then, after the Blueprint was written and saved, the level as one undo step:
// the director placed, set to the class defaults just written, handed the bodies and the centre and stamped with the
// build, each body set Movable where its orbit starts, and what the director then holds read back.

#include "Orbits/McpOrbitDirector.h"
#include "Orbits/McpOrbitSpec.h"

#include "Components/SceneComponent.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "GameFramework/Actor.h"

namespace McpOrbit
{
namespace
{
/** False with Why when one of Spec's bodies is already in the body list of a placed orbit director other than Mine (the
 *  one this compile reuses or replaces): both would move it every tick in Play, the last to tick winning, and each one's
 *  audit would prove motion the game does not show. Directors in every loaded level count, hidden sublevels too; one
 *  the caller may not see is counted, never named. An orbit director the editor has not loaded that refers to a body
 *  refuses too, since what World Partition keeps of it does not say whether the body is one it moves or its centre. */
bool OrbitBodiesFree(UWorld& World, const FSpec& Spec, const AActor* Mine, FString& Why)
{
    for (TActorIterator<AActor> It(&World, AActor::StaticClass(), EActorIteratorFlags::SkipPendingKill); It; ++It)
    {
        if (!IsValid(*It) || *It == Mine || !IsOrbitDirector(*It->GetClass()))
        {
            continue;
        }
        for (const UObject* Moved : McpRecipeSteps::FVars(*It->GetClass(), *It).Objects(Vars::Bodies))
        {
            const AActor* Body = Cast<AActor>(Moved);
            if (!Body || !Spec.Actors.Contains(Body))
            {
                continue;
            }
            const FString Label = Body->GetActorLabel();
            Why = McpCapabilityPrincipal::ActiveRequestPermitsObject(*It)
                ? FString::Printf(TEXT("%s is already one of the bodies the orbit director %s moves: two directors would both move it every tick in Play, the last "
                                       "to tick winning. Leave it out, compile it with that director (actorName %s), or delete %s first. Nothing was written."),
                                  *Label, *It->GetActorLabel(), *It->GetActorLabel(), *It->GetActorLabel())
                : FString::Printf(TEXT("%s is already one of the bodies an orbit director outside the paths this caller may see moves: two directors would both "
                                       "move it every tick in Play, the last to tick winning. Leave it out. Nothing was written."),
                                  *Label);
            return false;
        }
    }
    for (const AActor* Body : Spec.Actors)
    {
        // an unloaded director's descriptor names the actors it refers to, its bodies and its centre alike
        FString Unloaded;
        if (Body && McpPhysicsDirector::UnloadedReferrer(World, *Body, [](const UClass& Class, const TArray<FName>&) { return IsOrbitDirector(Class); }, Unloaded))
        {
            const FString Label = Body->GetActorLabel();
            const FString Director = Unloaded.IsEmpty() ? FString(TEXT("an orbit director outside the paths this caller may see")) : TEXT("the orbit director ") + Unloaded;
            const FString Next = Unloaded.IsEmpty() ? FString(TEXT("Leave it out")) : FString::Printf(TEXT("Load %s and compile again, or leave it out"), *Unloaded);
            Why = FString::Printf(TEXT("%s is a body or the centre of %s, in a part of the level the editor has not loaded (a World Partition region or data layer), "
                                       "and what the editor keeps of an unloaded actor names the actors it refers to, not which. Were it a body, two directors would "
                                       "both move it every tick in Play. %s. Nothing was written."),
                                  *Label, *Director, *Next);
            return false;
        }
    }
    return true;
}

void SetOrbitActors(AActor& Director, const TArray<AActor*>& Bodies, AActor* Centre)
{
    if (const FArrayProperty* Array = CastField<FArrayProperty>(Director.GetClass()->FindPropertyByName(Vars::Bodies)))
    {
        const FObjectPropertyBase* Inner = CastField<FObjectPropertyBase>(Array->Inner);
        FScriptArrayHelper Helper(Array, Array->ContainerPtrToValuePtr<void>(&Director));
        Helper.Resize(Bodies.Num());
        for (int32 Index = 0; Inner && Index < Bodies.Num(); ++Index)
        {
            Inner->SetObjectPropertyValue(Helper.GetRawPtr(Index), Bodies[Index]);
        }
    }
    if (const FObjectPropertyBase* Slot = CastField<FObjectPropertyBase>(Director.GetClass()->FindPropertyByName(Vars::Centre)))
    {
        Slot->SetObjectPropertyValue_InContainer(&Director, Centre);
    }
}

/** The system just written as the class defaults, over any value the placed director kept from before. */
void ResetOrbitDefaults(AActor& Director)
{
    const UObject* Defaults = Director.GetClass()->GetDefaultObject();
    for (const TCHAR* Name : {Vars::CentreAt, Vars::TimeScale, Vars::CentreRadius, Vars::KeepOut, Vars::Radii, Vars::Clock, Vars::Parent, Vars::A, Vars::E,
                              Vars::B, Vars::N, Vars::M0, Vars::Px, Vars::Py, Vars::Pz, Vars::Qx, Vars::Qy, Vars::Qz})
    {
        if (const FProperty* Prop = Director.GetClass()->FindPropertyByName(Name))
        {
            Prop->CopyCompleteValue_InContainer(&Director, Defaults);
        }
    }
}
} // namespace

bool PlanOrbitDirector(UWorld& World, const TSharedPtr<FJsonObject>& Payload, const FSpec& Spec, McpPhysicsDirector::FDirectorPlan& Out, FString& Why,
                       FString& Code)
{
    McpPhysicsDirector::FDirectorAsk Ask;
    Ask.Name = GetJsonStringField(Payload, TEXT("actorName"));
    Ask.Name = !Ask.Name.IsEmpty() ? Ask.Name : Spec.System.Centre.IsEmpty() ? FString(TEXT("Orbits")) : Spec.System.Centre + TEXT("_Orbits");
    Ask.GivenPath = GetJsonStringField(Payload, TEXT("blueprintPath"));
    Ask.Root = BlueprintRoot;
    Ask.Role = Role;
    // any orbit director answering to the name is this compile's to reuse or replace, whatever Blueprint it runs
    Ask.IsKind = [](const AActor& Actor) { return IsOrbitDirector(*Actor.GetClass()); };
    if (!McpPhysicsDirector::PlanDirector(World, Ask, Out, Why, Code))
    {
        return false;
    }
    if (!OrbitBodiesFree(World, Spec, Out.Existing.Get(), Why))
    {
        Code = TEXT("BODY_IN_USE");
        return false;
    }
    return true;
}

AActor* PlaceSystem(UWorld& World, const McpPhysicsDirector::FDirectorPlan& Plan, UClass* Class, const FSpec& Spec, FSystem& Held,
                    const TSharedPtr<FJsonObject>& Report, FString& Why, FString& Code)
{
    FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Orbits")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
    const TV3<double>& C = Spec.System.CentreAt;
    AActor* Director = McpPhysicsDirector::PlaceDirector(World, Plan, Class, FTransform(FVector(C.X, C.Y, C.Z)));
    if (!Director)
    {
        Transaction.TakeBack();
        Why = TEXT("the director could not be placed"), Code = TEXT("SPAWN_FAILED");
        return nullptr;
    }
    Director->Modify();
    ResetOrbitDefaults(*Director);
    SetOrbitActors(*Director, Spec.Actors, Spec.Centre);
    McpPhysicsDirector::StampLevelBuild(*Director, Vars::Build);
    Director->MarkPackageDirty();
    const TArray<TV3<double>> Start = Positions(Spec.System, 0.0);
    for (int32 Index = 0; Index < Spec.Actors.Num(); ++Index)
    {
        AActor* Body = Spec.Actors[Index];
        Body->Modify();
        if (USceneComponent* Root = Body->GetRootComponent())
        {
            Root->Modify();
            Root->SetMobility(EComponentMobility::Movable);
        }
        const TV3<double> At = Spec.System.CentreAt + Start[Index];
        Body->SetActorLocation(FVector(At.X, At.Y, At.Z), false, nullptr, ETeleportType::TeleportPhysics);
    }
    FString Unread;
    if (!ReadDirector(*Director, Held, Unread, Code) || !SameSystem(Held, Spec.System))
    {
        // what was written does not read back as the system asked for: a fault of this action, never a verdict
        Transaction.TakeBack();
        Why = FString::Printf(TEXT("the placed director does not read back as the system asked for (%s)"), Unread.IsEmpty() ? TEXT("other values") : *Unread);
        Code = TEXT("READBACK_FAILED");
        return nullptr;
    }
    Transaction.DescribeInto(Report);
    return Director;
}
} // namespace McpOrbit
