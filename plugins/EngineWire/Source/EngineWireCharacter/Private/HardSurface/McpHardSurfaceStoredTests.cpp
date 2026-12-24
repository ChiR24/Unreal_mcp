// Copyright (c) 2025 EngineWire Contributors
// What storing corners as floats and cutting round holes into flat faces leave is no fault of a model; a hairline step is.

#include "HardSurface/McpHardSurface.h"
#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

namespace McpHardSurfaceStored
{
using namespace McpHardSurface;

// What the proof finds in the program's mesh, its corners rounded as an asset keeps them, in words.
FString Faults(const FProgram& Program)
{
	TArray<FInstance> Instances;
	McpSpatial::FMesh Stored;
	TSharedPtr<FJsonObject> Stats;
	FString Why, Code;
	const auto Admit = [](int64, FString&, FString&) { return true; };
	if (!Expand(Program, Instances, Why, Code, nullptr, Admit) || !Evaluate(Program, Instances, false, Stored, Stats, Why, Code))
	{
		return Why;
	}
	for (FVector3d& V : Stored.Positions) V = FVector3d(FVector3f(V));
	const TSharedPtr<FJsonObject> Proof = Audit(Stored, &Program, Instances, FAuditOptions());
	return FMcpRuleJudge::InWords(Proof->GetArrayField(TEXT("violations")));
}
} // namespace McpHardSurfaceStored

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpHardSurfaceStoredTest, "EngineWire.Character.HardSurfaceStored", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpHardSurfaceStoredTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpHardSurfaceStored;
	// Every face of the cage runs clockwise seen from outside, and a ball is cut out of it.
	FProgram Inward;
	FPart& Block = Inward.Parts.AddDefaulted_GetRef();
	Block.Shape = EShape::Cage;
	for (int32 C = 0; C < 8; ++C) Block.CageVertices.Add(FVector3d((C & 1) ? 40.0 : -40.0, (C & 2) ? 30.0 : -30.0, (C & 4) ? 20.0 : -20.0));
	Block.CageFaces = {{1, 3, 2, 0}, {6, 7, 5, 4}, {4, 5, 1, 0}, {3, 7, 6, 2}, {2, 6, 4, 0}, {5, 7, 3, 1}};
	FPart& Ball = Inward.Parts.AddDefaulted_GetRef();
	Ball.Shape = EShape::Sphere;
	Ball.Op = McpSpatial::EBoolOp::Difference;
	Ball.Radius = 15.0;
	Ball.Placement = FTransform(FVector(-25.0, 0.0, 0.0));
	TestEqual(TEXT("a cage listed the other way round is the solid it means"), Faults(Inward), FString());

	// A plate, turned in space, with 15 holes of some 90 sides: its two flat faces are cut into thin triangles.
	FProgram Plate;
	Plate.Tolerance = 0.002;
	const FTransform Turned(FRotator(17.0, 31.0, 0.0), FVector(120.3, -47.7, 239.5));
	FPart& Sheet = Plate.Parts.AddDefaulted_GetRef();
	Sheet.Size = FVector3d(300.0, 180.0, 2.0);
	Sheet.Placement = Turned;
	for (int32 At = 0; At < 15; ++At)
	{
		FPart& Hole = Plate.Parts.AddDefaulted_GetRef();
		Hole.Shape = EShape::Cylinder;
		Hole.Op = McpSpatial::EBoolOp::Difference;
		Hole.Radius = 3.0;
		Hole.Height = 20.0;
		Hole.Placement = FTransform(FVector(-120.0 + 60.0 * (At % 5), -60.0 + 60.0 * (At / 5), 0.0)) * Turned;
	}
	TestEqual(TEXT("a plate full of round holes is sound"), Faults(Plate), FString());

	// Where a bevel's corner meets a blade a prop has faces a tenth of a millimetre across: they have a direction too.
	FProgram Tiny;
	Tiny.Parts.SetNum(1);
	Tiny.Parts[0].Size = FVector3d(0.008, 0.008, 0.008);
	TestEqual(TEXT("a cube of a tenth of a millimetre is shaded as a cube"), Faults(Tiny), FString());

	// Two blocks side by side, one a fifth of a millimetre higher: a face four metres long that is no wider than that.
	FProgram Step;
	Step.Tolerance = 0.001;
	Step.Parts.SetNum(2);
	Step.Parts[0].Size = Step.Parts[1].Size = FVector3d(400.0, 200.0, 20.0);
	Step.Parts[1].Placement = FTransform(FVector(0.0, 200.0, 0.02));
	const FString Hairline = Faults(Step);
	TestTrue(FString::Printf(TEXT("a hairline step is told (%s)"), *Hairline), Hairline.Contains(TEXT("slivers of hairline faces")));

	// Two holes that touch in one line leave a wall of no thickness there.
	FProgram Touching;
	Touching.Tolerance = 0.6;
	Touching.Parts.SetNum(3);
	Touching.Parts[0].Size = FVector3d(286.0, 44.0, 190.0);
	for (int32 At = 1; At < 3; ++At)
	{
		Touching.Parts[At].Shape = EShape::Cylinder;
		Touching.Parts[At].Op = McpSpatial::EBoolOp::Difference;
		Touching.Parts[At].Radius = 70.0;
		Touching.Parts[At].Height = 30.0;
		Touching.Parts[At].Placement = FTransform(FRotator(0.0, 0.0, 90.0), FVector(At == 1 ? -70.0 : 70.0, 18.0, 6.0));
	}
	const FString Line = Faults(Touching);
	TestTrue(FString::Printf(TEXT("holes that touch along a line are told, with what helps (%s)"), *Line), Line.Contains(TEXT("let them overlap or leave a gap")));

	// A solid with a crease of 37 degrees through the middle of its top, each side rising and falling again: at the middle both
	// sides lean the same way on average, so their normals are one, and no other edge there turns by more than 22 degrees.
	McpSpatial::FMesh Crease;
	Crease.NumCornerProps = 3;
	Crease.NormalProp = 0;
	Crease.Positions = {FVector3d::ZeroVector, FVector3d(0.0, 0.0, -50.0)};
	for (int32 At = 0; At < 16; ++At)
	{
		const double Phi = UE_DOUBLE_PI * At / 8.0;
		Crease.Positions.Add(FVector3d(50.0 * FMath::Cos(Phi), 50.0 * FMath::Sin(Phi), -7.0 * FMath::Sin(3.0 * UE_DOUBLE_PI * (At % 8) / 8.0)));
		Crease.Indices.Append({0, 2 + At, 2 + (At + 1) % 16, 1, 2 + (At + 1) % 16, 2 + At});
	}
	Crease.CornerProps.SetNumZeroed(3 * Crease.Indices.Num());
	const auto Shading = [&Crease](double HardAngle)
	{
		SplitHardNormals(Crease, HardAngle);
		return FMcpRuleJudge::InWords(Audit(Crease, nullptr, TArrayView<const FInstance>(), FAuditOptions())->GetArrayField(TEXT("violations")));
	};
	TestEqual(TEXT("sides that lean alike may share a normal"), Shading(30.0), FString());
	TestTrue(TEXT("edges smoothed over are still told"), Shading(180.0).Contains(TEXT("smoothed")));
	return true;
}
#endif
