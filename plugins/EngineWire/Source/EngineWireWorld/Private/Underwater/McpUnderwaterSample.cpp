// Copyright (c) 2025 EngineWire Contributors
//
// The world read for the underwater actions: the swimmer a Character Blueprint makes, the level's water volumes, and
// the space around them sampled into McpAirReach cells.

#include "Underwater/McpUnderwater.h"

#include "Components/CapsuleComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/Reflection/McpReflectRead.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/DefaultPhysicsVolume.h"
#include "GameFramework/PhysicsVolume.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpUnderwater
{
bool ReadSwimmer(const FString& BlueprintPath, FSwimmer& Out, FString& OutError)
{
	UClass* Class = nullptr;
	if (UBlueprint* Blueprint = LoadObject<UBlueprint>(nullptr, *BlueprintPath))
	{
		Class = Blueprint->GeneratedClass;
	}
	else
	{
		Class = LoadObject<UClass>(nullptr, *(BlueprintPath.EndsWith(TEXT("_C")) ? BlueprintPath : BlueprintPath + TEXT("_C")));
	}
	const ACharacter* Character = Class ? Cast<ACharacter>(Class->GetDefaultObject()) : nullptr;
	if (!Character)
	{
		OutError = Class ? FString::Printf(TEXT("%s is no Character Blueprint, and only a Character swims."), *BlueprintPath)
			: FString::Printf(TEXT("No Blueprint at %s."), *BlueprintPath);
		return false;
	}
	Out.Name = Class->GetName();
	if (const UCharacterMovementComponent* Movement = Character->GetCharacterMovement())
	{
		Out.SwimSpeed = Movement->MaxSwimSpeed;
		Out.bCanSwim = Movement->CanEverSwim();
	}
	if (const UCapsuleComponent* Capsule = Character->GetCapsuleComponent())
	{
		Out.RadiusCm = Capsule->GetUnscaledCapsuleRadius();
	}
	Out.bHasOxygen = McpReflect::Field(Class, TEXT("MaxOxygen")) != nullptr;
	Out.BreathSeconds = McpReflect::Number(Character, Class, TEXT("MaxOxygen"), 0.0);
	return true;
}

TArray<APhysicsVolume*> WaterVolumes(UWorld* World)
{
	TArray<APhysicsVolume*> Out;
	for (TActorIterator<APhysicsVolume> It(World); It; ++It)
	{
		// The world's default physics volume has no brush and fills all space; it is water only in an underwater level.
		// A restricted caller reads only the volumes within its paths.
		if (It->bWaterVolume && It->GetBrushComponent() && !It->IsA(ADefaultPhysicsVolume::StaticClass()) && McpCapabilityPrincipal::ActiveRequestPermitsObject(*It))
		{
			Out.Add(*It);
		}
	}
	return Out;
}

bool Sample(UWorld* World, const TArray<APhysicsVolume*>& Volumes, double CellCm, double RadiusCm, int32 MaxCells, FSampled& Out)
{
	FBox Box(ForceInit);
	for (const APhysicsVolume* Volume : Volumes)
	{
		Box += Volume->GetComponentsBoundingBox(true);
	}
	if (!Box.IsValid)
	{
		return true;
	}
	Box = Box.ExpandBy(CellCm);
	const FVector Size = Box.GetSize();
	McpAirReach::FGrid& Grid = Out.Grid;
	Grid.CellCm = CellCm;
	Grid.X = FMath::Max(1, FMath::CeilToInt(Size.X / CellCm));
	Grid.Y = FMath::Max(1, FMath::CeilToInt(Size.Y / CellCm));
	Grid.Z = FMath::Max(1, FMath::CeilToInt(Size.Z / CellCm));
	if (static_cast<int64>(Grid.X) * Grid.Y * Grid.Z > MaxCells)
	{
		return false;
	}
	Out.Origin = Box.Min + FVector(0.5 * CellCm);
	Grid.Cells.Init(McpAirReach::ECell::Air, Grid.Num());
	// The swimmer fits where its capsule's cross-section does; a sphere wider than the cell would close every gap the
	// cell size can show, so it is held to the cell.
	const FCollisionShape Sphere = FCollisionShape::MakeSphere(static_cast<float>(FMath::Min(RadiusCm, 0.5 * CellCm)));
	FCollisionQueryParams Params(SCENE_QUERY_STAT(McpUnderwaterSample), false);
	for (TActorIterator<APawn> It(World); It; ++It)
	{
		Params.AddIgnoredActor(*It);
	}
	for (int32 Cell = 0; Cell < Grid.Num(); ++Cell)
	{
		const FVector At = Out.At(Cell);
		if (World->OverlapBlockingTestByChannel(At, FQuat::Identity, ECC_Pawn, Sphere, Params))
		{
			Grid.Cells[Cell] = McpAirReach::ECell::Solid;
			continue;
		}
		// Air is breathable space at or above the water: an open cell below the top of a volume it lies under or beside
		// (the sampled margin round the volume, a gap under a pool's floor) is no surface to come up to, so it is not
		// counted as air (it was, and a swimmer "reached air" by sinking out of the bottom).
		bool bUnderSurface = false;
		for (const APhysicsVolume* Volume : Volumes)
		{
			if (Volume->EncompassesPoint(At))
			{
				Grid.Cells[Cell] = McpAirReach::ECell::Water;
				break;
			}
			const FBox Bounds = Volume->GetComponentsBoundingBox(true);
			bUnderSurface |= At.X >= Bounds.Min.X - CellCm && At.X <= Bounds.Max.X + CellCm && At.Y >= Bounds.Min.Y - CellCm && At.Y <= Bounds.Max.Y + CellCm
				&& At.Z < Bounds.Max.Z - 0.5 * CellCm;
		}
		if (bUnderSurface && Grid.Cells[Cell] == McpAirReach::ECell::Air)
		{
			Grid.Cells[Cell] = McpAirReach::ECell::Solid;
		}
	}
	return true;
}
} // namespace McpUnderwater
