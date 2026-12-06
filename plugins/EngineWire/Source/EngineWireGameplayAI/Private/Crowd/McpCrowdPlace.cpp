// Copyright (c) 2025 EngineWire Contributors
//
// manage_ai place_smart_objects: gives actors smart object slots for activities. Each actor named gets a Smart Object
// component with its own definition asset (SOD_<label>); its slots are the spots given, or, given a count, spots found
// round the actor: candidates every 5 degrees on a ring just outside its bounds, kept where the navmesh is under them,
// an agent's capsule fits and the navmesh joins them, then the count chosen spread out (farthest-point sampling) and
// facing the actor. The result is proven with verify_smart_objects.

#include "Crowd/McpCrowd.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Pawn.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "ScopedTransaction.h"

namespace McpCrowd
{
namespace
{
struct FSpot
{
	FVector At;
	double Yaw;
};

// Why candidate spots were turned down, for the refusal.
struct FTurnedDown
{
	int32 OffNavmesh = 0, Blocked = 0, Cut = 0;
};

// Clear standing spots round Owner, Count of them as far apart as they go.
TArray<FSpot> Around(UWorld* World, AActor* Owner, int32 Count, double Radius, double HalfHeight, FTurnedDown& Down)
{
	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	FVector Centre, Extent;
	Owner->GetActorBounds(true, Centre, Extent);
	const double Ring = FMath::Max(Extent.X, Extent.Y) + Radius + 10.0;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(McpCrowdPlace), false);
	Params.AddIgnoredActor(Owner);
	for (TActorIterator<APawn> It(World); It; ++It)
	{
		Params.AddIgnoredActor(*It);
	}
	const FCollisionShape Capsule = FCollisionShape::MakeCapsule(static_cast<float>(Radius * 0.9), static_cast<float>(FMath::Max(Radius, HalfHeight - 2.0)));
	TArray<FSpot> Candidates;
	for (int32 Step = 0; Step < 72 && NavSys; ++Step)
	{
		const double Angle = FMath::DegreesToRadians(Step * 5.0);
		const FVector Want = Centre + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0) * Ring - FVector(0.0, 0.0, Extent.Z);
		FNavLocation On;
		if (!NavSys->ProjectPointToNavigation(Want, On, FVector(Radius, Radius, Extent.Z + HalfHeight * 2.0)) || FVector::Dist2D(On.Location, Want) > Radius)
		{
			++Down.OffNavmesh;
			continue;
		}
		if (World->OverlapBlockingTestByChannel(On.Location + FVector(0.0, 0.0, HalfHeight + 10.0), FQuat::Identity, ECC_Pawn, Capsule, Params))
		{
			++Down.Blocked;
			continue;
		}
		if (Candidates.Num())
		{
			const UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(World, Candidates[0].At, On.Location);
			if (!(Path && Path->IsValid() && !Path->IsPartial()))
			{
				++Down.Cut;
				continue;
			}
		}
		Candidates.Add({On.Location, (Centre - On.Location).Rotation().Yaw});
	}
	// Farthest-point sampling: start at the first, then each time the candidate farthest from those taken.
	TArray<FSpot> Out;
	TArray<double> Near;
	Near.Init(TNumericLimits<double>::Max(), Candidates.Num());
	for (int32 Pick = 0; Pick < Count && Pick < Candidates.Num(); ++Pick)
	{
		int32 Best = 0;
		if (Pick)
		{
			for (int32 C = 1; C < Candidates.Num(); ++C)
			{
				Best = Near[C] > Near[Best] ? C : Best;
			}
			if (Near[Best] < 2.0 * Radius * 0.9)
			{
				break;  // no room for one more agent
			}
		}
		Out.Add(Candidates[Best]);
		for (int32 C = 0; C < Candidates.Num(); ++C)
		{
			Near[C] = FMath::Min(Near[C], FVector::Dist2D(Candidates[C].At, Candidates[Best].At));
		}
	}
	return Out;
}
} // namespace

