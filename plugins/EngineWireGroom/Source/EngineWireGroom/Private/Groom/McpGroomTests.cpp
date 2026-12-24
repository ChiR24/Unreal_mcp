// Copyright (c) 2025 EngineWire Contributors

#include "Groom/McpGroom.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Safety/McpSafeOperations.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGroomTest, "EngineWire.Character.Groom", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// A closed sphere of radius Radius, its triangles facing out.
McpGroom::FSurface GrSphere(float Radius)
{
	TArray<FVector3f> Points;
	TArray<int32> Indices;
	constexpr int32 Rings = 16, Sides = 24;
	for (int32 Ring = 0; Ring <= Rings; ++Ring)
	{
		const float Polar = PI * Ring / Rings;
		for (int32 Side = 0; Side < Sides; ++Side)
		{
			const float Around = 2.f * PI * Side / Sides;
			Points.Add(Radius * FVector3f(FMath::Sin(Polar) * FMath::Cos(Around), FMath::Sin(Polar) * FMath::Sin(Around), FMath::Cos(Polar)));
		}
	}
	for (int32 Ring = 0; Ring < Rings; ++Ring)
	{
		for (int32 Side = 0; Side < Sides; ++Side)
		{
			const int32 A = Ring * Sides + Side, B = Ring * Sides + (Side + 1) % Sides, C = A + Sides, D = B + Sides;
			Indices.Append({A, C, B, B, C, D});
		}
	}
	McpGroom::FSurface Surface;
	Surface.Build(MoveTemp(Points), MoveTemp(Indices));
	return Surface;
}

TMap<FString, int32> GrCounts(const TSharedPtr<FJsonObject>& Verified, const TCHAR* Field)
{
	TMap<FString, int32> Out;
	for (const TSharedPtr<FJsonValue>& Row : Verified->GetArrayField(Field))
	{
		Out.Add(Row->AsObject()->GetStringField(TEXT("check")), static_cast<int32>(Row->AsObject()->GetNumberField(TEXT("count"))));
	}
	return Out;
}
} // namespace

bool FMcpGroomTest::RunTest(const FString& Parameters)
{
	const McpGroom::FSurface Head = GrSphere(10.f);
	TestTrue(TEXT("a point outside is in front"), FMath::IsNearlyEqual(Head.Nearest(FVector3f(0.f, 0.f, 15.f)), 5.0, 0.2));
	TestTrue(TEXT("the centre is behind"), Head.Nearest(FVector3f::ZeroVector) < -9.0);
	TestTrue(TEXT("the area is a sphere's"), FMath::IsNearlyEqual(Head.Area(), 4.0 * PI * 100.0, 15.0));

	McpGroom::FGrowth Growth;
	Growth.Strands = 400;
	Growth.LengthCm = 20.0;
	Growth.Droop = 1.0;
	McpGroom::FGroup Hair;
	Hair.Name = TEXT("Hair");
	Hair.Strands = McpGroom::Grow(Head, &Head, Growth);
	TestEqual(TEXT("every strand grown"), Hair.Strands.Num(), 400);
	const McpGroom::FLimits Limits;
	const TSharedPtr<FJsonObject> Grown = McpGroom::Verify({Hair}, &Head, Limits);
	TestEqual(TEXT("grown hair passes its own checks"), Grown->GetStringField(TEXT("verdict")), FString(TEXT("ok")));
	// Short straight strands grown inward: each point mirrored through its root.
	McpGroom::FGrowth Short = Growth;
	Short.LengthCm = 8.0;
	Short.LengthJitter = 0.0;
	Short.Droop = 0.0;
	McpGroom::FGroup Inward{TEXT("Inward"), McpGroom::Grow(Head, nullptr, Short)};
	for (int32 Strand = 0, Offset = 0; Strand < Inward.Strands.Num(); Offset += Inward.Strands.Counts[Strand++])
	{
		const FVector3f Root = Inward.Strands.Points[Offset];
		for (int32 Point = Offset; Point < Offset + Inward.Strands.Counts[Strand]; ++Point)
		{
			Inward.Strands.Points[Point] = 2.f * Root - Inward.Strands.Points[Point];
		}
	}
	TestEqual(TEXT("strands grown into the head are buried"), GrCounts(McpGroom::Verify({Inward}, &Head, Limits), TEXT("problems")).FindRef(TEXT("buried_strands")), 1);

	McpGroom::FGroup Floating = Hair;
	Floating.Name = TEXT("Floating");
	for (FVector3f& Point : Floating.Strands.Points)
	{
		Point.Z += 5.f;
	}
	McpGroom::FGroup Broken{TEXT("Broken")};
	Broken.Strands.Points = {FVector3f(0.f, 0.f, 10.f)};
	Broken.Strands.Counts = {1};
	Broken.Strands.Radius = {0.f};
	Broken.bSimulate = Broken.bImportedGuides = true;
	const TMap<FString, int32> Problems = GrCounts(McpGroom::Verify({Floating, Broken, McpGroom::FGroup{TEXT("Empty")}}, &Head, Limits), TEXT("problems"));
	TestEqual(TEXT("floating_roots"), Problems.FindRef(TEXT("floating_roots")), 1);
	TestEqual(TEXT("degenerate_strands"), Problems.FindRef(TEXT("degenerate_strands")), 1);
	TestEqual(TEXT("zero_width"), Problems.FindRef(TEXT("zero_width")), 1);
	TestEqual(TEXT("missing_guides"), Problems.FindRef(TEXT("missing_guides")), 1);
	TestEqual(TEXT("empty_group"), Problems.FindRef(TEXT("empty_group")), 1);
	TestEqual(TEXT("no_surface"), GrCounts(McpGroom::Verify({Hair}, nullptr, Limits), TEXT("notes")).FindRef(TEXT("no_surface")), 1);
	return true;
}

