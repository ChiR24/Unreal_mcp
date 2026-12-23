// Copyright (c) 2025 EngineWire Contributors

#include "Core/Swarm/McpLeases.h"

#include "Foundation/McpCapabilityAuthorization.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "HAL/PlatformTime.h"
#include "Misc/Guid.h"
#include "Misc/ScopeLock.h"

namespace McpLeases
{
namespace
{
FCriticalSection& Mutex()
{
	static FCriticalSection Lock;
	return Lock;
}

TArray<FLease>& Leases()
{
	static TArray<FLease> All;
	return All;
}

// Drops leases whose time ran out. Under the lock.
void Expire()
{
	const double Now = FPlatformTime::Seconds();
	Leases().RemoveAll([Now](const FLease& Lease) { return Lease.ExpiresAt <= Now; });
}

bool IsActor(const FString& Target)
{
	return Target.StartsWith(TEXT("actor:"));
}

// Package names compare without an object part (/Game/A/B.B is /Game/A/B), folders without a trailing slash.
FString Normal(const FString& Path)
{
	FString Out = Path;
	int32 Dot = INDEX_NONE;
	if (Out.FindLastChar(TEXT('.'), Dot) && Dot > Out.Find(TEXT("/"), ESearchCase::CaseSensitive, ESearchDir::FromEnd))
	{
		Out.LeftInline(Dot);
	}
	Out.RemoveFromEnd(TEXT("/"));
	return Out;
}

void AddActors(const TSharedPtr<FJsonObject>& Object, FNamed& Out, int32 Depth)
{
	if (!Object.IsValid() || Depth > 3)
	{
		return;
	}
	for (const TCHAR* Field : {TEXT("actorName"), TEXT("toActor"), TEXT("targetActor"), TEXT("parentActor")})
	{
		FString Name;
		if (Object->TryGetStringField(Field, Name) && !Name.IsEmpty())
		{
			Out.Actors.AddUnique(Name);
		}
	}
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (Object->TryGetArrayField(TEXT("actorNames"), Items))
	{
		for (const TSharedPtr<FJsonValue>& Item : *Items)
		{
			FString Name;
			if (Item.IsValid() && Item->TryGetString(Name) && !Name.IsEmpty())
			{
				Out.Actors.AddUnique(Name);
			}
		}
	}
	for (const TCHAR* Field : {TEXT("actors"), TEXT("items"), TEXT("operations")})
	{
		if (Object->TryGetArrayField(Field, Items))
		{
			for (const TSharedPtr<FJsonValue>& Item : *Items)
			{
				const TSharedPtr<FJsonObject>* Each = nullptr;
				if (Item.IsValid() && Item->TryGetObject(Each))
				{
					AddActors(*Each, Out, Depth + 1);
				}
			}
		}
	}
}
} // namespace

FNamed NamedBy(const TSharedPtr<FJsonObject>& Payload)
{
	FNamed Out;
	if (!Payload.IsValid())
	{
		return Out;
	}
	for (const FString& Path : McpCapabilityAuthorization::CollectPayloadPaths(Payload, false).Paths)
	{
		Out.Paths.AddUnique(Normal(Path));
	}
	AddActors(Payload, Out, 0);
	return Out;
}

bool Covers(const FString& Target, const FString& Named)
{
	if (IsActor(Target))
	{
		return IsActor(Named) && Target.Equals(Named, ESearchCase::IgnoreCase);
	}
	if (IsActor(Named))
	{
		return false;
	}
	const FString Held = Normal(Target), Other = Normal(Named);
	// A folder covers what is under it; a write naming a folder reaches every lease inside it.
	return Held.Equals(Other, ESearchCase::IgnoreCase) || Other.StartsWith(Held + TEXT("/"), ESearchCase::IgnoreCase) ||
		Held.StartsWith(Other + TEXT("/"), ESearchCase::IgnoreCase);
}

bool Acquire(const FString& Holder, const TArray<FString>& Targets, double Seconds, const FString& Note, FLease& Out, TArray<FLease>& OutConflicts)
{
	FScopeLock Lock(&Mutex());
	Expire();
	OutConflicts.Reset();
	for (const FLease& Lease : Leases())
	{
		if (Lease.Holder != Holder && Lease.Targets.ContainsByPredicate([&](const FString& Held) {
				return Targets.ContainsByPredicate([&](const FString& Wanted) { return Covers(Held, Wanted); }); }))
		{
			OutConflicts.Add(Lease);
		}
	}
	if (!OutConflicts.IsEmpty())
	{
		return false;
	}
	// The holder's leases on these targets give way to the new one, so a renewal leaves one lease.
	for (FLease& Lease : Leases())
	{
		if (Lease.Holder == Holder)
		{
			Lease.Targets.RemoveAll([&](const FString& Held) { return Targets.Contains(Held); });
		}
	}
	Leases().RemoveAll([](const FLease& Lease) { return Lease.Targets.IsEmpty(); });
	Out.Id = FGuid::NewGuid().ToString(EGuidFormats::Short);
	Out.Holder = Holder;
	Out.Targets = Targets;
	Out.Note = Note;
	Out.ExpiresAt = FPlatformTime::Seconds() + Seconds;
	Leases().Add(Out);
	return true;
}

int32 Release(const FString& Holder, const FString& Id)
{
	FScopeLock Lock(&Mutex());
	Expire();
	return Leases().RemoveAll([&](const FLease& Lease) { return Lease.Holder == Holder && (Id.IsEmpty() || Lease.Id == Id); });
}

TArray<FLease> List()
{
	FScopeLock Lock(&Mutex());
	Expire();
	return Leases();
}

bool Blocking(const FString& Holder, const FNamed& Named, FLease& Out)
{
	FScopeLock Lock(&Mutex());
	Expire();
	for (const FLease& Lease : Leases())
	{
		if (Lease.Holder == Holder)
		{
			continue;
		}
		for (const FString& Held : Lease.Targets)
		{
			const bool bHit = Named.Paths.ContainsByPredicate([&](const FString& Path) { return Covers(Held, Path); }) ||
				Named.Actors.ContainsByPredicate([&](const FString& Actor) { return Covers(Held, TEXT("actor:") + Actor); });
			if (bHit)
			{
				Out = Lease;
				return true;
			}
		}
	}
	return false;
}

FString Refusal(const FMcpCapabilityPrincipal& Caller, const TSharedPtr<FJsonObject>& Payload)
{
	FLease Held;
	if (!Blocking(Caller.Identity, NamedBy(Payload), Held))
	{
		return FString();
	}
	// The lease's other targets, holder and note may name or describe work outside a held caller's paths.
	if (Caller.IsPathRestricted())
	{
		return FString::Printf(TEXT("Another caller holds a lease on what this write names (lease %s, %.0f s left). Wait for its release, or work elsewhere."),
			*Held.Id, FMath::Max(0.0, Held.ExpiresAt - FPlatformTime::Seconds()));
	}
	return FString::Printf(TEXT("%s holds a lease on %s (lease %s, %.0f s left%s): this write names it. Wait for its release, or work elsewhere."),
		*Held.Holder, *FString::Join(Held.Targets, TEXT(", ")), *Held.Id, FMath::Max(0.0, Held.ExpiresAt - FPlatformTime::Seconds()),
		Held.Note.IsEmpty() ? TEXT("") : *(TEXT(": ") + Held.Note));
}

TSharedPtr<FJsonObject> ToJson(const FLease& Lease)
{
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("id"), Lease.Id);
	Out->SetStringField(TEXT("holder"), Lease.Holder);
	TArray<TSharedPtr<FJsonValue>> Targets;
	for (const FString& Target : Lease.Targets)
	{
		Targets.Add(MakeShared<FJsonValueString>(Target));
	}
	Out->SetArrayField(TEXT("targets"), Targets);
	if (!Lease.Note.IsEmpty())
	{
		Out->SetStringField(TEXT("note"), Lease.Note);
	}
	Out->SetNumberField(TEXT("secondsLeft"), FMath::Max(0.0, FMath::RoundToDouble(Lease.ExpiresAt - FPlatformTime::Seconds())));
	return Out;
}

