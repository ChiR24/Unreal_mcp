#pragma once

#include "CoreMinimal.h"

// The intent families: the 12 verbs every capability record is tagged with (discovery.intent, derived by
// src/tools/catalog/capabilities/records/intents.ts). search groups a page by them and filters on them, and describe
// lists them first, so a caller picks one of 12 verbs before one of the actions inside it. The order and ids mirror
// INTENT_FAMILIES (src/tools/catalog/capabilities/constants.ts); tests/eval/intent-families.test.ts holds the two equal.

struct FMcpIntentFamily
{
	const TCHAR* Id;
	/** What a request under this verb asks for, as describe lists it. */
	const TCHAR* Summary;
};

/** The 12 families in their listing order. */
TConstArrayView<FMcpIntentFamily> McpIntentFamilies();

/** The family Id names (case-sensitive), or nullptr. */
const FMcpIntentFamily* McpFindIntentFamily(const FString& Id);

struct FMcpCapabilityRecord;
class FJsonValue;
/** search's first page grouped by intent family (McpSearchIntentGroups.cpp): Ranked in ranking order, Scores theirs. */
TArray<TSharedPtr<FJsonValue>> McpSearchIntentGroups(const TArray<const FMcpCapabilityRecord*>& Ranked, const TArray<int32>& Scores,
	const FString& Query);
