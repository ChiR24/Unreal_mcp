// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpAutoRigSweep.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSkinSidesTest, "EngineWire.Character.SkinSides", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSkinAuditTest, "EngineWire.Character.SkinAudit", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
/** A suit in small: plates that each follow one bone, and a sleeve under them that bends at the elbow. */
struct FSmallSuit
{
	McpAutoRig::FSurface Surface;
	McpAutoRig::FSkeleton Skeleton;
	TArray<TArray<McpAutoRig::FInfluence>> Weights;

	FSmallSuit()
	{
		for (int32 I = 0; I < 3; ++I) // shoulder, elbow, hand, each 50 cm along X
		{
			McpAutoRig::FBone Bone;
			Bone.Name = FName(*FString::Printf(TEXT("suit%d"), I));
			Bone.Parent = I - 1;
			Bone.Local = FTransform(FVector3d(I ? 50.0 : 0.0, 0.0, 0.0));
			Skeleton.Bones.Add(Bone);
		}
		Skeleton.Resolve();
		Tube(FVector3d(-10, 0, 0), FVector3d(48, 0, 0), 10.0, 0, 0);
		Tube(FVector3d(44, 2, 0), FVector3d(98, 2, 0), 10.0, 1, 1);  // runs into the upper arm's plate at rest
		Tube(FVector3d(94, 0, 1), FVector3d(120, 0, 1), 10.0, 2, 2); // and the hand's into this one
		Tube(FVector3d(30, 0, 0), FVector3d(70, 0, 0), 8.0, 0, 1);
		Tube(FVector3d(75, -20, 43), FVector3d(75, 20, 43), 8.0, 0, 0); // a block where the forearm goes when it bends up
	}

	/** An open tube of 20 rings of 12 corners, following From's bone at its start and To's at its end. */
	void Tube(const FVector3d& Start, const FVector3d& End, double Radius, int32 From, int32 To)
	{
		const FVector3d Along = (End - Start).GetSafeNormal();
		const FVector3d Side = FVector3d(0, 0, 1), Across = Along ^ Side;
		const int32 First = Surface.Positions.Num();
		for (int32 Ring = 0; Ring < 20; ++Ring)
		{
			const double At = Ring / 19.0;
			for (int32 Corner = 0; Corner < 12; ++Corner)
			{
				const double Turn = UE_DOUBLE_TWO_PI * (Corner + 0.37) / 12.0;
				Surface.Positions.Add(FMath::Lerp(Start, End, At) + Radius * (FMath::Cos(Turn) * Side + FMath::Sin(Turn) * Across));
				const float Share = From == To ? 1.0f : 1.0f - float(FMath::SmoothStep(0.3, 0.7, At));
				TArray<McpAutoRig::FInfluence>& W = Weights.AddDefaulted_GetRef();
				if (Share > 0.0f) W.Add({From, Share});
				if (Share < 1.0f) W.Add({To, 1.0f - Share});
				if (Ring == 0) continue;
				const int32 A = First + 12 * Ring + Corner, B = First + 12 * Ring + (Corner + 1) % 12;
				Surface.Triangles.Append({A - 12, B - 12, B, A - 12, B, A});
			}
		}
	}

	McpSpatial::FMesh Bent(const FQuat& Turn) const
	{
		TArray<FTransform> Comp;
		for (int32 I = 0; I < 3; ++I)
		{
			FTransform Local = Skeleton.Bones[I].Local;
			if (I == 1) Local.SetRotation(Turn);
			Comp.Add(I ? Local * Comp[I - 1] : Local);
		}
		McpSpatial::FMesh Mesh;
		Mesh.Indices = Surface.Triangles;
		McpAutoRig::Skin(Surface, Skeleton, Weights, Comp, Mesh.Positions);
		return Mesh;
	}
};
} // namespace

