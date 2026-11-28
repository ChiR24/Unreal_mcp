#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

#include <initializer_list>

// True when Values is exactly Count JSON numbers, each within float range: a vector sent as an array to a parameter
// the gateway cannot type, held to the rule the gateway applies to a typed one. A numeric string ("1") or a missing or
// extra element fails; AsNumber() would read "a" as 0, and the readers pad a short array or leave a fourth number unread.
inline bool McpIsJsonFloatArray(const TArray<TSharedPtr<FJsonValue>>& Values, int32 Count)
{
    return Values.Num() == Count && !Values.ContainsByPredicate([](const TSharedPtr<FJsonValue>& Value)
    {
        return !Value.IsValid() || Value->Type != EJson::Number || !(FMath::Abs(Value->AsNumber()) <= TNumericLimits<float>::Max());
    });
}

// A vector (or with bColor a color) sent to a parameter the gateway cannot type: an object, whose keys the readers take by
// name (a color's with a number under r or x, which an empty object lacked and read as the default), or an array of
// exactly 3 numbers (3 or 4 for a color). False for anything else, which the loose readers turned into the default
// ([2, 2], "abc") or cut short ([1, 2, 3, 4]) without a word.
inline bool McpIsJsonVectorValue(const TSharedPtr<FJsonValue>& Value, bool bColor = false)
{
    const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
    const TSharedPtr<FJsonObject>* Object = nullptr;
    double First = 0.0;
    return Value.IsValid() &&
        ((Value->TryGetObject(Object) && Object && (!bColor || (*Object)->TryGetNumberField(TEXT("r"), First) ||
                                                    (*Object)->TryGetNumberField(TEXT("x"), First))) ||
         (Value->TryGetArray(Values) && Values && (McpIsJsonFloatArray(*Values, 3) || (bColor && McpIsJsonFloatArray(*Values, 4)))));
}

// The first of Fields holding a number, into OutValue; false, OutValue untouched, when none does.
inline bool McpGetFirstNumberField(const TSharedPtr<FJsonObject>& Obj, std::initializer_list<const TCHAR*> Fields, double& OutValue)
{
    if (!Obj.IsValid())
    {
        return false;
    }
    for (const TCHAR* Field : Fields)
    {
        double Value = 0.0;
        if (Obj->TryGetNumberField(Field, Value))
        {
            OutValue = Value;
            return true;
        }
    }
    return false;
}

// A JSON number as a literal: whole numbers without a fraction ("150", which int pins and properties need), others as
// the shortest fixed-point text that reads back as the same double (15 to 17 significant digits). SanitizeFloat kept
// six decimals, so 0.316227766 became 0.316228 and 1e-7 became 0.0 in every default and pin written from JSON. Never
// an exponent: a property's text import reads a real as signs, digits and points only, so "1e-16" in an array default
// ended its item at the "e" and refused the whole default.
inline FString McpJsonNumberToString(double Number)
{
    const double Rounded = FMath::RoundToDouble(Number);
    if (Number == Rounded && FMath::Abs(Number) < 1.0e15)
    {
        return FString::Printf(TEXT("%lld"), static_cast<long long>(Rounded));
    }
    if (!FMath::IsFinite(Number))
    {
        return FString::SanitizeFloat(Number);
    }
    FString Out;
    const int32 Magnitude = FMath::FloorToInt32(FMath::LogX(10.0, FMath::Abs(Number)));
    for (int32 Digits = 15; Digits <= 17; ++Digits)
    {
        Out = FString::Printf(TEXT("%.*f"), FMath::Clamp(Digits - 1 - Magnitude, 1, 340), Number);
        while (Out.EndsWith(TEXT("0")) && !Out.EndsWith(TEXT(".0")))
        {
            Out.LeftChopInline(1);
        }
        if (FCString::Atod(*Out) == Number)
        {
            break;
        }
    }
    return Out;
}