bool HandlePlaceSmartObjects(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	const auto Refuse = [&](const FString& Code, const FString& Message)
	{
		Bridge.SendAutomationError(Socket, RequestId, Message, Code);
		return true;
	};
	if (!World || GEditor->PlayWorld)
	{
		return Refuse(World ? TEXT("PIE_ACTIVE") : TEXT("NO_WORLD"), World ? TEXT("Stop Play In Editor first: the level cannot change while it plays.") : TEXT("No editor level is open."));
	}
	const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
	if (!Payload->TryGetArrayField(TEXT("objects"), Entries) || Entries->IsEmpty())
	{
		return Refuse(TEXT("INVALID_ARGUMENT"), TEXT("objects is required: [{actor, activity, slots or spots}]."));
	}
	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	const ARecastNavMesh* NavMesh = NavSys ? Cast<ARecastNavMesh>(NavSys->GetDefaultNavDataInstance(FNavigationSystem::DontCreate)) : nullptr;
	const double Radius = FMath::Clamp(GetJsonNumberField(Payload, TEXT("agentRadiusCm"), NavMesh ? NavMesh->AgentRadius : 34.0), 1.0, 500.0);
	const double HalfHeight = FMath::Clamp(GetJsonNumberField(Payload, TEXT("agentHalfHeightCm"), NavMesh ? 0.5 * NavMesh->AgentHeight : 88.0), 1.0, 500.0);
	const FString Folder = GetJsonStringField(Payload, TEXT("definitionFolder"), TEXT("/Game/AI/SmartObjects"));

	// Everything is checked before anything changes.
	struct FWork
	{
		AActor* Owner;
		TArray<McpSmartObjects::FSlotSpec> Slots;
		TArray<FString> Tags;
		FString Path;
	};
	TArray<FWork> Work;
	FString Error;
	for (int32 Index = 0; Index < Entries->Num(); ++Index)
	{
		const TSharedPtr<FJsonObject>* Entry = nullptr;
		if (!(*Entries)[Index]->TryGetObject(Entry))
		{
			return Refuse(TEXT("INVALID_ARGUMENT"), FString::Printf(TEXT("objects[%d] is no object."), Index));
		}
		const FString Label = GetJsonStringField(*Entry, TEXT("actor"));
		AActor* Owner = Label.IsEmpty() ? nullptr : FindActorByNameInWorldForMcp(World, Label, false);
		if (!Owner)
		{
			return Refuse(TEXT("ACTOR_NOT_FOUND"), FString::Printf(TEXT("objects[%d].actor names '%s', which is no actor in the level."), Index, *Label));
		}
		TArray<FString> Names;
		const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
		if ((*Entry)->TryGetArrayField(TEXT("activities"), List))
		{
			for (const TSharedPtr<FJsonValue>& Each : *List)
			{
				Names.Add(Each->AsString());
			}
		}
		FString One;
		if ((*Entry)->TryGetStringField(TEXT("activity"), One))
		{
			Names.Add(One);
		}
		// Checked only: a tag the project lacks is added to its ini in the write below, not while checking.
		for (const FString& Name : Names)
		{
			if (!McpSmartObjects::TagNameValid(Name, Error))
			{
				return Refuse(TEXT("INVALID_ARGUMENT"), FString::Printf(TEXT("objects[%d]: %s"), Index, *Error));
			}
		}
		if (Names.IsEmpty())
		{
			return Refuse(TEXT("INVALID_ARGUMENT"), FString::Printf(TEXT("objects[%d] needs activity or activities: the gameplay tags its slots are for."), Index));
		}
		// Each object gets a definition of its own: two labels that come to one asset name ("A B", "A_B") are refused.
		const FString Path = Folder / (TEXT("SOD_") + Owner->GetActorLabel().Replace(TEXT(" "), TEXT("_")));
		if (const FWork* Same = Work.FindByPredicate([&](const FWork& W) { return W.Path == Path; }))
		{
			return Refuse(TEXT("INVALID_ARGUMENT"), FString::Printf(TEXT("objects[%d] (%s) and %s would share the definition %s: rename one."), Index, *Owner->GetActorLabel(), *Same->Owner->GetActorLabel(), *Path));
		}
		FWork& Item = Work.Add_GetRef({Owner, {}, Names, Path});
		const FTransform Frame = Owner->GetRootComponent() ? Owner->GetRootComponent()->GetComponentTransform() : Owner->GetActorTransform();
		const auto AddSlot = [&](const FVector& WorldAt, double WorldYaw)
		{
			McpSmartObjects::FSlotSpec Spec;
			Spec.Offset = Frame.InverseTransformPosition(WorldAt);
			Spec.Yaw = FRotator::NormalizeAxis(WorldYaw - Frame.Rotator().Yaw);
			Spec.Name = FString::Printf(TEXT("Slot%d"), Item.Slots.Num());
			Item.Slots.Add(Spec);
		};
		const TArray<TSharedPtr<FJsonValue>>* Spots = nullptr;
		if ((*Entry)->TryGetArrayField(TEXT("spots"), Spots))
		{
			for (const TSharedPtr<FJsonValue>& Spot : *Spots)
			{
				const TSharedPtr<FJsonObject>* Fields = nullptr;
				FVector Local;
				if (!Spot->TryGetObject(Fields) || !Point(World, (*Fields)->TryGetField(TEXT("offset")), Local, Error))
				{
					return Refuse(TEXT("INVALID_ARGUMENT"), FString::Printf(TEXT("objects[%d].spots entries are {offset: [x, y, z] on the actor, yaw}."), Index));
				}
				AddSlot(Frame.TransformPosition(Local), GetJsonNumberField(*Fields, TEXT("yaw"), 0.0) + Frame.Rotator().Yaw);
			}
		}
		else
		{
			const int32 Count = FMath::Clamp(static_cast<int32>(GetJsonNumberField(*Entry, TEXT("slots"), 1.0)), 1, 64);
			FTurnedDown Down;
			const TArray<FSpot> Found = Around(World, Owner, Count, Radius, HalfHeight, Down);
			if (Found.Num() < Count)
			{
				return Refuse(TEXT("NO_ROOM"), FString::Printf(TEXT("Only %d of %d agents find a clear spot round %s: of 72 spots on a ring %.0f cm out, %d have no navmesh, %d have no room for the agent's capsule and %d are not joined to the rest."),
					Found.Num(), Count, *Owner->GetActorLabel(), Radius + 10.0, Down.OffNavmesh, Down.Blocked, Down.Cut));
			}
			for (const FSpot& Spot : Found)
			{
				AddSlot(Spot.At, Spot.Yaw);
			}
		}
	}

	TArray<TSharedPtr<FJsonValue>> Rows;
	TArray<FString> Labels;
	// One undo step for the components; an object that fails names the ones written before it.
	const FScopedTransaction Transaction(NSLOCTEXT("EngineWire", "PlaceSmartObjects", "Place Smart Objects"));
	TArray<FString> AddedTags; // new to the project's tag table: taken back out if a write is refused
	for (FWork& Item : Work)
	{
		FGameplayTagContainer Activities;
		bool bTags = true;
		for (const FString& Name : Item.Tags)
		{
			const FGameplayTag Tag = McpSmartObjects::Tag(Name, Error, &AddedTags);
			Activities.AddTag(Tag);
			bTags &= Tag.IsValid();
		}
		for (McpSmartObjects::FSlotSpec& Spec : Item.Slots)
		{
			Spec.Activities = Activities;
		}
		FString Behaviour;
		UObject* Definition = bTags ? McpSmartObjects::WriteDefinition(Item.Path, Item.Slots, GetJsonStringField(Payload, TEXT("behaviorClass")), Behaviour, Error) : nullptr;
		if (!Definition || !McpSmartObjects::Attach(Item.Owner, Definition, Error))
		{
			McpSmartObjects::ForgetTags(AddedTags);
			return Refuse(TEXT("WRITE_FAILED"), Labels.IsEmpty() ? Error : FString::Printf(TEXT("%s (written before it, undo takes them back: %s)"), *Error, *FString::Join(Labels, TEXT(", "))));
		}
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("actor"), Item.Owner->GetActorLabel());
		Row->SetStringField(TEXT("definition"), Definition->GetPathName());
		Row->SetNumberField(TEXT("slots"), Item.Slots.Num());
		if (!Behaviour.IsEmpty())
		{
			Row->SetStringField(TEXT("behavior"), Behaviour);
		}
		Rows.Add(MakeShared<FJsonValueObject>(Row));
		Labels.Add(Item.Owner->GetActorLabel());
	}
	const TSharedPtr<FJsonObject> Check = MakeShared<FJsonObject>(*Payload);
	TArray<TSharedPtr<FJsonValue>> Only;
	for (const FString& Label : Labels)
	{
		Only.Add(MakeShared<FJsonValueString>(Label));
	}
	Check->SetArrayField(TEXT("objects"), Only);
	FJudged Judged;
	if (!JudgeObjects(World, Check, Judged))
	{
		return Refuse(Judged.ErrorCode, FString::Printf(TEXT("The slots are placed, but verify_smart_objects could not judge them: %s"), *Judged.Message));
	}
	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetArrayField(TEXT("objects"), Rows);
	Result->SetStringField(TEXT("verdict"), Judged.Result->GetStringField(TEXT("verdict")));
	Result->SetObjectField(TEXT("verify"), Judged.Result);
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Smart object slots on %d actor(s); verify_smart_objects: %s"), Work.Num(), *Judged.Message), Result);
	return true;
}
} // namespace McpCrowd
