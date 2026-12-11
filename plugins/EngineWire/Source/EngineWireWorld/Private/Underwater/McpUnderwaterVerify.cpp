// Copyright (c) 2025 EngineWire Contributors
//
// build_environment verify_underwater: where a swimmer cannot swim or drowns. Each water body must have a water volume
// whose top is its surface (else the character walks the bottom or swims in the air above it); the swimmer must be able
// to swim; and every water cell must be joined to air by a swim that half a breath covers.

#include "Underwater/McpUnderwater.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"
#include "Foundation/Reflection/McpReflectRead.h"
#include "GameFramework/PhysicsVolume.h"
#include "HAL/PlatformTime.h"
#include "Water/McpWaterScene.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpUnderwater
{
namespace
{
TSharedPtr<FJsonObject> Spot(const FVector& At)
{
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetNumberField(TEXT("x"), FMath::RoundToDouble(At.X));
	Out->SetNumberField(TEXT("y"), FMath::RoundToDouble(At.Y));
	Out->SetNumberField(TEXT("z"), FMath::RoundToDouble(At.Z));
	return Out;
}

void Add(TArray<TSharedPtr<FJsonValue>>& Problems, const TCHAR* Check, const FString& Text, const FString& Actor = FString(),
	const FVector* At = nullptr)
{
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("check"), Check);
	Out->SetStringField(TEXT("text"), Text);
	if (!Actor.IsEmpty())
	{
		Out->SetStringField(TEXT("actor"), Actor);
	}
	if (At)
	{
		Out->SetObjectField(TEXT("at"), Spot(*At));
	}
	Problems.Add(MakeShared<FJsonValueObject>(Out));
}

// Each water body against the volumes: one must hold the water under the body's centre, with its top at the surface.
void CheckBodies(UWorld* World, const TArray<APhysicsVolume*>& Volumes, double ToleranceCm, TArray<TSharedPtr<FJsonValue>>& Problems)
{
	McpWater::FScene Scene;
	McpWater::Read(World, Scene);
	for (const McpWater::FBody& Body : Scene.Bodies)
	{
		if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Body.Actor))
		{
			continue;  // a restricted caller reads only the water bodies within its paths
		}
		const FVector Centre = Body.Actor->GetActorLocation();
		const double Surface = McpWater::SurfaceZ(Body, Centre);
		const FVector Below(Centre.X, Centre.Y, Surface - 50.0);
		const APhysicsVolume* Holding = nullptr;
		// Its swimming volume: the one the point just under the surface is in, else of those under or over that point the
		// one whose top is nearest the surface (to judge it). By X and Y alone the first of them was taken, so a volume
		// stacked above or below the water (another pool on a lower floor) stood in for it.
		double Nearest = TNumericLimits<double>::Max();
		for (const APhysicsVolume* Volume : Volumes)
		{
			const FBox Bounds = Volume->GetComponentsBoundingBox(true);
			const bool bOver = Bounds.Min.X <= Below.X && Below.X <= Bounds.Max.X && Bounds.Min.Y <= Below.Y && Below.Y <= Bounds.Max.Y;
			const double Gap = Volume->EncompassesPoint(Below) ? -1.0 : FMath::Abs(Bounds.Max.Z - Surface);
			if (bOver && Gap < Nearest)
			{
				Holding = Volume;
				Nearest = Gap;
			}
		}
		const FString Name = Body.Actor->GetActorLabel();
		if (!Holding)
		{
			Add(Problems, TEXT("swim_volume"), TEXT("No water volume lies under it, so a character walks along its bottom instead of swimming (setup_swimming adds one)."), Name, &Below);
			continue;
		}
		const double Top = Holding->GetComponentsBoundingBox(true).Max.Z;
		if (FMath::Abs(Top - Surface) > ToleranceCm)
		{
			const FVector At(Centre.X, Centre.Y, Top);
			const FString Text = Top > Surface
				? FString::Printf(TEXT("Its water volume %s rises %.0f cm above the surface, so a character swims in the air over it."), *Holding->GetActorLabel(), Top - Surface)
				: FString::Printf(TEXT("Its water volume %s stops %.0f cm under the surface, so a character wades out of the water before reaching the top."), *Holding->GetActorLabel(), Surface - Top);
			Add(Problems, TEXT("surface"), Text, Name, &At);
		}
		if (Body.Component && !McpReflect::Object(Body.Component, Body.Component->GetClass(), TEXT("UnderwaterPostProcessMaterial")))
		{
			Add(Problems, TEXT("look"), TEXT("It has no underwater post process material, so under its surface the view looks as it does in air."), Name);
		}
	}
}
} // namespace