// The audit held the editor for 161 s on a suit of 450,000 triangles: each pose was searched whole, though all but the elbow moves as
// two pieces. What the shorter search leaves out must be what stood so at rest already, pair for pair.
bool FMcpSkinSidesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FSmallSuit Suit;
	const TArray<uint8> Sides = McpAutoRig::SidesOf(Suit.Surface, Suit.Skeleton, Suit.Weights, {false, true, true});
	TestTrue(TEXT("plates of either side, and a sleeve between them"), Sides.Contains(1) && Sides.Contains(2) && Sides.Contains(0));
	const double Weld = 1e-4;
	const TSet<TPair<int32, int32>> Rest(McpSpatial::CrossingTriangles(Suit.Bent(FQuat::Identity), Weld));
	int32 LeftOut = 0, Fresh = 0;
	for (const FQuat& Turn : {FQuat(FVector3d::YAxisVector, -1.0), FQuat(FVector3d::YAxisVector, 1.0), FQuat(FVector3d::ZAxisVector, 1.2), FQuat(FVector3d::XAxisVector, 0.8)})
	{
		const McpSpatial::FMesh Posed = Suit.Bent(Turn);
		const TSet<TPair<int32, int32>> Whole(McpSpatial::CrossingTriangles(Posed, Weld)), Short(McpSpatial::CrossingTriangles(Posed, Weld, 100000, nullptr, Sides));
		bool bSame = true;
		for (const TPair<int32, int32>& Pair : Whole)
		{
			const bool bWithin = Sides[Pair.Key] != 0 && Sides[Pair.Key] == Sides[Pair.Value];
			bSame &= bWithin ? Rest.Contains(Pair) && !Short.Contains(Pair) : Short.Contains(Pair);
			LeftOut += bWithin;
			Fresh += !Rest.Contains(Pair);
		}
		TestTrue(TEXT("only what stood so at rest is left out"), bSame && Whole.Includes(Short));
	}
	TestTrue(FString::Printf(TEXT("of both there was some (%d left out, %d new)"), LeftOut, Fresh), LeftOut > 0 && Fresh > 0);

	McpAutoRig::FAuditOptions Few;
	Few.bSweep = false;
	Few.LeakShare = 1.0; // 200 vertices are enough to tell all from none
	const int32 Every = Suit.Surface.Positions.Num() / 200;
	const TSharedPtr<FJsonObject> Leak = McpAutoRig::AuditSkin(Suit.Surface, Suit.Skeleton, Suit.Weights, Few)->GetObjectField(TEXT("rules"))->GetObjectField(TEXT("leak"));
	const double Checked = Leak->GetNumberField(TEXT("checked"));
	TestTrue(FString::Printf(TEXT("one vertex in %d is looked at (%.0f)"), Every, Checked), Every > 1 && Checked > 0 && Checked <= Suit.Surface.Positions.Num() / Every + 1);
	return true;
}

bool FMcpSkinAuditTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("subsystem"), Bridge)) return false;
	const FString Whole = TEXT("skin-audit"), Stopped = TEXT("skin-audit-stopped");
	for (const FString& Id : {Whole, Stopped})
	{
		const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
		Payload->SetStringField(TEXT("action"), TEXT("audit_skin_weights"));
		Payload->SetStringField(TEXT("skeletalMeshPath"), TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP"));
		FMcpResponseCaptureRegistry::Get().Begin(Id, false);
		Bridge->RunHandlerInProcess(Id, TEXT("animation_physics"), Payload, nullptr);
		TestFalse(TEXT("the editor goes on while the skin is proved"), FMcpResponseCaptureRegistry::Get().HasReply(Id));
	}
	TestTrue(TEXT("a cancel is taken as one that stops it"), Bridge->ClaimAutomationRequestCancellation(Stopped));
	Bridge->CancelAutomationRequest(Stopped);
	const double Until = FPlatformTime::Seconds() + 90.0;
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Whole, Stopped, Until]() {
		FMcpResponseCaptureRegistry& Capture = FMcpResponseCaptureRegistry::Get();
		if ((!Capture.HasReply(Whole) || !Capture.HasReply(Stopped)) && FPlatformTime::Seconds() < Until) return false;
		TestEqual(TEXT("the stopped one says so"), Capture.End(Stopped).ErrorCode, FString(TEXT("CANCELLED")));
		const FMcpCapturedResponse Reply = Capture.End(Whole);
		TestTrue(FString::Printf(TEXT("the other is answered (%s)"), *Reply.Message), Reply.bSuccess && Reply.Result.IsValid());
		if (!Reply.Result.IsValid()) return true;
		TestTrue(TEXT("with every rule and pose"), Reply.Result->GetObjectField(TEXT("rules"))->HasField(TEXT("rom_self_intersection")) && Reply.Result->GetNumberField(TEXT("poses")) > 50.0);
		TestTrue(TEXT("of the mesh asked about"), Reply.Result->GetStringField(TEXT("skeletalMeshPath")).Contains(TEXT("TutorialTPP")));
		return true;
	}));
	return true;
}
#endif
