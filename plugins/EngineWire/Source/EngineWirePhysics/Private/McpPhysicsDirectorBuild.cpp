// Copyright (c) 2025 EngineWire Contributors
//
// A compile's build on both sides of the level's undo step (McpPhysicsDirector.h): the class's <Prefix>Build, the
// placed director's <Prefix>LevelBuild, and the check BeginPlay runs on them.

#include "McpPhysicsDirector.h"

#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"
#include "GameFramework/Actor.h"
#include "Misc/Guid.h"

namespace McpPhysicsDirector
{
namespace
{
FString BuildVar(const TCHAR* Prefix) { return FString(Prefix) + TEXT("Build"); }
FString LevelBuildVar(const TCHAR* Prefix) { return FString(Prefix) + TEXT("LevelBuild"); }

/** Object's string variable Name; false when it has none. */
bool BuildRead(const UClass& Class, const void* Object, const FString& Name, FString& Out)
{
    const FStrProperty* Prop = CastField<FStrProperty>(Class.FindPropertyByName(*Name));
    if (!Prop)
    {
        return false;
    }
    Out = Prop->GetPropertyValue_InContainer(Object);
    return true;
}
} // namespace

void AddBuildVariables(TArray<TSharedPtr<FJsonValue>>& Variables, const TCHAR* Prefix, const FString& Category)
{
    // a new id each compile: two compiles of the same numbers are still two level steps an undo tells apart. Not
    // editable per placed copy, so before each construction script the engine sets a copy's back to the class's
    // (AActor::ResetPropertiesForConstruction): a placed director always holds its class's id.
    Variables.Add(McpRecipeSteps::Variable(BuildVar(Prefix), TEXT("String"), FGuid::NewGuid().ToString(EGuidFormats::Digits), false, Category));
    // the level's value, so editable per placed copy: the engine keeps such a value through a construction script (a
    // recompile, a move in the editor, the level opened again) where it would set any other back to the class's. No
    // default: the class's stays empty, so a level step's value is never the class's.
    Variables.Add(McpRecipeSteps::Variable(LevelBuildVar(Prefix), TEXT("String"), FString(), true, Category));
}

void AddBuildCheck(McpRecipeSteps::FWriter& W, const TCHAR* Prefix, const FString& Message)
{
    const FString Same = W.Pure(TEXT("EqualEqual_StrStr"), McpRecipeSteps::StringLib, {{TEXT("A"), W.Get(BuildVar(Prefix))}, {TEXT("B"), W.Get(LevelBuildVar(Prefix))}});
    const FString Else = W.If(Same);
    const TArray<FString> Then = W.Open;
    W.Open = {Else};
    W.Call(TEXT("PrintString"), McpRecipeSteps::SystemLib,
           {{TEXT("InString"), Message}, {TEXT("TextColor"), TEXT("(R=1.000000,G=0.200000,B=0.100000,A=1.000000)")}, {TEXT("Duration"), TEXT("30.0")}});
    W.Call(TEXT("SetActorTickEnabled"), TEXT("/Script/Engine.Actor"), {{TEXT("bEnabled"), TEXT("false")}});
    W.Open = Then;
}

void StampLevelBuild(AActor& Director, const TCHAR* Prefix)
{
    const UClass& Class = *Director.GetClass();
    FString Build;
    const FStrProperty* Level = CastField<FStrProperty>(Class.FindPropertyByName(*LevelBuildVar(Prefix)));
    if (Level && BuildRead(Class, Class.GetDefaultObject(), BuildVar(Prefix), Build))
    {
        Level->SetPropertyValue_InContainer(&Director, Build);
    }
}

FString LevelBuild(const AActor& Director, const TCHAR* Prefix)
{
    FString Held;
    BuildRead(*Director.GetClass(), &Director, LevelBuildVar(Prefix), Held);
    return Held;
}

bool LevelHoldsBuild(const AActor& Director, const TCHAR* Prefix, FString& Why)
{
    const UClass& Class = *Director.GetClass();
    FString Build;
    if (!BuildRead(Class, Class.GetDefaultObject(), BuildVar(Prefix), Build))
    {
        return true;
    }
    if (LevelBuild(Director, Prefix) == Build)
    {
        return true;
    }
    Why = FString::Printf(TEXT("%s's Blueprint holds another compile than the level does (the level's step of that compile was undone, or the level was not saved "
                               "after it), so in Play it prints so and does nothing. Compile it again."),
                          *Director.GetActorLabel());
    return false;
}
} // namespace McpPhysicsDirector
