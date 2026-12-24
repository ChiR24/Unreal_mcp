// Copyright (c) 2025 EngineWire Contributors
#include "Core/Security/Records/McpPrequeueRecordPolicy.h"

#include "Foundation/McpCapabilityAuthorization.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewayFolding.h"

namespace McpPrequeueRecordPolicy
{
namespace
{
bool Lists(const TSharedPtr<FJsonObject>& Policy, const TCHAR* Field, const FString& Name)
{
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (Name.IsEmpty() || !Policy->TryGetArrayField(Field, Values) || !Values) return false;
	return Values->ContainsByPredicate([&Name](const TSharedPtr<FJsonValue>& Value)
	{
		return Value.IsValid() && Value->Type == EJson::String && Value->AsString().Equals(Name, ESearchCase::IgnoreCase);
	});
}

// A record with no stance, judged as the registry judges one (needsHeldStance): it needs one when it changes something
// and what runs names no content path. An Admin record needs none: no caller held to paths holds Admin (scoped tokens
// and remote grants may not grant it), so CheckScope refuses it first.
bool NeedsStance(const FMcpCapabilityRecord& Record, const FDispatchedParams& Dispatched)
{
	FString Scope;
	if (!Record.Policy->TryGetStringField(TEXT("requiredScope"), Scope) || Scope.Equals(TEXT("admin"), ESearchCase::IgnoreCase))
	{
		return false;
	}
	const bool bReads = Record.Effect == TEXT("read") && Scope.Equals(TEXT("read"), ESearchCase::IgnoreCase);
	return !bReads && !DeclaresPathParameter(Record, Dispatched);
}

// Adds the variants (selector values) of a fold that Action runs as: those whose action it is, or, for an old name the
// fold took in, the one that name pins (create_blackboard_asset: kind blackboard), or the selector's default when it
// pins none (spawn_sky_light). An old name runs as sent, never by a selector value sent beside it. Adds nothing for a
// name that is neither (native /mcp also names the parent tool).
void AddVariantsOf(const FMcpCapabilityRecord& Record, const FString& Action, TArray<FString>& Variants)
{
	bool bIsVariant = false;
	for (const TPair<FString, FString>& Entry : Record.DispatchByActions)
	{
		if (Entry.Value.Equals(Action, ESearchCase::IgnoreCase))
		{
			Variants.AddUnique(Entry.Key);
			bIsVariant = true;
		}
	}
	const FMcpLegacyPair* Old = bIsVariant ? nullptr : McpFindLegacyPair(Record, Action);
	if (!Old || !Old->IsFolded())
	{
		return;
	}
	FString Variant;
	if (!Old->FoldedPins->TryGetStringField(Record.DispatchBySelector, Variant))
	{
		const TSharedPtr<FJsonObject>* Properties = nullptr;
		const TSharedPtr<FJsonObject>* Selector = nullptr;
		if (Record.InputSchema.IsValid() && Record.InputSchema->TryGetObjectField(TEXT("properties"), Properties) && Properties &&
			(*Properties)->TryGetObjectField(Record.DispatchBySelector, Selector) && Selector)
		{
			(*Selector)->TryGetStringField(TEXT("default"), Variant);
		}
	}
	if (Record.DispatchByActions.Contains(Variant))
	{
		Variants.AddUnique(Variant);
	}
}
} // namespace

bool AsksFor(const TSharedPtr<FJsonValue>& Sent)
{
	return Sent.IsValid() && Sent->Type != EJson::Null && !(Sent->Type == EJson::Boolean && !Sent->AsBool()) &&
		!(Sent->Type == EJson::Array && Sent->AsArray().Num() == 0) && !(Sent->Type == EJson::Object && Sent->AsObject()->Values.Num() == 0);
}

// A parameter declaredBy lists is read by the variants it names; one it does not list, by every variant.
FDispatchedParams DispatchedParams(const FMcpCapabilityRecord& Record, const TArray<FString>& Actions)
{
	FDispatchedParams Out;
	const TSharedPtr<FJsonObject>* Properties = nullptr;
	if (!Record.InputSchema.IsValid() || !Record.InputSchema->TryGetObjectField(TEXT("properties"), Properties) || !Properties)
	{
		return Out;
	}
	// The variants the named actions run as. A fold whose variants all read every parameter narrows nothing.
	TArray<FString> Variants;
	if (Record.DispatchByDeclaredBy.Num() > 0)
	{
		for (const FString& Action : Actions)
		{
			AddVariantsOf(Record, Action, Variants);
		}
		if (Variants.Num() == 0)
		{
			return Out;
		}
	}
	Out.bKnown = true;
	for (const auto& Pair : (*Properties)->Values)
	{
		const FString Name(*Pair.Key);
		const TArray<FString>* Owners = Record.DispatchByDeclaredBy.Find(Name);
		const bool bEvery = !Owners || !Variants.ContainsByPredicate([Owners](const FString& Variant) { return !Owners->Contains(Variant); });
		const bool bSome = !Owners || Variants.ContainsByPredicate([Owners](const FString& Variant) { return Owners->Contains(Variant); });
		if (bEvery)
		{
			Out.Names.Add(Name);
		}
		Out.bReadsPath |= bSome && McpCapabilityAuthorization::IsPathParameterKey(Name);
	}
	return Out;
}

// Does this capability declare somewhere to write? Answered from the canonical record's own input schema, using the SAME
// key predicate payload collection uses, so "path parameter" cannot mean two different things on the two sides of the
// gate. FAIL CLOSED when the schema is missing or unreadable.
bool DeclaresPathParameter(const FMcpCapabilityRecord& Record, const FDispatchedParams& Dispatched)
{
	if (Dispatched.bKnown)
	{
		return Dispatched.bReadsPath;
	}
	if (!Record.InputSchema.IsValid())
	{
		return true;
	}
	const TSharedPtr<FJsonObject>* Properties = nullptr;
	if (!Record.InputSchema->TryGetObjectField(TEXT("properties"), Properties) || !Properties)
	{
		return true;
	}
	for (const auto& Pair : (*Properties)->Values)
	{
		if (McpCapabilityAuthorization::IsPathParameterKey(FString(*Pair.Key)))
		{
			return true;
		}
	}
	return false;
}

void NoteDispatchedParams(const FMcpCapabilityRecord& Record, const TArray<FString>& Actions, bool bFirst, FMcpCapabilityDemand& InOutDemand)
{
	const FDispatchedParams Dispatched = DispatchedParams(Record, Actions);
	InOutDemand.bDeclaresPathParameter = (!bFirst && InOutDemand.bDeclaresPathParameter) || DeclaresPathParameter(Record, Dispatched);
	if (!Dispatched.bKnown)
	{
		return; // an unread schema, or no variant named: it narrows nothing, another candidate still may
	}
	if (!InOutDemand.bTargetParamsKnown)
	{
		InOutDemand.bTargetParamsKnown = true;
		InOutDemand.TargetParams = Dispatched.Names;
		return;
	}
	InOutDemand.TargetParams.RemoveAll([&Dispatched](const FString& Name)
	{
		return !Dispatched.Names.ContainsByPredicate([&Name](const FString& Other) { return Other.Equals(Name, ESearchCase::IgnoreCase); });
	});
}

FString HeldCallerRefusal(const FMcpCapabilityRecord& Record, const TArray<FString>& Actions,
                          const TSharedPtr<FJsonObject>& Payload)
{
	if (!Record.Policy.IsValid())
	{
		return Record.Id;
	}
	FString Stance;
	if (!Record.Policy->TryGetStringField(TEXT("heldCallers"), Stance))
	{
		return NeedsStance(Record, DispatchedParams(Record, Actions)) ? Record.Id : FString();
	}
	if (Stance != TEXT("confined"))
	{
		return Record.Id;
	}
	for (const FString& Action : Actions)
	{
		// The family's own name with a selector dispatches the member it picks (McpNativeGatewayValidation.cpp), and an old
		// name does what the variant it stands for does.
		TArray<FString> Names{ Action, McpResolveDispatchAction(Record, Action, Payload, Action) };
		TArray<FString> Variants;
		AddVariantsOf(Record, Action, Variants);
		for (const FString& Variant : Variants)
		{
			Names.Add(Record.DispatchByActions.FindRef(Variant));
		}
		for (const FString& Name : Names)
		{
			if (Lists(Record.Policy, TEXT("heldRefusedActions"), Name))
			{
				return FString::Printf(TEXT("%s action %s"), *Record.Id, *Name);
			}
		}
	}
	const TArray<TSharedPtr<FJsonValue>>* Params = nullptr;
	if (Payload.IsValid() && Record.Policy->TryGetArrayField(TEXT("heldRefusedParams"), Params) && Params)
	{
		for (const TSharedPtr<FJsonValue>& Param : *Params)
		{
			const FString Name = Param.IsValid() ? Param->AsString() : FString();
			if (!Name.IsEmpty() && AsksFor(Payload->TryGetField(Name)))
			{
				return FString::Printf(TEXT("%s with %s"), *Record.Id, *Name);
			}
		}
	}
	return FString();
}
} // namespace McpPrequeueRecordPolicy
