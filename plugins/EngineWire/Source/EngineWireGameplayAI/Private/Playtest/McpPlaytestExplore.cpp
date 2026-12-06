// Copyright (c) 2025 EngineWire Contributors
//
// The Go-Explore loop. A round picks an archive cell, returns the bot there (placed on the cell's floor, standing
// still, facing as it did) and plays up to ActionsPerRound random actions, each repeated from the last half the time
// (Go-Explore's sticky exploration). Whenever the bot stands on a floor its cell is recorded, or its way there replaced
// when this one is shorter. Leaving the area or falling below KillZ ends the round and is kept as out of bounds (the
// last floor stood on); a bot the world destroys is placed again at the start. A goal reached is then replayed from
// the start by its action list alone.

#include "Playtest/McpPlaytest.h"

#include "Components/CapsuleComponent.h"
#include "Components/WorldPartitionStreamingSourceComponent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "UnrealEngine.h"

namespace McpPlaytest
{
FIntVector CellKey(const FVector& Feet, const FOptions& Options)
{
	return FIntVector(FMath::FloorToInt(Feet.X / Options.CellCm), FMath::FloorToInt(Feet.Y / Options.CellCm), FMath::FloorToInt(Feet.Z / Options.CellZCm));
}

int32 Pick(const TArray<FCell>& Cells, FRandomStream& Random)
{
	const auto Weight = [](const FCell& C) { return 1.0 / FMath::Sqrt(1.0 + C.Chosen) + 0.5 / FMath::Sqrt(1.0 + C.Seen); };
	double Sum = 0.0;
	for (const FCell& Cell : Cells)
	{
		Sum += Weight(Cell);
	}
	double Draw = Random.FRand() * Sum;
	for (int32 Index = 0; Index < Cells.Num(); ++Index)
	{
		Draw -= Weight(Cells[Index]);
		if (Draw <= 0.0)
		{
			return Index;
		}
	}
	return Cells.Num() - 1;
}

TArray<FAction> PathTo(const TArray<FCell>& Cells, int32 Cell)
{
	TArray<FAction> Path;
	for (int32 At = Cell; Cells.IsValidIndex(At); At = Cells[At].Parent)
	{
		Path.Insert(Cells[At].Actions, 0);
	}
	return Path;
}

FRun Explore(UWorld* World, UClass* BotClass, const FVector& Start, const FOptions& O)
{
	FScopedConditionalWorldSwitcher Switch(World);
	FRandomStream Random(O.Seed);
	FRun Run;
	for (const FVector& At : O.Goals)
	{
		Run.Goals.AddDefaulted_GetRef().At = At;
	}
	ACharacter* Bot = nullptr;
	double Half = 88.0;
	const auto Place = [&](const FVector& Feet, const FRotator& Facing)
	{
		if (!IsValid(Bot))
		{
			FActorSpawnParameters Params;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			Params.ObjectFlags |= RF_Transient;
			Bot = World->SpawnActor<ACharacter>(BotClass, FTransform(Facing, Feet + FVector(0.0, 0.0, 100.0)), Params);
			if (!Bot)
			{
				return false;
			}
			Bot->SpawnDefaultController();
			Half = Bot->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
			if (World->GetWorldPartition())
			{
				UWorldPartitionStreamingSourceComponent* Source = NewObject<UWorldPartitionStreamingSourceComponent>(Bot);
				Source->RegisterComponent();
			}
		}
		Bot->SetActorLocationAndRotation(Feet + FVector(0.0, 0.0, Half + 2.0), Facing, false, nullptr, ETeleportType::TeleportPhysics);
		if (World->GetWorldPartition())
		{
			World->BlockTillLevelStreamingCompleted();
		}
		Bot->GetCharacterMovement()->StopMovementImmediately();
		Bot->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
		return true;
	};
	const auto FeetNow = [&]() { return Bot->GetActorLocation() - FVector(0.0, 0.0, Half); };
	FVector Ground = Start;  // the last floor stood on, step by step
	// Plays an action; false when the bot left the level (or the world destroyed it).
	const auto Play = [&](const FAction& Action)
	{
		const FVector Way = Action.Way < 8 ? FRotator(0.0, 45.0 * Action.Way, 0.0).Vector() : FVector::ZeroVector;
		if (Action.bJump)
		{
			Bot->Jump();
		}
		const int32 Steps = FMath::Max(1, FMath::RoundToInt(Action.Seconds / O.StepSeconds));
		for (int32 Step = 0; Step < Steps; ++Step)
		{
			if (Action.Way < 8)
			{
				Bot->AddMovementInput(Way, 1.0f);
			}
			World->Tick(LEVELTICK_All, O.StepSeconds);
			++GFrameCounter;
			Run.SimSeconds += O.StepSeconds;
			if (!IsValid(Bot))
			{
				return false;
			}
			const FVector Feet = FeetNow();
			if (Feet.Z < O.KillZ || (O.Area.IsValid && !O.Area.IsInsideOrOn(Feet)))
			{
				return false;
			}
			Ground = Bot->GetCharacterMovement()->IsMovingOnGround() ? Feet : Ground;
		}
		Bot->StopJumping();
		return true;
	};
	const auto Settle = [&]()
	{
		for (int32 Step = 0; Step < 30 && IsValid(Bot) && !Bot->GetCharacterMovement()->IsMovingOnGround(); ++Step)
		{
			World->Tick(LEVELTICK_All, O.StepSeconds);
			++GFrameCounter;
			Run.SimSeconds += O.StepSeconds;
		}
		return IsValid(Bot) && Bot->GetCharacterMovement()->IsMovingOnGround();
	};
	if (!Place(Start, FRotator::ZeroRotator))
	{
		Run.bSpawnFailed = Run.bBotLost = true;
		return Run;
	}
	if (!Settle())
	{
		Run.bBotLost = true;
		return Run;
	}
	TMap<FIntVector, int32> Known;
	const auto Record = [&](int32 Parent, const TArray<FAction>& Actions)
	{
		const FVector Feet = FeetNow();
		const FIntVector Key = CellKey(Feet, O);
		const int32 Depth = (Parent == INDEX_NONE ? 0 : Run.Cells[Parent].Depth) + Actions.Num();
		int32* Had = Known.Find(Key);
		if (!Had)
		{
			Had = &Known.Add(Key, Run.Cells.AddDefaulted());
		}
		FCell& Cell = Run.Cells[*Had];
		++Cell.Seen;
		// A shorter way to a known cell shortens every cell reached through it by as much: their depths were left as
		// they were, so a later, longer way to one of them could replace a shorter one.
		if (Cell.Seen > 1 && Depth < Cell.Depth)
		{
			const int32 Saved = Cell.Depth - Depth, Improved = *Had;
			for (int32 Other = 0; Other < Run.Cells.Num(); ++Other)
			{
				for (int32 Up = Run.Cells[Other].Parent, Guard = 0; Run.Cells.IsValidIndex(Up) && Guard < Run.Cells.Num(); Up = Run.Cells[Up].Parent, ++Guard)
				{
					if (Up == Improved)
					{
						Run.Cells[Other].Depth -= Saved;
						break;
					}
				}
			}
		}
		if (Cell.Seen == 1 || Depth < Cell.Depth)
		{
			Cell.Key = Key;
			Cell.Feet = Feet;
			Cell.Facing = Bot->GetActorRotation();
			Cell.Parent = Parent;
			Cell.Actions = Actions;
			Cell.Depth = Depth;
		}
		for (FGoal& Goal : Run.Goals)
		{
			Goal.NearestCm = FMath::Min(Goal.NearestCm, FVector::Dist(Goal.At, Feet));
			if (Goal.Cell == INDEX_NONE && FVector::Dist2D(Goal.At, Feet) <= O.GoalRadiusCm && FMath::Abs(Goal.At.Z - Feet.Z) <= Half)
			{
				Goal.Cell = *Had;
				Goal.AtSeconds = Run.SimSeconds;
			}
		}
	};
	Run.StartFeet = FeetNow().Z;
	Record(INDEX_NONE, {});
	const auto Open = [&]() { return Run.Goals.ContainsByPredicate([](const FGoal& G) { return G.Cell == INDEX_NONE; }); };
	const double WallEnd = FPlatformTime::Seconds() + O.WallSeconds;
	while (Run.SimSeconds < O.BudgetSeconds && (!O.bStopAtGoals || Run.Goals.IsEmpty() || Open()))
	{
		// Every round runs on the editor's thread: a 10-hour budget at 30 steps a second held it for over a million ticks.
		if (FPlatformTime::Seconds() >= WallEnd)
		{
			Run.bWallTimeHit = true;
			break;
		}
		const int32 From = Pick(Run.Cells, Random);
		++Run.Cells[From].Chosen;
		++Run.Rounds;
		if (!Place(Run.Cells[From].Feet, Run.Cells[From].Facing) || !Settle())
		{
			Run.bBotLost = !IsValid(Bot);
			if (Run.bBotLost)
			{
				break;
			}
			continue;
		}
		TArray<FAction> Done;
		Ground = FeetNow();
		for (int32 Index = 0; Index < O.ActionsPerRound; ++Index)
		{
			const FAction Action = Index > 0 && Random.FRand() < 0.5f ? Done.Last() : FAction{Random.RandRange(0, 8), Random.FRand() < 0.3f, Random.FRandRange(0.2f, 1.0f)};
			Done.Add(Action);
			if (!Play(Action))
			{
				if (Run.OutOfBounds.Num() < 64 && !Run.OutOfBounds.ContainsByPredicate([&](const FVector& At) { return FVector::Dist(At, Ground) < 200.0; }))
				{
					Run.OutOfBounds.Add(Ground);
				}
				break;
			}
			if (Bot->GetCharacterMovement()->IsMovingOnGround())
			{
				Record(From, Done);
			}
		}
	}
	// Each goal reached, replayed from the start by its actions alone.
	for (FGoal& Goal : Run.Goals)
	{
		if (Goal.Cell == INDEX_NONE || !Place(Run.Cells[0].Feet, Run.Cells[0].Facing) || !Settle())
		{
			continue;
		}
		for (const FAction& Action : PathTo(Run.Cells, Goal.Cell))
		{
			if (!Play(Action))
			{
				break;
			}
			const FVector Feet = FeetNow();
			Goal.bReplayed |= Bot->GetCharacterMovement()->IsMovingOnGround() && FVector::Dist2D(Goal.At, Feet) <= O.GoalRadiusCm && FMath::Abs(Goal.At.Z - Feet.Z) <= Half;
		}
	}
	if (IsValid(Bot))
	{
		if (AController* Controller = Bot->GetController())
		{
			Controller->Destroy();
		}
		Bot->Destroy();
	}
	return Run;
}
} // namespace McpPlaytest
