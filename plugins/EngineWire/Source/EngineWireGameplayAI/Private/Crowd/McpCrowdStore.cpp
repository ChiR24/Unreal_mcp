// Copyright (c) 2025 EngineWire Contributors

#include "Crowd/McpCrowd.h"

#include "Common/McpActorStore.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"

namespace McpCrowd
{
bool ReadPlan(AActor* Actor, FStored& Out, FString& Error)
{
	using McpActorStore::Array;
	TArray<FName> RowActivities;
	TArray<int32> RowFrom, RowTo, RowAgents;
	if (!Array<FName>(Actor, TEXT("CrowdRowActivities"), &RowActivities, nullptr) || !Array<int32>(Actor, TEXT("CrowdRowFrom"), &RowFrom, nullptr) ||
		!Array<int32>(Actor, TEXT("CrowdRowTo"), &RowTo, nullptr) || !Array<int32>(Actor, TEXT("CrowdRowAgents"), &RowAgents, nullptr) ||
		!Array<FVector>(Actor, TEXT("CrowdHomes"), &Out.Homes, nullptr) || !Array<FVector>(Actor, TEXT("CrowdTargets"), &Out.Targets, nullptr) ||
		!Array<double>(Actor, TEXT("CrowdYaws"), &Out.Yaws, nullptr) || !Array<FName>(Actor, TEXT("CrowdActivities"), &Out.Activities, nullptr) ||
		!McpActorStore::Number(Actor, TEXT("CrowdSecondsPerHour"), Out.SecondsPerHour) || !McpActorStore::Number(Actor, TEXT("CrowdStartHour"), Out.StartHour))
	{
		Error = FString::Printf(TEXT("%s has no CrowdSchedule behaviour (plan_crowd_schedule makes one)."), *Actor->GetActorLabel());
		return false;
	}
	McpActorStore::Number(Actor, TEXT("CrowdWalkCmS"), Out.WalkCmS);
	McpActorStore::Number(Actor, TEXT("CrowdArrivePercent"), Out.ArrivePercent);
	if (RowActivities.Num() != RowFrom.Num() || RowFrom.Num() != RowTo.Num() || RowTo.Num() != RowAgents.Num() || RowActivities.IsEmpty())
	{
		Error = FString::Printf(TEXT("%s holds no schedule: its %d row activities, %d from, %d to and %d agents disagree."), *Actor->GetActorLabel(),
			RowActivities.Num(), RowFrom.Num(), RowTo.Num(), RowAgents.Num());
		return false;
	}
	for (int32 Index = 0; Index < RowActivities.Num(); ++Index)
	{
		FRow Row;
		Row.Activity = FGameplayTag::RequestGameplayTag(RowActivities[Index], false);
		Row.From = RowFrom[Index];
		Row.To = RowTo[Index];
		Row.Agents = RowAgents[Index];
		if (!Row.Activity.IsValid())
		{
			Error = FString::Printf(TEXT("%s's schedule names %s, which is no longer a gameplay tag of this project."), *Actor->GetActorLabel(), *RowActivities[Index].ToString());
			return false;
		}
		Out.Schedule.Rows.Add(Row);
	}
	Split(Out.Schedule);
	const int32 Cells = Out.Homes.Num() * Out.Schedule.Periods.Num();
	if (Out.Targets.Num() != Cells || Out.Yaws.Num() != Cells || Out.Activities.Num() != Cells)
	{
		Error = FString::Printf(TEXT("%s holds %d targets for %d agents over %d periods."), *Actor->GetActorLabel(), Out.Targets.Num(), Out.Homes.Num(), Out.Schedule.Periods.Num());
		return false;
	}
	return true;
}

void WritePlan(AActor* Actor, const FSite& Site, const FSchedule& Schedule, const FDay& Day, double SecondsPerHour, double StartHour,
	double ArrivePercent)
{
	using McpActorStore::Array;
	Actor->Modify();
	const int32 Agents = Day.Homes.Num(), Periods = Schedule.Periods.Num();
	TArray<FName> RowActivities, Activities;
	TArray<int32> RowFrom, RowTo, RowAgents, MinutePeriod;
	for (const FRow& Row : Schedule.Rows)
	{
		RowActivities.Add(Row.Activity.GetTagName());
		RowFrom.Add(Row.From);
		RowTo.Add(Row.To);
		RowAgents.Add(Row.Agents);
	}
	TArray<FVector> Targets;
	TArray<double> Yaws, PeriodFrom;
	for (int32 A = 0; A < Agents; ++A)
	{
		for (int32 P = 0; P < Periods; ++P)
		{
			const int32 Slot = Day.Slot[P][A];
			if (Slot == INDEX_NONE)
			{
				Targets.Add(Day.Homes[A]);
				Yaws.Add(0.0);
				Activities.Add(NAME_None);
				continue;
			}
			const McpSmartObjects::FSlot& Taken = Site.Level.Slots[Slot];
			Targets.Add(Site.Stand[Slot]);
			Yaws.Add(Taken.World.Rotator().Yaw);
			// The activity the flow sent the agent there for: a slot serving several runs the mix the plan staffed.
			const int32 Doing = Day.Activity.IsValidIndex(P) && Day.Activity[P].IsValidIndex(A) ? Day.Activity[P][A] : INDEX_NONE;
			Activities.Add(Schedule.Activities.IsValidIndex(Doing) ? Schedule.Activities[Doing].GetTagName() : NAME_None);
		}
	}
	for (int32 Minute = 0; Minute < 24 * 60; ++Minute)
	{
		MinutePeriod.Add(PeriodAt(Schedule, Minute));
	}
	Array<FName>(Actor, TEXT("CrowdRowActivities"), nullptr, &RowActivities);
	Array<int32>(Actor, TEXT("CrowdRowFrom"), nullptr, &RowFrom);
	Array<int32>(Actor, TEXT("CrowdRowTo"), nullptr, &RowTo);
	Array<int32>(Actor, TEXT("CrowdRowAgents"), nullptr, &RowAgents);
	Array<FVector>(Actor, TEXT("CrowdHomes"), nullptr, &Day.Homes);
	Array<FVector>(Actor, TEXT("CrowdTargets"), nullptr, &Targets);
	Array<double>(Actor, TEXT("CrowdYaws"), nullptr, &Yaws);
	Array<FName>(Actor, TEXT("CrowdActivities"), nullptr, &Activities);
	Array<int32>(Actor, TEXT("CrowdMinutePeriod"), nullptr, &MinutePeriod);
	McpActorStore::SetNumber(Actor, TEXT("CrowdPeriods"), Periods);
	McpActorStore::SetNumber(Actor, TEXT("CrowdAgents"), Agents);
	McpActorStore::SetNumber(Actor, TEXT("CrowdSecondsPerHour"), SecondsPerHour);
	McpActorStore::SetNumber(Actor, TEXT("CrowdStartHour"), StartHour);
	McpActorStore::SetNumber(Actor, TEXT("CrowdWalkCmS"), Site.WalkCmS);
	McpActorStore::SetNumber(Actor, TEXT("CrowdArrivePercent"), ArrivePercent);
	Actor->MarkPackageDirty();
}

bool Point(UWorld* World, const TSharedPtr<FJsonValue>& Value, FVector& Out, FString& Error)
{
	const TArray<TSharedPtr<FJsonValue>>* Xyz = nullptr;
	if (Value.IsValid() && Value->TryGetArray(Xyz) && Xyz->Num() == 3)
	{
		Out = FVector((*Xyz)[0]->AsNumber(), (*Xyz)[1]->AsNumber(), (*Xyz)[2]->AsNumber());
		return true;
	}
	const TSharedPtr<FJsonObject>* Object = nullptr;
	if (Value.IsValid() && Value->TryGetObject(Object))
	{
		Out = FVector((*Object)->GetNumberField(TEXT("x")), (*Object)->GetNumberField(TEXT("y")), (*Object)->GetNumberField(TEXT("z")));
		return true;
	}
	const FString Name = Value.IsValid() ? Value->AsString() : FString();
	const AActor* Actor = Name.IsEmpty() ? nullptr : FindActorByNameInWorldForMcp(World, Name, false);
	if (!Actor)
	{
		Error = FString::Printf(TEXT("'%s' is no actor in the level, nor an [x, y, z] point."), *Name);
		return false;
	}
	Out = Actor->GetActorLocation();
	return true;
}

const FName AgentTag(TEXT("McpCrowdAgent"));

void RemoveAgents(UWorld& World, const FString& Prefix, const TSharedPtr<FJsonObject>& Out)
{
	TArray<AActor*> Old;
	for (TActorIterator<AActor> It(&World); It; ++It)
	{
		if (McpCapabilityPrincipal::ActiveRequestPermitsObject(*It) && It->ActorHasTag(AgentTag) && It->GetActorLabel().StartsWith(Prefix))
		{
			Old.Add(*It);
		}
	}
	for (AActor* Each : Old)
	{
		World.EditorDestroyActor(Each, true);
	}
	if (McpHandlerUtils::HasLevelOutsideCaller(&World))
	{
		Out->SetStringField(TEXT("leftOut"), McpHandlerUtils::LeftOutMessage);
	}
}
} // namespace McpCrowd
