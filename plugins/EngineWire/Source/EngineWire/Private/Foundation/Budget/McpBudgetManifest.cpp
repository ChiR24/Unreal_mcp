// Copyright (c) 2025 EngineWire Contributors
//
// The budget manifest's grammar (McpBudgetManifest.h): read strictly, so a misspelt budget is an error, not a budget
// that silently never applies. The written form and the resolution are in McpBudgetManifestWrite.cpp.

#include "Foundation/Budget/McpBudgetManifest.h"

#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace McpBudgetManifest
{
namespace
{
constexpr int32 PlatformNameMax = 64;

// A platform name as a project would write one: Windows, Android, Mobile_Low, Steam Deck.
bool IsPlatformName(const FString& Name)
{
    if (Name.IsEmpty() || Name.Len() > PlatformNameMax)
    {
        return false;
    }
    for (const TCHAR Char : Name)
    {
        if (!FChar::IsAlnum(Char) && Char != TEXT('_') && Char != TEXT('-') && Char != TEXT(' '))
        {
            return false;
        }
    }
    return true;
}

void ReadBudgets(const TSharedPtr<FJsonObject>& Json, const FString& Where, FBudgets& Out, TArray<FString>& OutErrors)
{
    for (const auto& Pair : Json->Values)
    {
        const FString Key(*Pair.Key);
        const FFieldSpec* Field = FindField(Key);
        if (!Field)
        {
            OutErrors.Add(FString::Printf(TEXT("%s.%s: not a budget (budgets are %s)"), *Where, *Key, *[]() {
                TArray<FString> Names;
                for (const FFieldSpec& Spec : Fields())
                {
                    Names.Add(Spec.Name);
                }
                return FString::Join(Names, TEXT(", "));
            }()));
            continue;
        }
        double Value = 0.0;
        const FString Problem = CheckValue(*Field, Pair.Value, Value);
        if (!Problem.IsEmpty())
        {
            OutErrors.Add(FString::Printf(TEXT("%s.%s: %s"), *Where, *Key, *Problem));
            continue;
        }
        Out.Add(Key, Value);
    }
}

} // namespace

const TArray<FFieldSpec>& Fields()
{
    static const TArray<FFieldSpec> Specs = {
        {TEXT("frameTimeMs"), 1.0, 1000.0, false, false, TEXT("the longest a frame may take on its busiest thread (game, render, RHI or GPU), in ms")},
        {TEXT("textureMemoryMB"), 1.0, 1048576.0, false, false, TEXT("the memory the loaded level's textures may take at every mip, in MB")},
        {TEXT("texelsPerMetre"), 1.0, 1000000.0, false, false, TEXT("the texel density every material slot aims at, in texels per metre")},
        {TEXT("texelTolerance"), 1.1, 100.0, false, false, TEXT("how many times over or under the target texel density a slot may be")},
        {TEXT("maxTextureSize"), 1.0, 16384.0, true, false, TEXT("the largest side a texture may have, in pixels")},
        {TEXT("maxTrianglesPerMesh"), 1.0, 2147483647.0, true, false, TEXT("the most triangles a mesh that is not Nanite may draw at its first LOD")},
        {TEXT("maxShadowCastingLights"), 0.0, 10000.0, true, false, TEXT("the most movable and stationary lights casting dynamic shadows in the level")},
        {TEXT("allowNanite"), 0.0, 1.0, false, true, TEXT("whether the platform draws Nanite meshes")},
        {TEXT("meshMemoryMB"), 1.0, 1048576.0, false, false, TEXT("the memory the loaded level's static and skeletal meshes may take, in MB")},
        {TEXT("audioMemoryMB"), 1.0, 1048576.0, false, false, TEXT("the memory the sounds on the loaded level's audio components may take, in MB")},
        {TEXT("assetMemoryMB"), 1.0, 1048576.0, false, false, TEXT("the memory the loaded level's textures, meshes and sounds may take together, in MB")},
        {TEXT("maxDrawCalls"), 1.0, 10000000.0, true, false, TEXT("the most mesh draw calls the loaded level may make before culling")},
        {TEXT("maxTrianglesPerView"), 1.0, 2147483647.0, true, false, TEXT("the most triangles one view of the level may draw at the LODs it picks, after culling to its frustum")},
        {TEXT("maxDrawCallsPerView"), 1.0, 10000000.0, true, false, TEXT("the most mesh draw calls one view of the level may make, after culling to its frustum")},
        {TEXT("allowLumen"), 0.0, 1.0, false, true, TEXT("whether the platform renders Lumen global illumination and reflections")},
        {TEXT("allowVirtualShadowMaps"), 0.0, 1.0, false, true, TEXT("whether the platform renders virtual shadow maps")},
        {TEXT("maxFoliageCullDistanceCm"), 100.0, 10000000.0, false, false, TEXT("the farthest a foliage type in use may draw, in cm (one never culled is over)")},
        {TEXT("maxFoliageInstances"), 0.0, 2147483647.0, true, false, TEXT("the most foliage instances the loaded level may hold")},
    };
    return Specs;
}

const FFieldSpec* FindField(const FString& Name)
{
    return Fields().FindByPredicate([&Name](const FFieldSpec& Field) { return Name.Equals(Field.Name, ESearchCase::CaseSensitive); });
}

// The shortest decimal that reads back as Value: 16.67 stays 16.67 where %.17g would write 16.670000000000002.
FString ShortestNumber(double Value)
{
    for (int32 Digits = 1; Digits <= 17; ++Digits)
    {
        const FString Text = FString::Printf(TEXT("%.*g"), Digits, Value);
        if (FCString::Atod(*Text) == Value && !Text.Contains(TEXT("e"))) // 1000, not 1e+03
        {
            return Text;
        }
    }
    return FString::Printf(TEXT("%.17g"), Value);
}

FString CheckValue(const FFieldSpec& Field, const TSharedPtr<FJsonValue>& Value, double& OutValue)
{
    if (Field.bBool)
    {
        bool bValue = false;
        if (!Value.IsValid() || Value->Type != EJson::Boolean || !Value->TryGetBool(bValue))
        {
            return TEXT("must be true or false");
        }
        OutValue = bValue ? 1.0 : 0.0;
        return FString();
    }
    const FString Range = FString::Printf(TEXT("must be %s from %s to %s (%s)"), Field.bInteger ? TEXT("a whole number") : TEXT("a number"),
                                          *ShortestNumber(Field.Min), *ShortestNumber(Field.Max), Field.Meaning);
    if (!Value.IsValid() || Value->Type != EJson::Number)
    {
        return Range;
    }
    const double Number = Value->AsNumber();
    if (!(Number >= Field.Min && Number <= Field.Max) || (Field.bInteger && Number != FMath::RoundToDouble(Number)))
    {
        return Range;
    }
    OutValue = Number;
    return FString();
}

bool Parse(const FString& Text, FManifest& Out, TArray<FString>& OutErrors)
{
    TSharedPtr<FJsonObject> Json;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json) || !Json.IsValid())
    {
        OutErrors.Add(TEXT("the file is not a JSON object"));
        return false;
    }
    return FromJson(Json, Out, OutErrors);
}

