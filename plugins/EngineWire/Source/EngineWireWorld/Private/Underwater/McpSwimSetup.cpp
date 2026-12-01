// Copyright (c) 2025 EngineWire Contributors
//
// build_environment setup_swimming: makes the level's water swimmable. Each water body gets water physics volumes whose
// top is its surface (a lake or ocean one box; a river a chain of boxes along its course, each short enough that the
// surface falls no more than the tolerance along it), and the underwater look its type's defaults give. With a Character
// Blueprint, the character can swim and gets the Oxygen behaviour (Resources/Recipes/Character/Oxygen.json). The result
// is then judged by verify_underwater.

#include "Underwater/McpUnderwater.h"

#include "Components/SplineComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Volume/McpVolumeGeometry.h"
#include "Editor.h"
#include "EditorAssetLibrary.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PhysicsVolume.h"
#include "Water/McpWaterScene.h"

namespace McpEnvironmentHandlers
{
ENGINEWIRE_API void McpApplyWaterBodyDefaults(AActor* WaterActor, TSharedPtr<FJsonObject> Resp);
}

namespace McpUnderwater
{
namespace
{
// Ground under a box of the water: the lowest of downward traces across it, so the volume reaches the deepest bed. The
// traces ask what blocks a pawn, as the swimmer meets it; the water's own collision only overlaps pawns, so it is passed.
double Bed(UWorld* World, const FVector& Centre, const FVector& Along, double HalfLength, double HalfWidth, double Surface, double Fallback)
{
	const FVector Across(-Along.Y, Along.X, 0.0);
	double Lowest = TNumericLimits<double>::Max();
	FCollisionQueryParams Params(SCENE_QUERY_STAT(McpSwimBed), true);
	for (int32 I = -2; I <= 2; ++I)
	{
		for (int32 J = -2; J <= 2; ++J)
		{
			const FVector At = Centre + Along * (HalfLength * I / 2.0) + Across * (HalfWidth * J / 2.0);
			FHitResult Hit;
			if (World->LineTraceSingleByChannel(Hit, FVector(At.X, At.Y, Surface), FVector(At.X, At.Y, Surface - 100000.0), ECC_Pawn, Params))
			{
				Lowest = FMath::Min(Lowest, Hit.ImpactPoint.Z);
			}
		}
	}
	// Into the bed, so a swimmer at the bottom stays in water; with no ground under it, as deep as the body says.
	return FMath::Min(Lowest < TNumericLimits<double>::Max() ? Lowest : Fallback, Surface - 100.0) - 50.0;
}

APhysicsVolume* Box(UWorld* World, const FString& Label, const FString& Tag, const FVector& Centre, double Yaw, const FVector& Extent)
{
	APhysicsVolume* Volume = VolumeHelpers::SpawnVolumeActor<APhysicsVolume>(World, Label, Centre, FRotator(0.0, Yaw, 0.0), Extent);
	if (Volume)
	{
		Volume->bWaterVolume = true;
		Volume->FluidFriction = 0.3f;
		Volume->Priority = 1;  // above a level-wide physics volume, so the water wins inside it
		Volume->Tags.AddUnique(FName(*Tag));
	}
	return Volume;
}

// The body's volumes, replacing those an earlier run made for it.
int32 Fill(UWorld* World, const McpWater::FBody& Body, double ToleranceCm, TArray<TSharedPtr<FJsonValue>>& Made)
{
	const FString Name = Body.Actor->GetActorLabel();
	const FString Tag = TEXT("McpSwim:") + Name;
	TArray<AActor*> Old;
	for (TActorIterator<APhysicsVolume> It(World); It; ++It)
	{
		if (It->Tags.Contains(FName(*Tag)))
		{
			Old.Add(*It);
		}
	}
	for (AActor* Each : Old)
	{
		World->EditorDestroyActor(Each, true);
	}
	TArray<APhysicsVolume*> Volumes;
	if (Body.Kind == McpWater::EKind::River && Body.Spline)
	{
		const double Length = Body.Spline->GetSplineLength();
		double From = 0.0;
		for (int32 Piece = 0; From < Length - 1.0 && Piece < 256; ++Piece)
		{
			// Grow the piece while its surface drops less than twice the tolerance (its mid height is then within it).
			const double StartZ = Body.Spline->GetLocationAtDistanceAlongSpline(From, ESplineCoordinateSpace::World).Z;
			double To = FMath::Min(Length, From + 200.0);
			while (To < Length && To - From < 5000.0 &&
				FMath::Abs(Body.Spline->GetLocationAtDistanceAlongSpline(FMath::Min(Length, To + 100.0), ESplineCoordinateSpace::World).Z - StartZ) <= 2.0 * ToleranceCm)
			{
				To = FMath::Min(Length, To + 100.0);
			}
			const FVector A = Body.Spline->GetLocationAtDistanceAlongSpline(From, ESplineCoordinateSpace::World);
			const FVector B = Body.Spline->GetLocationAtDistanceAlongSpline(To, ESplineCoordinateSpace::World);
			const float Key = Body.Spline->GetInputKeyAtDistanceAlongSpline(0.5 * (From + To));
			const double HalfWidth = 0.5 * McpWater::MetadataAt(Body, TEXT("RiverWidth"), Key, 1024.0);
			const FVector Along = (B - A).GetSafeNormal2D();
			const double Surface = 0.5 * (A.Z + B.Z);
			// Each box runs half a width past its ends, so the outside of a bend has no gap between two boxes.
			const double HalfLength = 0.5 * FVector::Dist2D(A, B) + HalfWidth;
			const FVector Mid = 0.5 * (A + B);
			const double Bottom = Bed(World, Mid, Along, HalfLength, HalfWidth, Surface, Surface - McpWater::MetadataAt(Body, TEXT("Depth"), Key, 400.0));
			const FVector Centre(Mid.X, Mid.Y, 0.5 * (Surface + Bottom));
			Volumes.Add(Box(World, FString::Printf(TEXT("%s_Swim_%d"), *Name, Piece), Tag, Centre, Along.Rotation().Yaw,
				FVector(HalfLength, HalfWidth, 0.5 * (Surface - Bottom))));
			From = To;
		}
	}
	else
	{
		const FBox Bounds = Body.Actor->GetComponentsBoundingBox(true);
		const FVector Mid = Bounds.GetCenter();
		const double Surface = McpWater::SurfaceZ(Body, Mid);
		const FVector Half = Bounds.GetExtent();
		const double Bottom = Bed(World, FVector(Mid.X, Mid.Y, Surface), FVector::ForwardVector, Half.X, Half.Y, Surface,
			FMath::Min(Bounds.Min.Z, Surface - McpWater::MetadataAt(Body, TEXT("Depth"), 0.f, 400.0)));
		Volumes.Add(Box(World, Name + TEXT("_Swim"), Tag, FVector(Mid.X, Mid.Y, 0.5 * (Surface + Bottom)), 0.0,
			FVector(Half.X, Half.Y, 0.5 * (Surface - Bottom))));
	}
	for (const APhysicsVolume* Volume : Volumes)
	{
		if (Volume)
		{
			Made.Add(MakeShared<FJsonValueString>(Volume->GetActorLabel()));
		}
	}
	return Volumes.Num();
}
} // namespace

bool HandleSetupSwimming(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!World || GEditor->PlayWorld)
	{
		Bridge.SendAutomationError(Socket, RequestId, World ? TEXT("Stop Play In Editor first: the level cannot change while it plays.") : TEXT("No editor level is open."), World ? TEXT("PIE_ACTIVE") : TEXT("NO_WORLD"));
		return true;
	}
	McpWater::FScene Scene;
	McpWater::Read(World, Scene);
	TSet<AActor*> Only;
	const TArray<TSharedPtr<FJsonValue>>* Names = nullptr;
	if (Payload->TryGetArrayField(TEXT("waterBodies"), Names))
	{
		for (const TSharedPtr<FJsonValue>& Name : *Names)
		{
			AActor* Actor = FindActorByNameInWorldForMcp(World, Name->AsString(), false);
			if (!Actor || !Scene.Bodies.ContainsByPredicate([Actor](const McpWater::FBody& Body) { return Body.Actor == Actor; }))
			{
				Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("waterBodies names '%s', which is no water body in the level."), *Name->AsString()), TEXT("ACTOR_NOT_FOUND"));
				return true;
			}
			Only.Add(Actor);
		}
	}
	UBlueprint* Character = nullptr;
	const FString CharacterPath = GetJsonStringField(Payload, TEXT("characterPath"));
	if (!CharacterPath.IsEmpty())
	{
		Character = LoadObject<UBlueprint>(nullptr, *CharacterPath);
		if (!Character || !Character->GeneratedClass || !Character->GeneratedClass->IsChildOf(ACharacter::StaticClass()))
		{
			Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s is no Character Blueprint, and only a Character swims."), *CharacterPath), TEXT("NOT_A_CHARACTER"));
			return true;
		}
	}
	if (Scene.Bodies.Num() == 0 && !Character)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("The level has no water bodies to swim in (build_environment create_water_body adds one)."), TEXT("NO_WATER"));
		return true;
	}
	const double Tolerance = FMath::Clamp(GetJsonNumberField(Payload, TEXT("surfaceToleranceCm"), 25.0), 5.0, 1000.0);
	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> Made;
	int32 Bodies = 0;
	for (const McpWater::FBody& Body : Scene.Bodies)
	{
		if (Only.Num() && !Only.Contains(Body.Actor))
		{
			continue;
		}
		Fill(World, Body, Tolerance, Made);
		if (GetJsonBoolField(Payload, TEXT("underwaterLook"), true))
		{
			McpEnvironmentHandlers::McpApplyWaterBodyDefaults(Body.Actor, Result);
		}
		++Bodies;
	}
	Result->SetArrayField(TEXT("volumes"), Made);
	Result->SetNumberField(TEXT("bodies"), Bodies);
	if (Character)
	{
		const double Breath = FMath::Max(1.0, GetJsonNumberField(Payload, TEXT("breathSeconds"), 30.0));
		TMap<FString, TSharedPtr<FJsonValue>> Values;
		Values.Add(TEXT("Seconds"), MakeShared<FJsonValueNumber>(Breath));
		Values.Add(TEXT("Refill"), MakeShared<FJsonValueNumber>(FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("refillPerSecond"), 5.0))));
		Values.Add(TEXT("Damage"), MakeShared<FJsonValueNumber>(FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("drownDamagePerSecond"), 10.0))));
		if (!McpBlueprintBehaviour::AuthorRecipeFile(Bridge, RequestId, Socket, Character, TEXT("Character"), TEXT("Oxygen"), Values, Result))
		{
			return true;
		}
		// The class defaults after the compile: the character may swim, at the speed asked for.
		ACharacter* Defaults = Cast<ACharacter>(Character->GeneratedClass->GetDefaultObject());
		if (UCharacterMovementComponent* Movement = Defaults ? Defaults->GetCharacterMovement() : nullptr)
		{
			Movement->Modify();
			Movement->GetNavAgentPropertiesRef().bCanSwim = true;
			if (Payload->HasField(TEXT("swimSpeed")))
			{
				Movement->MaxSwimSpeed = static_cast<float>(FMath::Max(1.0, GetJsonNumberField(Payload, TEXT("swimSpeed"), 300.0)));
			}
			Result->SetNumberField(TEXT("swimSpeed"), Movement->MaxSwimSpeed);
		}
		Character->MarkPackageDirty();
		Result->SetBoolField(TEXT("saved"), UEditorAssetLibrary::SaveLoadedAsset(Character, false));
		Result->SetNumberField(TEXT("breathSeconds"), Breath);
	}
	// The verdict on what was built, with this character's breath and speed.
	const TSharedPtr<FJsonObject> Check = MakeShared<FJsonObject>();
	Check->SetStringField(TEXT("characterPath"), CharacterPath);
	for (const TCHAR* Field : {TEXT("cellCm"), TEXT("surfaceToleranceCm"), TEXT("maxCells"), TEXT("breathSeconds"), TEXT("swimSpeed")})
	{
		if (Payload->HasField(Field))
		{
			Check->SetNumberField(Field, GetJsonNumberField(Payload, Field, 0.0));
		}
	}
	FJudged Judged;
	if (!Judge(World, Check, Judged))
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The water is set up (%d volume(s)), but verify_underwater could not judge it: %s"), Made.Num(), *Judged.Message), Judged.ErrorCode);
		return true;
	}
	Result->SetObjectField(TEXT("verify"), Judged.Result);
	Result->SetStringField(TEXT("verdict"), Judged.Result->GetStringField(TEXT("verdict")));
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%d water volume(s) for %d water bod%s%s; verify_underwater: %s"),
		Made.Num(), Bodies, Bodies == 1 ? TEXT("y") : TEXT("ies"), Character ? TEXT(", and the character swims and holds its breath") : TEXT(""), *Judged.Message), Result);
	return true;
}
} // namespace McpUnderwater
