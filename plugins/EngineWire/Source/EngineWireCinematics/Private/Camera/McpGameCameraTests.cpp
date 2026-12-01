// Copyright (c) 2025 EngineWire Contributors

#include "Camera/McpGameCamera.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGameCameraTest, "EngineWire.Cinematics.GameCamera",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// Two seconds at 60 Hz of a pawn walking along x at 300 cm/s, the camera 300 cm behind and 100 cm above it, looking at it.
TArray<McpGameCamera::FSample> CameraWalk()
{
	using namespace McpGameCamera;
	TArray<FSample> Samples;
	for (int32 Index = 0; Index < 120; ++Index)
	{
		FSample& Sample = Samples.AddDefaulted_GetRef();
		Sample.Time = (Index + 1) / 60.0;
		Sample.Pawn = FVector(Sample.Time * 300.0, 0.0, 90.0);
		Sample.PawnHeight = 180.0;
		Sample.Camera = Sample.Pawn + FVector(-300.0, 0.0, 100.0);
		Sample.Rotation = (Sample.Pawn - Sample.Camera).Rotation();
	}
	return Samples;
}

TSet<FString> CameraChecks(const TSharedPtr<FJsonObject>& Measured, const TCHAR* Field)
{
	TSet<FString> Out;
	for (const TSharedPtr<FJsonValue>& Row : Measured->GetArrayField(Field))
	{
		Out.Add(Row->AsObject()->GetStringField(TEXT("check")));
	}
	return Out;
}
} // namespace