bool Judge(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FJudged& Out)
{
	const double Began = FPlatformTime::Seconds();
	FSwimmer Swimmer;
	const FString CharacterPath = GetJsonStringField(Payload, TEXT("characterPath"));
	if (!CharacterPath.IsEmpty() && !ReadSwimmer(CharacterPath, Swimmer, Out.Message))
	{
		Out.ErrorCode = TEXT("NOT_A_CHARACTER");
		return false;
	}
	const double Breath = GetJsonNumberField(Payload, TEXT("breathSeconds"), Swimmer.bHasOxygen ? Swimmer.BreathSeconds : 30.0);
	const double Speed = GetJsonNumberField(Payload, TEXT("swimSpeed"), Swimmer.SwimSpeed);
	const double CellCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("cellCm"), 100.0), 25.0, 1000.0);
	const double Tolerance = FMath::Clamp(GetJsonNumberField(Payload, TEXT("surfaceToleranceCm"), 25.0), 0.0, 1000.0);
	// One overlap test a cell on the editor's thread: 20 million held it for minutes; 4 million is about the most in seconds.
	const int32 MaxCells = FMath::Clamp(GetJsonIntField(Payload, TEXT("maxCells"), 2000000), 1000, 4000000);
	const double BreathCm = FMath::Max(0.0, Breath) * FMath::Max(0.0, Speed);

	TArray<TSharedPtr<FJsonValue>> Problems;
	const TArray<APhysicsVolume*> Volumes = WaterVolumes(World);
	CheckBodies(World, Volumes, Tolerance, Problems);
	if (!CharacterPath.IsEmpty() && !Swimmer.bCanSwim)
	{
		Add(Problems, TEXT("can_swim"), FString::Printf(TEXT("%s cannot swim (its movement's Can Swim is off), so in a water volume it sinks and walks."), *Swimmer.Name));
	}
	FSampled Sampled;
	if (!Sample(World, Volumes, CellCm, Swimmer.RadiusCm, MaxCells, Sampled))
	{
		Out.Message = FString::Printf(TEXT("The water volumes span more than %d cells of %.0f cm. Raise cellCm or maxCells."), MaxCells, CellCm);
		Out.ErrorCode = TEXT("TOO_MANY_CELLS");
		return false;
	}
	const McpAirReach::FGrid& Grid = Sampled.Grid;
	const McpAirReach::FReach Reach = Grid.Num() ? McpAirReach::Solve(Grid) : McpAirReach::FReach();
	const int32 Sealed = Reach.Water - Reach.Reachable;
	if (Sealed > 0)
	{
		for (int32 Cell = 0; Cell < Grid.Num(); ++Cell)
		{
			if (Grid.Cells[Cell] == McpAirReach::ECell::Water && Reach.Distance[Cell] >= TNumericLimits<double>::Max())
			{
				const FVector At = Sampled.At(Cell);
				Add(Problems, TEXT("sealed"), FString::Printf(TEXT("%d water cell(s) have no way up to air, so a swimmer there always drowns (first shown)."), Sealed), FString(), &At);
				break;
			}
		}
	}
	const TArray<int32> Traps = BreathCm > 0.0 ? McpAirReach::Traps(Grid, Reach, BreathCm, MAX_int32) : TArray<int32>();
	TArray<TSharedPtr<FJsonValue>> TrapSpots;
	for (int32 Index = 0; Index < FMath::Min(Traps.Num(), 64); ++Index)
	{
		const int32 Cell = Traps[Index];
		TrapSpots.Add(MakeShared<FJsonValueObject>(Spot(Sampled.At(Cell))));
	}
	if (Traps.Num())
	{
		const FVector At = Sampled.At(Reach.Farthest);
		Add(Problems, TEXT("breath"), FString::Printf(TEXT("Water %.0f cm of swimming from air needs %.1f s of breath there and back, more than the %.1f s the swimmer holds."),
			Reach.FarthestCm, Speed > 0.0 ? 2.0 * Reach.FarthestCm / Speed : 0.0, Breath), FString(), &At);
	}

	const TSharedPtr<FJsonObject> Result = Out.Result = McpHandlerUtils::CreateResultObject();
	const TCHAR* Word = Volumes.Num() == 0 && Problems.Num() == 0 ? TEXT("no_water") : Problems.Num() ? TEXT("problems") : TEXT("ok");
	Result->SetStringField(TEXT("verdict"), Word);
	Result->SetArrayField(TEXT("problems"), Problems);
	Result->SetNumberField(TEXT("volumes"), Volumes.Num());
	Result->SetNumberField(TEXT("waterCells"), Reach.Water);
	Result->SetNumberField(TEXT("sealedCells"), Sealed);
	Result->SetNumberField(TEXT("trapCells"), Traps.Num());
	Result->SetArrayField(TEXT("traps"), TrapSpots);
	Result->SetNumberField(TEXT("farthestCm"), FMath::RoundToDouble(Reach.FarthestCm));
	Result->SetNumberField(TEXT("secondsThereAndBack"), Speed > 0.0 ? FMath::RoundToDouble(20.0 * Reach.FarthestCm / Speed) / 10.0 : 0.0);
	if (Reach.Farthest != INDEX_NONE)
	{
		Result->SetObjectField(TEXT("farthest"), Spot(Sampled.At(Reach.Farthest)));
		TArray<TSharedPtr<FJsonValue>> Path;
		for (const int32 Cell : Reach.PathToAir)
		{
			Path.Add(MakeShared<FJsonValueObject>(Spot(Sampled.At(Cell))));
		}
		Result->SetArrayField(TEXT("pathToAir"), Path);
	}
	Result->SetNumberField(TEXT("breathSeconds"), Breath);
	Result->SetNumberField(TEXT("swimSpeed"), Speed);
	Result->SetBoolField(TEXT("oxygen"), Swimmer.bHasOxygen);
	Result->SetNumberField(TEXT("cellCm"), CellCm);
	Result->SetNumberField(TEXT("cells"), Grid.Num());
	Result->SetNumberField(TEXT("ms"), FMath::RoundToDouble((FPlatformTime::Seconds() - Began) * 1000.0));
	Out.bOk = Problems.Num() == 0;
	Out.Message = Volumes.Num() == 0 && Problems.Num() == 0 ? FString(TEXT("The level has no water volumes and no water bodies."))
		: Problems.Num() == 0 ? FString::Printf(TEXT("%d water volume(s), %d water cells: every one is in reach of air on %.1f s of breath."), Volumes.Num(), Reach.Water, Breath)
		: FString::Printf(TEXT("%d problem(s) under water: %d sealed and %d out-of-breath cell(s) of %d."), Problems.Num(), Sealed, Traps.Num(), Reach.Water);
	return true;
}

bool HandleVerifyUnderwater(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	if (!World)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("No editor level is open."), TEXT("NO_WORLD"));
		return true;
	}
	FJudged Judged;
	if (!Judge(World, Payload, Judged))
	{
		Bridge.SendAutomationError(Socket, RequestId, Judged.Message, Judged.ErrorCode);
		return true;
	}
	Bridge.SendAutomationResponse(Socket, RequestId, true, Judged.Message, Judged.Result);
	return true;
}
} // namespace McpUnderwater
