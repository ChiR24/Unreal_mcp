// Copyright (c) 2025 EngineWire Contributors
//
// configure_lag_compensation's plan and write pass (McpLagCompConfigureApply.cpp), shared with its request
// (McpLagCompConfigure.cpp).

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class AActor;
class UBlueprint;

namespace McpLagComp
{
// What a configure asked for, read once.
struct FAsk
{
	bool bPrediction = false, bServerAuthority = false;
	double StepMs = 0.0, LatencyMs = 0.0;
	FString Mode;
	TArray<FString> Paths, Named, NamedClasses;
	TSet<FString> PhysicsNames;
	TSharedPtr<FJsonObject> Payload;
};

// The rows a configure changes (setting, from, to), what it touches, and how to put each written value back.
struct FChanges
{
	bool bWrite = false;
	int32 SettingRows = 0;
	TArray<TSharedPtr<FJsonValue>> Rows;
	TArray<TFunction<void()>> Restore;
	TArray<AActor*> Actors;
	TArray<UBlueprint*> Blueprints;
	TSet<FString> Found;
	void Add(const FString& Setting, const FString& From, const FString& To)
	{
		if (From != To)
		{
			const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetStringField(TEXT("setting"), Setting);
			Row->SetStringField(TEXT("from"), From);
			Row->SetStringField(TEXT("to"), To);
			Rows.Add(MakeShared<FJsonValueObject>(Row));
		}
	}
	void Touch(AActor& Actor, UBlueprint* Owner)
	{
		Owner ? (void)Blueprints.AddUnique(Owner) : (void)Actors.AddUnique(&Actor);
	}
	void PutBack()
	{
		for (int32 Index = Restore.Num() - 1; Index >= 0; --Index)
		{
			Restore[Index]();
		}
	}
};

/** The configure itself: planning (Changes.bWrite false) only reads and records; writing sets each value and records how to put it back. */
void Apply(const FAsk& Ask, FChanges& Changes);

/** Why a path-restricted caller may not make the planned changes (or persist), or empty when it may. */
FString Forbidden(const FChanges& Plan, bool bPersist);
} // namespace McpLagComp
