// Copyright (c) 2025 EngineWire Contributors
//
// system_control lease (McpSwarm.h): take, release and list the leases the pre-queue gate holds writes to.

#include "Core/Swarm/McpSwarm.h"

#include "Core/Security/McpPrequeueGate.h"
#include "Core/Swarm/McpLeases.h"
#include "EngineWireSubsystem.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "HAL/PlatformTime.h"

namespace McpSwarm
{
namespace
{
constexpr double DefaultSeconds = 300.0;
constexpr double MaxSeconds = 3600.0;

TArray<TSharedPtr<FJsonValue>> LeasesJson(const TArray<McpLeases::FLease>& Leases)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	for (const McpLeases::FLease& Lease : Leases)
	{
		Out.Add(MakeShared<FJsonValueObject>(McpLeases::ToJson(Lease)));
	}
	return Out;
}
} // namespace

bool CallerOf(UEngineWireSubsystem& Subsystem, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, FString& OutIdentity)
{
	FMcpCapabilityPrincipal Principal;
	if (!McpPrequeueGate::FindRequestPrincipal(RequestId, Principal) || Principal.Identity.IsEmpty())
	{
		Subsystem.SendAutomationError(Socket, RequestId, TEXT("This request has no caller on record, and agents are told apart by their callers."), TEXT("NO_PRINCIPAL"));
		return false;
	}
	OutIdentity = Principal.Identity;
	return true;
}

bool HandleLease(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	FString Holder;
	if (!CallerOf(Subsystem, RequestId, Socket, Holder))
	{
		return true;
	}
	FString Op = TEXT("list"), Id, Note;
	Payload->TryGetStringField(TEXT("op"), Op);
	Payload->TryGetStringField(TEXT("id"), Id);
	Payload->TryGetStringField(TEXT("note"), Note);
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("caller"), Holder);
	if (Op == TEXT("acquire"))
	{
		TArray<FString> Targets;
		const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
		if (Payload->TryGetArrayField(TEXT("targets"), Items))
		{
			for (const TSharedPtr<FJsonValue>& Item : *Items)
			{
				FString Target;
				if (Item.IsValid() && Item->TryGetString(Target) && (Target.StartsWith(TEXT("/")) || Target.StartsWith(TEXT("actor:"))) && Target.Len() > 6)
				{
					Targets.AddUnique(Target);
				}
			}
		}
		if (Targets.IsEmpty())
		{
			Subsystem.SendAutomationError(Socket, RequestId, TEXT("acquire needs targets: folders or assets (/Game/...) and actors as actor:<label or name>."), TEXT("INVALID_ARGUMENT"));
			return true;
		}
		double Seconds = DefaultSeconds;
		Payload->TryGetNumberField(TEXT("seconds"), Seconds);
		McpLeases::FLease Lease;
		TArray<McpLeases::FLease> Conflicts;
		if (!McpLeases::Acquire(Holder, Targets, FMath::Clamp(Seconds, 1.0, MaxSeconds), Note, Lease, Conflicts))
		{
			Out->SetArrayField(TEXT("conflicts"), LeasesJson(Conflicts));
			Subsystem.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("%d lease(s) of other callers cover these targets; nothing was taken."), Conflicts.Num()), Out, TEXT("LEASE_HELD"));
			return true;
		}
		Out->SetObjectField(TEXT("lease"), McpLeases::ToJson(Lease));
		Subsystem.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Lease %s on %d target(s) for %.0f s: other callers' writes naming them are refused (LEASE_HELD)."), *Lease.Id, Targets.Num(), Lease.ExpiresAt - FPlatformTime::Seconds()), Out);
		return true;
	}
	if (Op == TEXT("release"))
	{
		const int32 Ended = McpLeases::Release(Holder, Id);
		Out->SetNumberField(TEXT("released"), Ended);
		Subsystem.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Released %d of your lease(s)."), Ended), Out);
		return true;
	}
	if (Op != TEXT("list"))
	{
		Subsystem.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Unknown op %s: acquire, release or list."), *Op), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	const TArray<McpLeases::FLease> All = McpLeases::List();
	Out->SetArrayField(TEXT("leases"), LeasesJson(All));
	Subsystem.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%d lease(s) in force."), All.Num()), Out);
	return true;
}
} // namespace McpSwarm
