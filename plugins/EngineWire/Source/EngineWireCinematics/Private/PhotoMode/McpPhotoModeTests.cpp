// Copyright (c) 2025 EngineWire Contributors

#include "PhotoMode/McpPhotoMode.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPhotoModeTest, "EngineWire.Cinematics.PhotoMode",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// An envelope of 64 directions, all free to Reach, but those with Y > 0 stopped by a wall at Wall cm.
McpPhotoMode::FEnvelope PmEnvelope(double Reach, double Wall)
{
	McpPhotoMode::FEnvelope Envelope;
	Envelope.MaxRadiusCm = Reach;
	Envelope.Directions = McpPhotoMode::Directions(64);
	for (const FVector& Direction : Envelope.Directions)
	{
		const bool bWall = Direction.Y > 0.0;
		Envelope.FreeCm.Add(bWall ? Wall : Reach);
		Envelope.HitBy.Add(bWall ? TEXT("Wall") : TEXT(""));
	}
	return Envelope;
}

TMap<FString, int32> PmCounts(const TSharedPtr<FJsonObject>& Measured, const TCHAR* Field)
{
	TMap<FString, int32> Out;
	for (const TSharedPtr<FJsonValue>& Row : Measured->GetArrayField(Field))
	{
		Out.Add(Row->AsObject()->GetStringField(TEXT("check")), static_cast<int32>(Row->AsObject()->GetNumberField(TEXT("count"))));
	}
	return Out;
}
} // namespace

bool FMcpPhotoModeTest::RunTest(const FString& Parameters)
{
	const TArray<FVector> Directions = McpPhotoMode::Directions(64);
	FVector Sum = FVector::ZeroVector;
	for (const FVector& Direction : Directions)
	{
		Sum += Direction;
		TestTrue(TEXT("unit directions"), FMath::IsNearlyEqual(Direction.Size(), 1.0, 1e-6));
	}
	TestTrue(TEXT("spread evenly over the sphere"), Sum.Size() < 1.0);

	const McpPhotoMode::FLimits Limits;
	const McpPhotoMode::FEnvelope Open = PmEnvelope(500.0, 500.0);
	TestEqual(TEXT("an open envelope suggests the whole radius"), McpPhotoMode::SuggestedRadius(Open, Limits), 500.0);
	const TSharedPtr<FJsonObject> Ok = McpPhotoMode::Measure({}, 3, 0.0, 1.0, Open, {}, Limits);
	TestEqual(TEXT("a frozen world in the open is ok"), Ok->GetStringField(TEXT("verdict")), FString(TEXT("ok")));

	// Half the directions run into a wall at 60 cm: three quarters of them reach only 60 cm.
	const McpPhotoMode::FEnvelope Walled = PmEnvelope(500.0, 60.0);
	TestEqual(TEXT("the wall sets the radius"), McpPhotoMode::SuggestedRadius(Walled, Limits), 60.0);
	McpPhotoMode::FLimits Loose = Limits;
	Loose.Coverage = 0.4;
	TestEqual(TEXT("a lower coverage passes the wall"), McpPhotoMode::SuggestedRadius(Walled, Loose), 500.0);
	const TArray<McpPhotoMode::FMover> Movers = {{TEXT("Fan"), TEXT("StaticMeshActor"), TEXT("it ticks when paused"), 0.0, 45.0}};
	const TSharedPtr<FJsonObject> Bad = McpPhotoMode::Measure(Movers, 3, 0.5, 1.0, Walled, {TEXT("WBP_Hud_C")}, Limits);
	const TMap<FString, int32> Problems = PmCounts(Bad, TEXT("problems"));
	TestEqual(TEXT("moves_while_paused"), Problems.FindRef(TEXT("moves_while_paused")), 1);
	TestEqual(TEXT("clock_runs_while_paused"), Problems.FindRef(TEXT("clock_runs_while_paused")), 1);
	TestEqual(TEXT("cramped_envelope"), Problems.FindRef(TEXT("cramped_envelope")), 1);
	TestEqual(TEXT("hud_visible is a note"), PmCounts(Bad, TEXT("notes")).FindRef(TEXT("hud_visible")), 1);
	const TArray<TSharedPtr<FJsonValue>> At = Bad->GetArrayField(TEXT("problems"))[2]->AsObject()->GetArrayField(TEXT("at"));
	TestTrue(TEXT("the wall is named"), At.Num() == 1 && At[0]->AsString().StartsWith(TEXT("Wall stops")));

	McpPhotoMode::FEnvelope Inside = Open;
	Inside.bStartBlocked = true;
	Inside.PawnSeen = {false, false, true};
	const TMap<FString, int32> Stuck = PmCounts(McpPhotoMode::Measure({}, 0, 0.0, 1.0, Inside, {}, Limits), TEXT("problems"));
	TestEqual(TEXT("camera_starts_inside"), Stuck.FindRef(TEXT("camera_starts_inside")), 1);
	TestEqual(TEXT("an envelope that starts inside is not also cramped"), Stuck.FindRef(TEXT("cramped_envelope")), 0);
	TestEqual(TEXT("player_hidden"), Stuck.FindRef(TEXT("player_hidden")), 1);
	McpPhotoMode::FEnvelope Pawnless = Inside;
	Pawnless.PawnSeen.Reset();
	const TSharedPtr<FJsonObject> Unlooked = McpPhotoMode::Measure({}, 0, 0.0, 1.0, Pawnless, {}, Limits);
	TestEqual(TEXT("no pawn to look for is not player_hidden"), PmCounts(Unlooked, TEXT("problems")).FindRef(TEXT("player_hidden")), 0);
	TestEqual(TEXT("but is said"), PmCounts(Unlooked, TEXT("notes")).FindRef(TEXT("player_not_checked")), 1);
	TestEqual(TEXT("nothing_to_watch"), PmCounts(McpPhotoMode::Measure({}, 0, 0.0, 1.0, Open, {}, Limits), TEXT("notes")).FindRef(TEXT("nothing_to_watch")), 1);
	return true;
}
#endif
