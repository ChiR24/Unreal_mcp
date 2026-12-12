// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

// The numeric inputs of the impact sound and adaptive music compilers. A field that is absent (or null) leaves the
// default; one that is present must be a number, finite, inside its documented range and, for a count, whole. Anything
// else is refused with the field and its range named: nothing is clamped, and a count is checked before it becomes an
// int32.
namespace McpAudioNumbers
{
struct FRange
{
    double Low = 0.0;
    double High = 0.0;
    bool bLowOpen = false;
    bool bHighOpen = false;

    static FRange Closed(double InLow, double InHigh) { return FRange{InLow, InHigh, false, false}; }
    static FRange Open(double InLow, double InHigh) { return FRange{InLow, InHigh, true, true}; }
    static FRange Above(double InLow) { return FRange{InLow, TNumericLimits<double>::Max(), true, false}; }
    static FRange AtLeast(double InLow) { return FRange{InLow, TNumericLimits<double>::Max(), false, false}; }

    bool Holds(double Value) const
    {
        return FMath::IsFinite(Value) && (bLowOpen ? Value > Low : Value >= Low) && (bHighOpen ? Value < High : Value <= High);
    }

    FString Describe() const
    {
        if (High >= TNumericLimits<double>::Max())
        {
            return FString::Printf(TEXT("a finite number %s %g"), bLowOpen ? TEXT("over") : TEXT("of at least"), Low);
        }
        return FString::Printf(TEXT("a number from %g%s to %g%s"), Low, bLowOpen ? TEXT(" (exclusive)") : TEXT(""), High, bHighOpen ? TEXT(" (exclusive)") : TEXT(""));
    }
};

// A present, non-null value as a number; false when it is not one.
inline bool AsNumber(const TSharedPtr<FJsonValue>& Value, double& Out)
{
    return Value.IsValid() && Value->Type == EJson::Number && Value->TryGetNumber(Out);
}

// True when the field is absent or null (Out kept) or holds a number in Range (Out set); false with OutError otherwise.
inline bool ReadReal(const TSharedPtr<FJsonObject>& Object, const FString& Field, const FRange& Range, double& Out, FString& OutError, const FString& Label = FString())
{
    const TSharedPtr<FJsonValue> Value = Object.IsValid() ? Object->TryGetField(Field) : nullptr;
    if (!Value.IsValid() || Value->IsNull())
    {
        return true;
    }
    double Number = 0.0;
    if (!AsNumber(Value, Number) || !Range.Holds(Number))
    {
        OutError = FString::Printf(TEXT("%s must be %s."), Label.IsEmpty() ? *Field : *Label, *Range.Describe());
        return false;
    }
    Out = Number;
    return true;
}

// As ReadReal for a count: a whole number from Low to High, checked before it becomes an int32.
inline bool ReadWhole(const TSharedPtr<FJsonObject>& Object, const FString& Field, int32 Low, int32 High, int32& Out, FString& OutError, const FString& Label = FString())
{
    const TSharedPtr<FJsonValue> Value = Object.IsValid() ? Object->TryGetField(Field) : nullptr;
    if (!Value.IsValid() || Value->IsNull())
    {
        return true;
    }
    double Number = 0.0;
    if (!AsNumber(Value, Number) || !FMath::IsFinite(Number) || Number < Low || Number > High || FMath::RoundToDouble(Number) != Number)
    {
        OutError = FString::Printf(TEXT("%s must be a whole number from %d to %d."), Label.IsEmpty() ? *Field : *Label, Low, High);
        return false;
    }
    Out = static_cast<int32>(Number);
    return true;
}
} // namespace McpAudioNumbers