#if MCP_HAS_GROOM
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGroomUndoTest, "EngineWire.Character.GroomUndo", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A groom made and bound to a character: making it leaves no undo step, and an undo of the binding takes the component off
// and leaves both assets whole. Recorded in the step, each was left dead over its file.
bool FMcpGroomUndoTest::RunTest(const FString& Parameters)
{
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	USkeletalMesh* Cube = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	if (!TestTrue(TEXT("undo: a subsystem, a level and the engine's skeletal cube"), Bridge && World && Cube))
	{
		return false;
	}
	const bool bWasDirty = World->GetOutermost()->IsDirty();
	const FString Name = TEXT("McpUndo_") + FGuid::NewGuid().ToString(EGuidFormats::Digits), Path = TEXT("/Game/McpGroomUndo/GR_") + Name, BindingPath = Path + TEXT("_Binding"), Id = TEXT("groom-undo");
	ASkeletalMeshActor* Body = World->SpawnActor<ASkeletalMeshActor>();
	Body->GetSkeletalMeshComponent()->SetSkeletalMeshAsset(Cube);
	Body->SetActorLabel(Name);
	GEditor->ResetTransaction(FText::FromString(TEXT("groom undo test")));
	const TSharedPtr<FJsonObject> Make = MakeShared<FJsonObject>(), Bind = MakeShared<FJsonObject>();
	Make->SetStringField(TEXT("meshPath"), Cube->GetPathName());
	Make->SetStringField(TEXT("groomPath"), Path);
	Make->SetNumberField(TEXT("strands"), 60);
	Make->SetNumberField(TEXT("pointsPerStrand"), 4);
	Make->SetNumberField(TEXT("lengthCm"), 3);
	const FMcpCapturedResponse Made = McpCaptureResponse(Id, [&]() { McpGroom::HandleMakeGroom(*Bridge, Id, Make, nullptr); }, false);
	const TWeakObjectPtr<UObject> Groom = FindObject<UObject>(nullptr, *(Path + TEXT(".GR_") + Name));
	if (TestTrue(FString::Printf(TEXT("undo: a groom is made (%s)"), *Made.Message), Made.bSuccess && Groom.IsValid()))
	{
		TestFalse(TEXT("undo: which no step holds"), GEditor->Trans->CanUndo());
		Bind->SetStringField(TEXT("groomPath"), Path);
		Bind->SetStringField(TEXT("actorName"), Name);
		Bind->SetStringField(TEXT("bindingPath"), BindingPath);
		const FMcpCapturedResponse Bound = McpCaptureResponse(Id, [&]() { McpGroom::HandleBindGroom(*Bridge, Id, Bind, nullptr); }, false);
		const auto Worn = [Body]() { return Body->GetInstanceComponents().Num(); };
		if (TestTrue(FString::Printf(TEXT("undo: and bound to a character (%s)"), *Bound.Message), Bound.bSuccess && Worn() == 1))
		{
			const TWeakObjectPtr<UObject> Binding = FindObject<UObject>(nullptr, *(BindingPath + TEXT(".GR_") + Name + TEXT("_Binding")));
			TestTrue(TEXT("undo: one undo"), Binding.IsValid() && GEditor->UndoTransaction());
			TestEqual(TEXT("undo: takes the component off"), Worn(), 0);
			TestTrue(TEXT("undo: both assets are whole"), Groom.IsValid() && Binding.IsValid());
		}
	}
	World->EditorDestroyActor(Body, false);
	GEditor->ResetTransaction(FText::FromString(TEXT("groom undo test")));
	McpSafeOperations::McpDeleteAssetAndFile(BindingPath);
	McpSafeOperations::McpDeleteAssetAndFile(Path);
	World->GetOutermost()->SetDirtyFlag(bWasDirty);
	return true;
}
#endif
#endif
