// Copyright (c) 2025 EngineWire Contributors

#include "Groom/McpGroom.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "McpDomainPack.h"
#include "Testing/McpIsolatedTest.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"
#if MCP_HAS_GROOM
#include "GroomAsset.h"
#include "GroomComponent.h"
#include "Tests/PathGate/McpPathGateFixture.h"
#endif
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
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
			Indices.Append({A, B, C, B, D, C});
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
	McpGroom::FSurface Surface;
	const UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	const FMeshDescription* Source = McpHandlerUtils::MeshSource(Cube);
	if (!TestTrue(TEXT("a real Unreal mesh"), Source && Surface.Build(*Source))) return false;
	TestTrue(TEXT("above the top face is outside"), Surface.Nearest(FVector3f(10, 20, 60)) > 0.0);
	TestTrue(TEXT("the centre of the cube is inside"), Surface.Nearest(FVector3f::ZeroVector) < 0.0);
	const TArray<FVector3f> Points = {FVector3f::ZeroVector, FVector3f(0, 0.005f, 0), FVector3f(0.005f, 0, 0), FVector3f(0, 10, 0), FVector3f(10, 0, 0)};
	TestFalse(TEXT("no usable normal"), Surface.Build(Points, {0, 1, 2}));
	TestTrue(TEXT("the unusable face is excluded from sampling"), Surface.Build(Points, {0, 1, 2, 0, 3, 4}) && Surface.NumTriangles() == 1 && Surface.Area() == 50.0);
	McpGroom::FGrowth Straight;
	Straight.Strands = 1;
	Straight.Droop = 0.0;
	const auto Up = McpGroom::Grow(Surface, &Surface, Straight);
	TestTrue(TEXT("the strand starts above the top face and grows outward"), Up.Points[0].Z > 0 && Up.Points.Last().Z > Up.Points[0].Z);
	McpGroom::FGroup Dense{TEXT("Dense")};
	Dense.Strands.Points.Init(FVector3f(1, 1, 0), 9999);
	Dense.Strands.Counts.Init(1, 9999);
	Dense.Strands.Points.Last().Z = 2.f;
	const auto Row = McpGroom::Verify({Dense}, &Surface, {})->GetArrayField(TEXT("rows"))[0]->AsObject();
	TestEqual(TEXT("sampling stays within budget"), Row->GetNumberField(TEXT("checkedOnSurface")), 5000.0);
	TestEqual(TEXT("the last strand is checked too"), Row->GetNumberField(TEXT("maxRootGapCm")), 2.0);
	TestFalse(TEXT("a failed rebuild clears the old grid"), Surface.Build(Points, {0, 1, 2}));
	const auto Unmeasured = McpGroom::Verify({McpGroom::FGroup{TEXT("Invalid"), Up}}, &Surface, {});
	TestEqual(TEXT("a failed query is reported"), GrCounts(Unmeasured, TEXT("problems")).FindRef(TEXT("surface_query_failed")), 1);
	TestFalse(TEXT("the sentinel is never serialized"), Unmeasured->GetArrayField(TEXT("rows"))[0]->AsObject()->HasField(TEXT("maxRootGapCm")));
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
	Broken.bSimulate = Broken.bMissingImportedGuides = true;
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
	if (!McpRequireIsolatedTest(*this)) return false;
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
	if (!TestNotNull(TEXT("a skeletal mesh actor was placed"), Body)) return false;
	Body->GetSkeletalMeshComponent()->SetSkeletalMeshAsset(Cube);
	Body->SetActorLabel(Name);
	GEditor->ResetTransaction(FText::FromString(TEXT("groom undo test")));
	const TSharedPtr<FJsonObject> Make = MakeShared<FJsonObject>(), Bind = MakeShared<FJsonObject>();
	Make->SetStringField(TEXT("meshPath"), Cube->GetPathName());
	Make->SetStringField(TEXT("groomPath"), Path);
	Make->SetNumberField(TEXT("strands"), 16);
	Make->SetNumberField(TEXT("guideShare"), 0.1);
	Make->SetNumberField(TEXT("pointsPerStrand"), 4);
	Make->SetNumberField(TEXT("lengthCm"), 3);
	// Route as the editor does: a fallback in the Character pack must not claim a loaded adapter's actions.
	const auto Route = [&](const TCHAR* Action, const TSharedPtr<FJsonObject>& Payload) {
		return McpCaptureResponse(Id, [&]() {
			if (IMcpDomainPack* Pack = IMcpDomainPack::Find(FName(TEXT("animation_physics")), Action))
			{
				Pack->HandleAction(*Bridge, Id, Action, Payload, nullptr);
			}
		}, false);
	};
	const FMcpCapturedResponse Made = Route(TEXT("make_groom"), Make);
	const TWeakObjectPtr<UObject> Groom = FindObject<UObject>(nullptr, *(Path + TEXT(".GR_") + Name));
	if (TestTrue(FString::Printf(TEXT("undo: a groom is made (%s)"), *Made.Message), Made.bSuccess && Groom.IsValid()))
	{
		TestFalse(TEXT("undo: which no step holds"), GEditor->Trans->CanUndo());
		Bind->SetStringField(TEXT("groomPath"), Path);
		Bind->SetStringField(TEXT("meshPath"), Cube->GetPathName());
		const FMcpCapturedResponse Read = Route(TEXT("verify_groom"), Bind);
		const UGroomAsset* Built = Cast<UGroomAsset>(Groom.Get());
		const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
		if (TestTrue(TEXT("the registered route reads one built group"), Read.bSuccess && Read.Result && Read.Result->TryGetArrayField(TEXT("rows"), Rows) && Rows && Rows->Num() == 1 && Built && Built->GetHairGroupsInfo().Num() == 1))
		{
			const auto Group = (*Rows)[0]->AsObject();
			TestEqual(TEXT("built guides, not rounded density"), static_cast<int32>(Group->GetNumberField(TEXT("guides"))), Built->GetHairGroupsInfo()[0].NumGuides);
			TestEqual(TEXT("generated guides"), Group->GetStringField(TEXT("guideSource")), FString(TEXT("generated")));
		}
		Bind->RemoveField(TEXT("meshPath"));
		Bind->SetStringField(TEXT("bindingPath"), BindingPath);
		Bind->SetStringField(TEXT("actorName"), Name.LeftChop(3));
		TestEqual(TEXT("no partial matches on a write"), Route(TEXT("bind_groom"), Bind).ErrorCode, FString(TEXT("NOT_FOUND")));
		Bind->SetStringField(TEXT("actorName"), Name);
		Bind->SetStringField(TEXT("componentName"), Body->GetSkeletalMeshComponent()->GetName());
		TestEqual(TEXT("a mesh owns this name"), Route(TEXT("bind_groom"), Bind).ErrorCode, FString(TEXT("INVALID_ARGUMENT")));
		UGroomComponent* Other = NewObject<UGroomComponent>(Body, TEXT("OtherHair"));
		Other->RegisterComponent();
		Bind->SetStringField(TEXT("componentName"), Other->GetName());
		TestEqual(TEXT("a detached groom cannot silently be rebound"), Route(TEXT("bind_groom"), Bind).ErrorCode, FString(TEXT("INVALID_ARGUMENT")));
		Other->DestroyComponent();
		Bind->RemoveField(TEXT("componentName"));
		{
			FMcpPathGateFixture Paths;
			Paths.A.AllowedPathPrefixes.Add(World->GetOutermost()->GetName());
			Paths.A.AllowedPathPrefixes.Add(TEXT("/Game/McpGroomUndo"));
			UPackage* Package = McpCreatePackageOrNull(Paths.TeamB / TEXT("SK_Other"));
			Paths.Packages.Add(Package);
			USkeletalMesh* Foreign = DuplicateObject<USkeletalMesh>(Cube, Package, TEXT("SK_Other"));
			Paths.Keep(Foreign);
			Body->GetSkeletalMeshComponent()->SetSkeletalMeshAsset(Foreign);
			{
				const McpCapabilityPrincipal::FActiveRequestScope Scope(&Paths.A);
				TestEqual(TEXT("the actor does not grant its mesh"), Route(TEXT("bind_groom"), Bind).ErrorCode, FString(TEXT("PATH_NOT_PERMITTED")));
			}
			Body->GetSkeletalMeshComponent()->SetSkeletalMeshAsset(Cube);
		}
		TestFalse(TEXT("refusals create no binding"), FindPackage(nullptr, *BindingPath) || FPackageName::DoesPackageExist(BindingPath));
		GEditor->ResetTransaction(FText::FromString(TEXT("groom undo test: setup complete")));
		const FMcpCapturedResponse Bound = Route(TEXT("bind_groom"), Bind);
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
