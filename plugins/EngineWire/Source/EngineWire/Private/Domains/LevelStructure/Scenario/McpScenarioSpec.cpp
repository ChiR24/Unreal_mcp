// Copyright (c) 2025 EngineWire Contributors
//
// generate_scenario's language (McpScenario.h): a scenario read from JSON, and scenario files.

#include "Domains/LevelStructure/Scenario/McpScenario.h"

#include "Algo/AllOf.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace McpScenario
{
namespace
{
constexpr int32 MaxObjects = 64;
constexpr double MaxCount = 200.0;
constexpr double MinLattice = 1.0;

FString Dir()
{
    return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("EngineWire"), TEXT("Scenarios"));
}

// A field left out (or null) is Default; one of another JSON type is refused, with why, rather than read as zero.
template <typename T>
bool Read(const TSharedPtr<FJsonObject>& Json, const TCHAR* Field, EJson Type, T (FJsonValue::*As)() const, const T& Default, T& Out, FString& Error)
{
    const TSharedPtr<FJsonValue> Value = Json->TryGetField(Field);
    const bool bGiven = Value.IsValid() && !Value->IsNull();
    if (bGiven && Value->Type != Type)
    {
        Error = FString::Printf(TEXT("%s must be %s."), Field, Type == EJson::Number ? TEXT("a number") : Type == EJson::Boolean ? TEXT("true or false") : TEXT("a string"));
        return false;
    }
    Out = bGiven ? ((*Value).*As)() : Default;
    return true;
}

bool ReadNumber(const TSharedPtr<FJsonObject>& Json, const TCHAR* Field, double Default, double& Out, FString& Error)
{
    return Read(Json, Field, EJson::Number, &FJsonValue::AsNumber, Default, Out, Error);
}

bool ReadBool(const TSharedPtr<FJsonObject>& Json, const TCHAR* Field, bool Default, bool& Out, FString& Error)
{
    return Read(Json, Field, EJson::Boolean, &FJsonValue::AsBool, Default, Out, Error);
}

bool ReadString(const TSharedPtr<FJsonObject>& Json, const TCHAR* Field, const FString& Default, FString& Out, FString& Error)
{
    return Read(Json, Field, EJson::String, &FJsonValue::AsString, Default, Out, Error);
}

// A number is a fixed value, [low, high] a range drawn uniformly; left out, Default.
bool ReadRange(const TSharedPtr<FJsonObject>& Json, const TCHAR* Field, const FRange& Default, FRange& Out, FString& Error)
{
    Out = Default;
    const TSharedPtr<FJsonValue> Value = Json->TryGetField(Field);
    if (!Value.IsValid() || Value->IsNull())
    {
        return true;
    }
    double Number = 0.0;
    if (Value->TryGetNumber(Number))
    {
        Out = {Number, Number};
        return true;
    }
    const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
    if (Value->TryGetArray(Pair) && Pair->Num() == 2 && (*Pair)[0]->TryGetNumber(Out.Min) && (*Pair)[1]->TryGetNumber(Out.Max) && Out.Min <= Out.Max)
    {
        return true;
    }
    Error = FString::Printf(TEXT("%s must be a number or [low, high] with low <= high."), Field);
    return false;
}

// A string or an array of strings: the choices an object draws one of.
TArray<FString> Choices(const TSharedPtr<FJsonObject>& Json, const TCHAR* Field)
{
    TArray<FString> Out;
    FString One;
    const TArray<TSharedPtr<FJsonValue>>* Many = nullptr;
    if (Json->TryGetStringField(Field, One))
    {
        Out.Add(One);
    }
    else if (Json->TryGetArrayField(Field, Many))
    {
        for (const TSharedPtr<FJsonValue>& Item : *Many)
        {
            FString Text;
            if (Item->TryGetString(Text) && !Text.IsEmpty())
            {
                Out.Add(Text);
            }
        }
    }
    return Out;
}

bool ReadPoint(const TSharedPtr<FJsonObject>* Json, const FVector& Default, FVector& Out, FString& Error)
{
    Out = Default;
    return !Json || (ReadNumber(*Json, TEXT("x"), Default.X, Out.X, Error) && ReadNumber(*Json, TEXT("y"), Default.Y, Out.Y, Error) &&
                     ReadNumber(*Json, TEXT("z"), Default.Z, Out.Z, Error));
}

bool ParseObject(const TSharedPtr<FJsonObject>& Json, const FBox& Region, FObject& Out, FString& Error)
{
    if (!ReadString(Json, TEXT("id"), FString(), Out.Id, Error) || !ValidName(Out.Id))
    {
        Error = TEXT("Each object needs an id of letters, digits and underscores.");
        return false;
    }
    Out.Meshes = Choices(Json, TEXT("mesh"));
    Out.Classes = Choices(Json, TEXT("class"));
    if (Out.Meshes.Num() + Out.Classes.Num() == 0 || (Out.Meshes.Num() > 0 && Out.Classes.Num() > 0))
    {
        Error = FString::Printf(TEXT("Object '%s' needs a mesh or a class (one, or a list to choose from), not both."), *Out.Id);
        return false;
    }
    const bool bRead = ReadRange(Json, TEXT("count"), {1.0, 1.0}, Out.Count, Error) && ReadRange(Json, TEXT("x"), {Region.Min.X, Region.Max.X}, Out.X, Error) &&
                       ReadRange(Json, TEXT("y"), {Region.Min.Y, Region.Max.Y}, Out.Y, Error) && ReadRange(Json, TEXT("z"), {Region.Min.Z, Region.Min.Z}, Out.Z, Error) &&
                       ReadRange(Json, TEXT("yaw"), {0.0, 0.0}, Out.Yaw, Error) && ReadRange(Json, TEXT("scale"), {1.0, 1.0}, Out.Scale, Error);
    if (!bRead)
    {
        Error = FString::Printf(TEXT("Object '%s': %s"), *Out.Id, *Error);
        return false;
    }
    if (Out.Count.Min < 0.0 || Out.Count.Max > MaxCount || Out.Scale.Min <= 0.0)
    {
        Error = FString::Printf(TEXT("Object '%s': count must be 0 to %.0f and scale above 0."), *Out.Id, MaxCount);
        return false;
    }
    if (!ReadBool(Json, TEXT("onGround"), true, Out.bOnGround, Error) || !ReadBool(Json, TEXT("mayOverlap"), false, Out.bMayOverlap, Error) ||
        !ReadNumber(Json, TEXT("radius"), 50.0, Out.Radius, Error) || !ReadString(Json, TEXT("material"), FString(), Out.Material, Error))
    {
        Error = FString::Printf(TEXT("Object '%s': %s"), *Out.Id, *Error);
        return false;
    }
    Out.Radius = FMath::Max(1.0, Out.Radius);
    Out.Tags = Choices(Json, TEXT("tags"));
    return true;
}
} // namespace

