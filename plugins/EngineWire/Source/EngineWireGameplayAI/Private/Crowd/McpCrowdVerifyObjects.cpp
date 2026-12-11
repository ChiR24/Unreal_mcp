// Copyright (c) 2025 EngineWire Contributors
//
// manage_ai verify_smart_objects: whether an agent can use each of the level's smart object slots (a definition with
// slots, the slot enabled, standing on the navmesh, room for the agent's capsule there, reachable, not on top of another
// slot, an activity to be found by). Both crowd verifiers' handlers.

#include "Crowd/McpCrowdJudge.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "HAL/PlatformTime.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpCrowd
{
namespace
{
// The usable slots in groups the navmesh joins (each slot tested against one slot of each group so far); returns the
// group of each slot (INDEX_NONE when unusable) and the largest group.
int32 Groups(FSite& Site, TArray<int32>& Group)
{
	TArray<int32> First, Size;
	Group.Init(INDEX_NONE, Site.Stand.Num());
	for (int32 S = 0; S < Site.Stand.Num(); ++S)
	{
		if (!Site.Unusable[S].IsEmpty())
		{
			continue;
		}
		for (int32 G = 0; G < First.Num() && Group[S] == INDEX_NONE; ++G)
		{
			if (Site.PathCm(Site.Stand[First[G]], Site.Stand[S]) >= 0.0)
			{
				Group[S] = G;
				++Size[G];
			}
		}
		if (Group[S] == INDEX_NONE)
		{
			Group[S] = First.Num();
			First.Add(S);
			Size.Add(1);
		}
	}
	int32 Largest = 0;
	for (int32 G = 1; G < Size.Num(); ++G)
	{
		Largest = Size[G] > Size[Largest] ? G : Largest;
	}
	return Largest;
}
} // namespace

bool JudgeObjects(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FJudged& Out)
{
	using namespace Judging;
	const double Start = FPlatformTime::Seconds();
	FSite Site = Survey(World, SiteOptions(Payload, 600.0));
	if (Site.Level.Objects.IsEmpty())
	{
		Out.ErrorCode = TEXT("NO_SMART_OBJECTS");
		Out.Message = TEXT("The level has no Smart Object components (place_smart_objects gives actors slots).");
		return false;
	}
	FFinding NoDefinition, NoSlots, NoBehaviour, Disabled, OffNavmesh, Blocked, Unreachable, Crowded, Untagged;
	for (const McpSmartObjects::FObject& Object : Site.Level.Objects)
	{
		if (!Object.Definition)
		{
			NoDefinition.Add(Object.Owner->GetActorLocation(), Object.Label);
		}
		else if (!Object.SlotCount)
		{
			NoSlots.Add(Object.Owner->GetActorLocation(), Object.Label);
		}
	}
	// Reachable: from the point given, else within the largest group of slots the navmesh joins.
	FVector From;
	FString Why;
	const TSharedPtr<FJsonValue> FromField = Payload->TryGetField(TEXT("from"));
	const bool bFrom = FromField.IsValid();
	if (bFrom && !Point(World, FromField, From, Why))
	{
		Out.ErrorCode = TEXT("ACTOR_NOT_FOUND");
		Out.Message = FString::Printf(TEXT("from: %s"), *Why);
		return false;
	}
	TArray<int32> Group;
	const int32 Main = bFrom ? INDEX_NONE : Groups(Site, Group);
	TMap<FString, int32> ByActivity;
	int32 UsableCount = 0;
	const double Apart = 2.0 * Site.RadiusCm * 0.9;
	for (int32 S = 0; S < Site.Level.Slots.Num(); ++S)
	{
		const McpSmartObjects::FSlot& Slot = Site.Level.Slots[S];
		const FString& Unusable = Site.Unusable[S];
		if (!Slot.bBehaviour)
		{
			NoBehaviour.Add(Site.Stand[S], Slot.Name);
		}
		if (Unusable == TEXT("disabled"))
		{
			Disabled.Add(Site.Stand[S], Slot.Name);
			continue;
		}
		if (Unusable == TEXT("off_navmesh"))
		{
			OffNavmesh.Add(Site.Stand[S], Slot.Name);
			continue;
		}
		if (Unusable == TEXT("blocked"))
		{
			Blocked.Add(Site.Stand[S], Slot.Name);
			continue;
		}
		if (bFrom ? Site.PathCm(From, Site.Stand[S]) < 0.0 : Group[S] != Main)
		{
			Unreachable.Add(Site.Stand[S], Slot.Name);
			Site.Unusable[S] = TEXT("unreachable");
			continue;
		}
		++UsableCount;
		if (Slot.Activities.IsEmpty())
		{
			Untagged.Add(Site.Stand[S], Slot.Name);
		}
		for (const FGameplayTag& Tag : Slot.Activities)
		{
			++ByActivity.FindOrAdd(Tag.ToString());
		}
		for (int32 T = 0; T < S; ++T)
		{
			if (Site.Unusable[T].IsEmpty() && FVector::Dist2D(Site.Stand[S], Site.Stand[T]) < Apart && FMath::Abs(Site.Stand[S].Z - Site.Stand[T].Z) < Site.HalfHeightCm)
			{
				Crowded.Add(Site.Stand[S], FString::Printf(TEXT("%s and %s"), *Slot.Name, *Site.Level.Slots[T].Name));
			}
		}
	}
	TArray<TSharedPtr<FJsonValue>> Problems;
	Report(Problems, TEXT("no_definition"), NoDefinition, TEXT("Smart Object components with no definition asset: no agent can find them."));
	Report(Problems, TEXT("no_slots"), NoSlots, TEXT("Definitions with no slots: nothing to claim."));
	Report(Problems, TEXT("no_behavior"), NoBehaviour, TEXT("Slots with no behaviour definition, theirs or the definition's default: the engine refuses the definition, so no request finds them."));
	Report(Problems, TEXT("disabled"), Disabled, TEXT("Slots that start disabled."));
	Report(Problems, TEXT("off_navmesh"), OffNavmesh, FString::Printf(TEXT("Slots with no navmesh within %.0f cm: an agent cannot walk there."), Site.RadiusCm * 3.0));
	Report(Problems, TEXT("blocked"), Blocked, FString::Printf(TEXT("Slots where an agent's capsule (radius %.0f, half height %.0f) overlaps level geometry."), Site.RadiusCm, Site.HalfHeightCm));
	Report(Problems, TEXT("unreachable"), Unreachable, bFrom ? FString(TEXT("Slots with no navmesh path from from.")) : FString(TEXT("Slots the navmesh does not join to the largest group of slots.")));
	Report(Problems, TEXT("crowded"), Crowded, FString::Printf(TEXT("Slot pairs nearer than %.0f cm: two agents cannot use both at once."), Apart));
	Report(Problems, TEXT("untagged"), Untagged, TEXT("Usable slots with no activity tags: a request by activity never finds them."));

	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Result->SetArrayField(TEXT("problems"), Problems);
	Result->SetNumberField(TEXT("objects"), Site.Level.Objects.Num());
	Result->SetNumberField(TEXT("slots"), Site.Level.Slots.Num());
	Result->SetNumberField(TEXT("usable"), UsableCount);
	const TSharedPtr<FJsonObject> Activities = MakeShared<FJsonObject>();
	for (const TPair<FString, int32>& Each : ByActivity)
	{
		Activities->SetNumberField(Each.Key, Each.Value);
	}
	Result->SetObjectField(TEXT("byActivity"), Activities);
	if (bFrom)
	{
		Result->SetObjectField(TEXT("from"), McpFlowFieldNav::Spot(From));
	}
	Result->SetNumberField(TEXT("agentRadiusCm"), Site.RadiusCm);
	Result->SetNumberField(TEXT("ms"), FMath::RoundToInt((FPlatformTime::Seconds() - Start) * 1000.0));
	Out.Result = Result;
	Out.bOk = Problems.IsEmpty();
	Out.Message = Out.bOk ? FString::Printf(TEXT("%d smart objects, %d slots, all usable."), Site.Level.Objects.Num(), UsableCount)
		: FString::Printf(TEXT("%d smart objects, %d of %d slots usable; %d kinds of problem."), Site.Level.Objects.Num(), UsableCount, Site.Level.Slots.Num(), Problems.Num());
	return true;
}

namespace
{
bool Answer(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const TSharedPtr<FJsonObject>& Payload,
	bool (*Run)(UWorld*, const TSharedPtr<FJsonObject>&, FJudged&))
{
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	if (!World)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("No editor level is open."), TEXT("NO_WORLD"));
		return true;
	}
	FJudged Judged;
	if (!Run(World, Payload, Judged))
	{
		Bridge.SendAutomationError(Socket, RequestId, Judged.Message, Judged.ErrorCode);
		return true;
	}
	Bridge.SendAutomationResponse(Socket, RequestId, true, Judged.Message, Judged.Result);
	return true;
}
} // namespace

bool HandleVerifySmartObjects(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	return Answer(Bridge, RequestId, Socket, Payload, &JudgeObjects);
}

bool HandleVerifyCrowdSchedule(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	return Answer(Bridge, RequestId, Socket, Payload, &Judge);
}
} // namespace McpCrowd