bool FromJson(const TSharedPtr<FJsonObject>& Json, FManifest& Out, TArray<FString>& OutErrors)
{
    const int32 Before = OutErrors.Num();
    for (const auto& Pair : Json->Values)
    {
        const FString Key(*Pair.Key);
        const TSharedPtr<FJsonObject>* Object = nullptr;
        if (Key == TEXT("$schema"))
        {
            continue;
        }
        if (Key == TEXT("version"))
        {
            const double Number = Pair.Value.IsValid() && Pair.Value->Type == EJson::Number ? Pair.Value->AsNumber() : -1.0;
            if (Number != FMath::RoundToDouble(Number) || Number < 1.0)
            {
                OutErrors.Add(TEXT("version: must be a whole number, 1 or more"));
            }
            else if (Number > Version)
            {
                OutErrors.Add(FString::Printf(TEXT("version: %d is newer than this EngineWire reads (%d): update the plugin"), int32(Number), Version));
            }
        }
        else if (Key == TEXT("defaultPlatform"))
        {
            if (!Pair.Value.IsValid() || Pair.Value->Type != EJson::String || !IsPlatformName(Pair.Value->AsString()))
            {
                OutErrors.Add(TEXT("defaultPlatform: must be the name of a platform under platforms"));
            }
            else
            {
                Out.DefaultPlatform = Pair.Value->AsString();
            }
        }
        else if (Key == TEXT("budgets"))
        {
            if (!Pair.Value.IsValid() || !Pair.Value->TryGetObject(Object) || !Object)
            {
                OutErrors.Add(TEXT("budgets: must be an object of budgets"));
                continue;
            }
            ReadBudgets(*Object, TEXT("budgets"), Out.Budgets, OutErrors);
        }
        else if (Key == TEXT("platforms"))
        {
            if (!Pair.Value.IsValid() || !Pair.Value->TryGetObject(Object) || !Object)
            {
                OutErrors.Add(TEXT("platforms: must be an object of platform names, each holding budgets"));
                continue;
            }
            for (const auto& Platform : (*Object)->Values)
            {
                const FString Name(*Platform.Key);
                const TSharedPtr<FJsonObject>* Budgets = nullptr;
                if (!IsPlatformName(Name))
                {
                    OutErrors.Add(FString::Printf(TEXT("platforms.%s: a platform name is 1 to %d letters, digits, spaces, _ or -"), *Name, PlatformNameMax));
                }
                else if (!Platform.Value.IsValid() || !Platform.Value->TryGetObject(Budgets) || !Budgets)
                {
                    OutErrors.Add(FString::Printf(TEXT("platforms.%s: must be an object of budgets"), *Name));
                }
                else
                {
                    ReadBudgets(*Budgets, TEXT("platforms.") + Name, Out.Platforms.FindOrAdd(Name), OutErrors);
                }
            }
        }
        else
        {
            OutErrors.Add(FString::Printf(TEXT("%s: not a manifest key (the keys are version, defaultPlatform, budgets and platforms)"), *Key));
        }
    }
    if (!Out.DefaultPlatform.IsEmpty() && !Out.Platforms.Contains(Out.DefaultPlatform))
    {
        OutErrors.Add(FString::Printf(TEXT("defaultPlatform: %s is not under platforms"), *Out.DefaultPlatform));
    }
    return OutErrors.Num() == Before;
}

} // namespace McpBudgetManifest