FString FRequire::Label() const
{
    const auto Cm = [](double Value) { return Value == FMath::RoundToDouble(Value) ? FString::Printf(TEXT("%.0f"), Value) : FString::Printf(TEXT("%.1f"), Value); };
    const bool bBounded = Max < TNumericLimits<double>::Max();
    const FString Bounds = bBounded && Min > 0.0 ? Cm(Min) + TEXT("..") + Cm(Max) : bBounded ? TEXT("<= ") + Cm(Max) : TEXT(">= ") + Cm(Min);
    return FString::Printf(TEXT("distance(%s, %s) %s"), *A, *B, *Bounds);
}

FString CountLabel(const FObject& Object)
{
    return FString::Printf(TEXT("count(%s) >= %d"), *Object.Id, Object.CountMin());
}

FString GroundLabel(const FObject& Object)
{
    return FString::Printf(TEXT("on_ground(%s)"), *Object.Id);
}

FString OverlapLabel(const FObject& A, const FObject& B)
{
    return FString::Printf(TEXT("no_overlap(%s, %s)"), *A.Id, *B.Id);
}

bool Parse(const TSharedPtr<FJsonObject>& Json, FSpec& Out, FString& Error)
{
    Out = FSpec();
    if (!ReadString(Json, TEXT("name"), TEXT("Scenario"), Out.Name, Error) || !ValidName(Out.Name))
    {
        Error = TEXT("name must be letters, digits and underscores (at most 64).");
        return false;
    }
    const TSharedPtr<FJsonObject>* Region = nullptr;
    if (Json->TryGetObjectField(TEXT("region"), Region))
    {
        const TSharedPtr<FJsonObject>* Low = nullptr;
        const TSharedPtr<FJsonObject>* High = nullptr;
        (*Region)->TryGetObjectField(TEXT("min"), Low);
        (*Region)->TryGetObjectField(TEXT("max"), High);
        FVector Min, Max;
        if (!ReadPoint(Low, Out.Region.Min, Min, Error) || !ReadPoint(High, Out.Region.Max, Max, Error))
        {
            Error = TEXT("region.") + Error;
            return false;
        }
        Out.Region = FBox(Min, Max);
        if (Out.Region.Min.X > Out.Region.Max.X || Out.Region.Min.Y > Out.Region.Max.Y || Out.Region.Min.Z > Out.Region.Max.Z)
        {
            Error = TEXT("region.min must not exceed region.max on any axis.");
            return false;
        }
    }
    const TArray<TSharedPtr<FJsonValue>>* Objects = nullptr;
    if (!Json->TryGetArrayField(TEXT("objects"), Objects) || Objects->Num() == 0 || Objects->Num() > MaxObjects)
    {
        Error = FString::Printf(TEXT("objects must list 1 to %d objects."), MaxObjects);
        return false;
    }
    for (const TSharedPtr<FJsonValue>& Item : *Objects)
    {
        const TSharedPtr<FJsonObject>* Object = nullptr;
        FObject Parsed;
        if (!Item->TryGetObject(Object) || !ParseObject(*Object, Out.Region, Parsed, Error))
        {
            Error = Error.IsEmpty() ? TEXT("Each entry of objects must be an object.") : Error;
            return false;
        }
        if (Out.Objects.ContainsByPredicate([&Parsed](const FObject& Other) { return Other.Id == Parsed.Id; }))
        {
            Error = FString::Printf(TEXT("Two objects share the id '%s'."), *Parsed.Id);
            return false;
        }
        Out.Objects.Add(MoveTemp(Parsed));
    }
    const TArray<TSharedPtr<FJsonValue>>* Requires = nullptr;
    for (int32 Index = 0; Json->TryGetArrayField(TEXT("require"), Requires) && Index < Requires->Num(); ++Index)
    {
        const TSharedPtr<FJsonObject>* Rule = nullptr;
        const TArray<FString> Between = (*Requires)[Index]->TryGetObject(Rule) ? Choices(*Rule, TEXT("between")) : TArray<FString>();
        const auto Known = [&Out](const FString& Id) { return Out.Objects.ContainsByPredicate([&Id](const FObject& Object) { return Object.Id == Id; }); };
        FRequire Parsed{Between.Num() == 2 ? Between[0] : FString(), Between.Num() == 2 ? Between[1] : FString()};
        if (Between.Num() != 2 || !Known(Between[0]) || !Known(Between[1]) || !((*Rule)->HasField(TEXT("min")) || (*Rule)->HasField(TEXT("max"))) ||
            !ReadNumber(*Rule, TEXT("min"), 0.0, Parsed.Min, Error) || !ReadNumber(*Rule, TEXT("max"), Parsed.Max, Parsed.Max, Error))
        {
            Error = FString::Printf(TEXT("require[%d] must be {between: [id, id], min and/or max (numbers)}, naming objects of this scenario."), Index);
            return false;
        }
        Out.Requires.Add(Parsed);
    }
    if (!ReadNumber(Json, TEXT("latticeCm"), 0.0, Out.LatticeCm, Error) || (Out.LatticeCm != 0.0 && Out.LatticeCm < MinLattice))
    {
        Error = FString::Printf(TEXT("latticeCm must be a number of at least %.0f (or left out)."), MinLattice);
        return false;
    }
    return true;
}

bool ValidName(const FString& Name)
{
    return !Name.IsEmpty() && Name.Len() <= 64 && Algo::AllOf(Name, [](TCHAR Char) { return FChar::IsAlnum(Char) || Char == TEXT('_'); });
}

bool Store(const FString& Name, const TSharedPtr<FJsonObject>& Scenario)
{
    FString Text;
    FJsonSerializer::Serialize(Scenario.ToSharedRef(), TJsonWriterFactory<>::Create(&Text));
    IFileManager::Get().MakeDirectory(*Dir(), true);
    return ValidName(Name) && FFileHelper::SaveStringToFile(Text, *FPaths::Combine(Dir(), Name + TEXT(".json")));
}

bool Stored(const FString& Name)
{
    return ValidName(Name) && IFileManager::Get().FileExists(*FPaths::Combine(Dir(), Name + TEXT(".json")));
}

TSharedPtr<FJsonObject> Load(const FString& Name)
{
    FString Text;
    TSharedPtr<FJsonObject> Out;
    if (ValidName(Name) && FFileHelper::LoadFileToString(Text, *FPaths::Combine(Dir(), Name + TEXT(".json"))))
    {
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Out);
    }
    return Out;
}
} // namespace McpScenario
