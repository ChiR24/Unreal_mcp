// Copyright (c) 2025 EngineWire Contributors
//
// A parkour course in the game: the hops build_parkour_course proved, on an actor of the ParkourCourse recipe's
// Blueprint (CourseTakeoff, CourseVelocity, CourseLanding, CourseHops, and CourseLiftCm, the capsule's centre over its
// feet), written and read back by reflection.

#include "Traversal/McpTraversal.h"

#include "Common/McpActorStore.h"

namespace McpTraversal
{
bool WriteCourse(AActor* Course, const TArray<FArc>& Hops, const FMoves& Moves)
{
	TArray<FVector> Takeoff, Velocity, Landing;
	for (const FArc& Hop : Hops)
	{
		Takeoff.Add(Hop.From);
		Velocity.Add(Hop.Velocity);
		Landing.Add(Hop.To);
	}
	return McpActorStore::Array<FVector>(Course, TEXT("CourseTakeoff"), nullptr, &Takeoff) &&
		McpActorStore::Array<FVector>(Course, TEXT("CourseVelocity"), nullptr, &Velocity) &&
		McpActorStore::Array<FVector>(Course, TEXT("CourseLanding"), nullptr, &Landing) &&
		McpActorStore::SetNumber(Course, TEXT("CourseHops"), Hops.Num()) &&
		McpActorStore::SetNumber(Course, TEXT("CourseLiftCm"), Moves.HalfHeightCm + 2.0);
}

bool ReadCourse(const AActor* Course, TArray<FArc>& Hops)
{
	TArray<FVector> Takeoff, Velocity, Landing;
	UObject* Object = const_cast<AActor*>(Course);
	if (!McpActorStore::Array<FVector>(Object, TEXT("CourseTakeoff"), &Takeoff, nullptr) ||
		!McpActorStore::Array<FVector>(Object, TEXT("CourseVelocity"), &Velocity, nullptr) ||
		!McpActorStore::Array<FVector>(Object, TEXT("CourseLanding"), &Landing, nullptr) ||
		Takeoff.Num() != Velocity.Num() || Takeoff.Num() != Landing.Num())
	{
		return false;
	}
	Hops.Reset();
	for (int32 Index = 0; Index < Takeoff.Num(); ++Index)
	{
		FArc& Hop = Hops.AddDefaulted_GetRef();
		Hop.bOk = true;
		Hop.From = Takeoff[Index];
		Hop.Velocity = Velocity[Index];
		Hop.To = Landing[Index];
		Hop.bJump = Hop.Velocity.Z > 0.0;
	}
	return true;
}
} // namespace McpTraversal
