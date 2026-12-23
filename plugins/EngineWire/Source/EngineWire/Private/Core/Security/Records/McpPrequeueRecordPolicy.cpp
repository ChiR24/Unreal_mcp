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
// and names no content path. An Admin record needs none: no caller held to paths holds Admin (scoped tokens and remote
// grants may not grant it), so CheckScope refuses it first.
bool NeedsStance(const FMcpCapabilityRecord& Record)
{
	FString Scope;
	if (!Record.Policy->TryGetStringField(TEXT("requiredScope"), Scope) || Scope.Equals(TEXT("admin"), ESearchCase::IgnoreCase))
	{
		return false;
	}
	const bool bReads = Record.Effect == TEXT("read") && Scope.Equals(TEXT("read"), ESearchCase::IgnoreCase);
	return !bReads && !DeclaresPathParameter(Record);
}
} // namespace

bool AsksFor(const TSharedPtr<FJsonValue>& Sent)
{
	return Sent.IsValid() && Sent->Type != EJson::Null && !(Sent->Type == EJson::Boolean && !Sent->AsBool()) &&
		!(Sent->Type == EJson::Array && Sent->AsArray().Num() == 0) && !(Sent->Type == EJson::Object && Sent->AsObject()->Values.Num() == 0);
}

// Does this capability declare somewhere to write? Answered from the canonical record's own input schema, using the SAME
// key predicate payload collection uses, so "path parameter" cannot mean two different things on the two sides of the
// gate. FAIL CLOSED when the schema is missing or unreadable.
bool DeclaresPathParameter(const FMcpCapabilityRecord& Record)
{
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
		return NeedsStance(Record) ? Record.Id : FString();
	}
	if (Stance != TEXT("confined"))
	{
		return Record.Id;
	}
	for (const FString& Action : Actions)
	{
		// The family's own name with a selector dispatches the member it picks (McpNativeGatewayValidation.cpp).
		const FString Picked = McpResolveDispatchAction(Record, Action, Payload, Action);
		for (const FString& Name : { Action, Picked })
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
