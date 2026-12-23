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

	// Two blocks side by side, one a fifth of a millimetre higher: a face four metres long that is no wider than that.
	FProgram Step;
	Step.Tolerance = 0.001;
	Step.Parts.SetNum(2);
	Step.Parts[0].Size = Step.Parts[1].Size = FVector3d(400.0, 200.0, 20.0);
	Step.Parts[1].Placement = FTransform(FVector(0.0, 200.0, 0.02));
	const FString Hairline = Faults(Step);
	TestTrue(FString::Printf(TEXT("a hairline step is told (%s)"), *Hairline), Hairline.Contains(TEXT("slivers of hairline faces")));
	return true;
}
#endif