TSharedPtr<FJsonObject> ToJsonFor(const FLease& Lease, const FMcpCapabilityPrincipal& Viewer)
{
	if (!Viewer.IsPathRestricted() || Lease.Holder == Viewer.Identity)
	{
		return ToJson(Lease);
	}
	FLease Shown = Lease;
	Shown.Holder = TEXT("another caller");
	Shown.Note.Reset();
	// A path inside one of its prefixes, or a folder above one (such a lease holds its writes too), judged by its package
	// as a write is held to it. An actor label may name an actor in any level, so it is never shown.
	Shown.Targets.RemoveAll([&Viewer](const FString& Target)
	{
		return IsActor(Target) || !Viewer.AllowedPathPrefixes.ContainsByPredicate([Leased = Normal(Target)](const FString& Prefix)
		{
			return McpCapabilityAuthorization::IsPathWithinPrefix(Leased, Prefix) ||
				McpCapabilityAuthorization::IsPathWithinPrefix(Prefix, Leased);
		});
	});
	if (Shown.Targets.IsEmpty())
	{
		return nullptr;
	}
	return ToJson(Shown);
}

TArray<TSharedPtr<FJsonValue>> ShownTo(const TArray<FLease>& Leases, const FMcpCapabilityPrincipal& Viewer)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	for (const FLease& Lease : Leases)
	{
		if (const TSharedPtr<FJsonObject> Shown = ToJsonFor(Lease, Viewer))
		{
			Out.Add(MakeShared<FJsonValueObject>(Shown));
		}
	}
	return Out;
}
} // namespace McpLeases
