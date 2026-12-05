// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// The domain packs' verifier rows: a problem or note is {check, count, text, at[]}, at naming up to ten places.
namespace McpFindings
{
inline void Finding(TArray<TSharedPtr<FJsonValue>>& Into, const TCHAR* Check, int32 Count, const FString& Text, const TArray<FString>& At = {})
{
	if (Count <= 0)
	{
		return;
	}
	const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
	Row->SetStringField(TEXT("check"), Check);
	Row->SetNumberField(TEXT("count"), Count);
	Row->SetStringField(TEXT("text"), Text);
	TArray<TSharedPtr<FJsonValue>> Places;
	for (int32 Index = 0; Index < At.Num() && Index < 10; ++Index)
	{
		Places.Add(MakeShared<FJsonValueString>(At[Index]));
	}
	Row->SetArrayField(TEXT("at"), Places);
	Into.Add(MakeShared<FJsonValueObject>(Row));
}

// Value to the nearest Step; a fine step divides by its whole inverse, so 1.783 stays 1.783 and not 1.7830000000000001.
inline double Round(double Value, double Step = 0.1)
{
	if (Step < 1.0)
	{
		const double Inverse = FMath::RoundToDouble(1.0 / Step);
		return FMath::RoundToDouble(Value * Inverse) / Inverse;
	}
	return FMath::RoundToDouble(Value / Step) * Step;
}
} // namespace McpFindings
