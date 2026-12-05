// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// What reprove keeps between calls (McpReproveHandler.cpp): each caller's audits as they last ran, and which audits a
// call names.
namespace McpReprove
{
struct FBaseline
{
	FString Capability;
	TSharedPtr<FJsonObject> Params;
	uint64 Seq = 0;
	FString Print;
	TArray<FString> Rows;
	double Ms = 0;
};

/** Each caller's (principal identity) audits by capability and canonical params. In memory only. */
TMap<FString, TMap<FString, FBaseline>>& Baselines();

struct FWanted
{
	FString Capability;
	TSharedPtr<FJsonObject> Params;
	TArray<FString> Before;
	bool bBefore = false;
};

/** The audits Payload names in audits; none named: every audit this caller reproved before, then its recent audit calls
 *  (with the findings their replies carried, to compare with). */
TArray<FWanted> Wanted(const FString& Identity, const TSharedPtr<FJsonObject>& Payload);
} // namespace McpReprove
