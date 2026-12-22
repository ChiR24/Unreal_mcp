// Copyright (c) 2025 EngineWire Contributors
//
// The store spec as a payload sets it (McpStoreSpec.h): each field held to its range and kind before it is used, so a
// fraction, a number out of range or a value that is no number is refused by name, not rounded, clamped or dropped.
#include "Domains/Inspect/Store/McpStoreSpec.h"

#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"

namespace McpStoreShots
{
bool ReadNumber(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, double Min, double Max, double& InOut, FString& OutError)
{
    const TSharedPtr<FJsonValue> Value = Payload.IsValid() ? Payload->TryGetField(Field) : nullptr;
    if (!Value.IsValid() || Value->IsNull())
    {
        return true;
    }
    const double Number = Value->Type == EJson::Number ? Value->AsNumber() : -TNumericLimits<double>::Max();
    if (!(Number >= Min && Number <= Max))
    {
        OutError = FString::Printf(TEXT("%s is a number from %g to %g."), Field, Min, Max);
        return false;
    }
    InOut = Number;
    return true;
}

bool ReadWhole(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, int64 Min, int64 Max, int64& InOut, FString& OutError)
{
    double Number = static_cast<double>(InOut);
    if (!ReadNumber(Payload, Field, static_cast<double>(Min), static_cast<double>(Max), Number, OutError) || Number != FMath::FloorToDouble(Number))
    {
        OutError = FString::Printf(TEXT("%s is a whole number from %lld to %lld."), Field, static_cast<int64>(Min), static_cast<int64>(Max));
        return false;
    }
    InOut = static_cast<int64>(Number);
    return true;
}

bool ReadSpec(const TSharedPtr<FJsonObject>& Payload, FSpec& Out, FString& OutError)
{
    int64 MinWidth = Out.MinWidth, MinHeight = Out.MinHeight, MinCount = Out.MinCount, MaxCount = Out.MaxCount;
    const bool bRead = ReadWhole(Payload, TEXT("minWidth"), 1, MaxSpecSide, MinWidth, OutError) &&
                       ReadWhole(Payload, TEXT("minHeight"), 1, MaxSpecSide, MinHeight, OutError) &&
                       ReadNumber(Payload, TEXT("aspect"), 0.1, 10.0, Out.Aspect, OutError) &&
                       ReadNumber(Payload, TEXT("aspectTolerance"), 0.0, 1.0, Out.AspectTolerance, OutError) &&
                       ReadWhole(Payload, TEXT("minCount"), 0, MaxSpecCount, MinCount, OutError) &&
                       ReadWhole(Payload, TEXT("maxCount"), 0, MaxSpecCount, MaxCount, OutError) &&
                       ReadWhole(Payload, TEXT("maxBytes"), 1, MaxSpecBytes, Out.MaxBytes, OutError) &&
                       ReadNumber(Payload, TEXT("minLuma"), 0.0, 1.0, Out.MinLuma, OutError) &&
                       ReadNumber(Payload, TEXT("maxLuma"), 0.0, 1.0, Out.MaxLuma, OutError) &&
                       ReadNumber(Payload, TEXT("maxClipped"), 0.0, 1.0, Out.MaxClipped, OutError) &&
                       ReadNumber(Payload, TEXT("minContrast"), 0.0, 1.0, Out.MinContrast, OutError) &&
                       ReadNumber(Payload, TEXT("duplicateFlip"), 0.0, 1.0, Out.DuplicateFlip, OutError);
    if (!bRead)
    {
        return false;
    }
    Out.MinWidth = static_cast<int32>(MinWidth);
    Out.MinHeight = static_cast<int32>(MinHeight);
    Out.MinCount = static_cast<int32>(MinCount);
    Out.MaxCount = static_cast<int32>(MaxCount);
    const TArray<FString> Formats = McpHandlerUtils::GetStringArrayField(Payload, TEXT("formats"));
    if (Formats.Num() > 0)
    {
        Out.Formats.Reset();
        for (const FString& Format : Formats)
        {
            Out.Formats.Add(Format.ToLower());
        }
    }
    // A bound the caller sets moves the default of its pair to fit it ("at most three" lowers the default fewest to
    // three, "at least 0.95 bright" raises the default brightest to 0.95); only two bounds the caller set can clash.
    auto Given = [&Payload](const TCHAR* Field) { return Payload.IsValid() && Payload->HasField(Field); };
    const bool bMinCount = Given(TEXT("minCount")), bMaxCount = Given(TEXT("maxCount"));
    Out.MinCount = bMaxCount && !bMinCount ? FMath::Min(Out.MinCount, Out.MaxCount) : Out.MinCount;
    Out.MaxCount = bMinCount && !bMaxCount ? FMath::Max(Out.MaxCount, Out.MinCount) : Out.MaxCount;
    const bool bMinLuma = Given(TEXT("minLuma")), bMaxLuma = Given(TEXT("maxLuma"));
    Out.MinLuma = bMaxLuma && !bMinLuma ? FMath::Min(Out.MinLuma, Out.MaxLuma) : Out.MinLuma;
    Out.MaxLuma = bMinLuma && !bMaxLuma ? FMath::Max(Out.MaxLuma, Out.MinLuma) : Out.MaxLuma;
    if (Out.MaxCount < Out.MinCount || Out.MinLuma > Out.MaxLuma)
    {
        OutError = TEXT("The spec is not consistent: maxCount at least minCount, minLuma at most maxLuma (as given: a bound given alone moves "
                        "its pair's default to fit).");
        return false;
    }
    return true;
}
} // namespace McpStoreShots