bool FMcpGameCameraTest::RunTest(const FString& Parameters)
{
	using namespace McpGameCamera;
	const FLimits Limits;
	{
		bool bInFront = false;
		FSample View;
		View.Rotation = FRotator(0.0, 90.0, 0.0);
		const FVector2D Ahead = Project(View, FVector(0.0, 500.0, 0.0), bInFront);
		TestTrue(TEXT("a point straight ahead is in front"), bInFront && Ahead.IsNearlyZero(1e-6));
		const FVector2D Edge = Project(View, FVector(-500.0, 500.0, 0.0), bInFront);
		TestTrue(TEXT("45 degrees right (-x, looking down +y) lands on the right edge of a 90 degree view"), FMath::IsNearlyEqual(Edge.X, 1.0, 1e-6));
		Project(View, FVector(0.0, -500.0, 0.0), bInFront);
		TestFalse(TEXT("a point behind is not in front"), bInFront);
	}
	const TSharedPtr<FJsonObject> Good = Measure(CameraWalk(), {}, Limits);
	TestEqual(TEXT("a steady follow camera is sound"), Good->GetStringField(TEXT("verdict")), FString(TEXT("ok")));
	TestTrue(TEXT("and notes nothing"), Good->GetArrayField(TEXT("notes")).IsEmpty());
	TestEqual(TEXT("its distance"), Good->GetNumberField(TEXT("distanceCm")), 316.2);
	TestEqual(TEXT("it scores zero"), Score(Good), 0.0);
	{
		TArray<FSample> Shaky = CameraWalk();
		for (int32 Index = 40; Index < 80; ++Index)
		{
			Shaky[Index].Camera.Y += Index % 2 ? 2.0 : -2.0;
		}
		TestTrue(TEXT("a 2 cm zig-zag is jitter"), CameraChecks(Measure(Shaky, {}, Limits), TEXT("problems")).Contains(TEXT("jitter")));
		TArray<FSample> Stop = CameraWalk();
		for (int32 Index = 60; Index < 120; ++Index)
		{
			Stop[Index].Pawn = Stop[59].Pawn;
			Stop[Index].Camera = Stop[59].Camera;
		}
		TestEqual(TEXT("a dead stop is a kink, not jitter"), Measure(Stop, {}, Limits)->GetStringField(TEXT("verdict")), FString(TEXT("ok")));
		for (FSample& Sample : Stop)
		{
			Sample.Pawn = Stop[0].Pawn;
			Sample.Camera = Stop[0].Camera;
		}
		TestTrue(TEXT("a player who never moves is noted"), CameraChecks(Measure(Stop, {}, Limits), TEXT("notes")).Contains(TEXT("pawn_still")));
	}
	{
		TArray<FSample> Snap = CameraWalk();
		for (int32 Index = 60; Index < 120; ++Index)
		{
			Snap[Index].Camera += FVector(150.0, 0.0, 0.0);
		}
		const TSharedPtr<FJsonObject> Measured = Measure(Snap, {}, Limits);
		TestTrue(TEXT("an arm snapping in 150 cm pops"), CameraChecks(Measured, TEXT("problems")).Contains(TEXT("pop")));
		TestTrue(TEXT("and scores worse"), Score(Measured) > 0.0);
	}
	{
		TArray<FSample> Behind = CameraWalk();
		for (int32 Index = 20; Index < 60; ++Index)
		{
			Behind[Index].bPawnHidden = true;  // 0.67 s behind a pillar
		}
		Behind[90].bPawnHidden = Behind[91].bPawnHidden = true;  // a post passing for two frames
		const TSharedPtr<FJsonObject> Measured = Measure(Behind, {}, Limits);
		TestTrue(TEXT("a long hidden stretch is occluded"), CameraChecks(Measured, TEXT("problems")).Contains(TEXT("occluded")));
		TestTrue(TEXT("a two-frame one is a note"), CameraChecks(Measured, TEXT("notes")).Contains(TEXT("brief_occlusion")));
		TestEqual(TEXT("42 hidden samples"), Measured->GetNumberField(TEXT("hiddenSamples")), 42.0);
	}
	{
		TArray<FSample> Bad = CameraWalk();
		Bad[30].Rotation.Yaw += 60.0;          // looks away: the player leaves the frame, and the turn whips
		Bad[70].Fov = 70.f;                    // zoom cut
		Bad[100].bClipped = true;
		for (FSample& Sample : Bad)
		{
			Sample.Rotation.Roll = 3.0;
		}
		const TSet<FString> Problems = CameraChecks(Measure(Bad, {}, Limits), TEXT("problems"));
		TestTrue(TEXT("looking away loses the player"), Problems.Contains(TEXT("lost_player")));
		TestTrue(TEXT("a 60 degree step whips"), Problems.Contains(TEXT("whip")));
		TestTrue(TEXT("a 20 degree zoom step jumps"), Problems.Contains(TEXT("fov_jump")));
		TestTrue(TEXT("the near plane in a wall clips"), Problems.Contains(TEXT("clipping")));
		TestTrue(TEXT("a rolled horizon is a note"), CameraChecks(Measure(Bad, {}, Limits), TEXT("notes")).Contains(TEXT("roll")));
	}
	{
		TArray<FSample> Far = CameraWalk();
		for (FSample& Sample : Far)
		{
			Sample.Camera = Sample.Pawn + FVector(-3000.0, 0.0, 1000.0);
			Sample.Rotation = (Sample.Pawn - Sample.Camera).Rotation();
			Sample.Targets = {ESeen::Seen, Sample.Time < 1.0 ? ESeen::Hidden : ESeen::OffScreen};
		}
		const TSharedPtr<FJsonObject> Measured = Measure(Far, {TEXT("Ally"), TEXT("Boss")}, Limits);
		TestTrue(TEXT("a far camera makes the player small"), CameraChecks(Measured, TEXT("notes")).Contains(TEXT("player_small")));
		TestTrue(TEXT("a boss never seen is out of frame"), CameraChecks(Measured, TEXT("notes")).Contains(TEXT("target_out_of_frame")));
		const TArray<TSharedPtr<FJsonValue>> Targets = Measured->GetArrayField(TEXT("targets"));
		TestEqual(TEXT("the ally is always seen"), Targets[0]->AsObject()->GetNumberField(TEXT("seen")), 1.0);
		TestEqual(TEXT("the boss is on screen but hidden the first second"), Targets[1]->AsObject()->GetNumberField(TEXT("onScreen")), 0.49);
		TestEqual(TEXT("a target never seen costs 10"), Score(Measured), 10.0);
	}
	return true;
}
#endif
