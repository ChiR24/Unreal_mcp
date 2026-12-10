// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics audit_locomotion (oracle): each clip read (McpLocomotionClip) and audited for foot
// skate (McpLocomotionAudit). A set of clips (or a blend space's samples) is then covered over direction and speed: per
// speed ring, the sectors no clip points into and the widest gap between directions. A blend space's samples are checked against their clips: a sample placed at a velocity its clip's feet do
// not move at slides the feet by the difference wherever it plays.

#include "Locomotion/McpLocomotionClip.h"

#include "Animation/AnimSequence.h"
#include "Animation/BlendSpace.h"
#include "Animation/BlendSpace1D.h"
#include "Animation/Skeleton.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/SkeletalMesh.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"

namespace McpLocomotion
{
namespace
{
// What a blend space axis stands for, from its name.
enum class EAxis : uint8 { Unknown, Speed, Direction, Forward, Right };
EAxis AxisOf(const FString& Name)
{
	const FString N = Name.ToLower();
	if (N.Contains(TEXT("dir")) || N.Contains(TEXT("angle")) || N.Contains(TEXT("yaw"))) return EAxis::Direction;
	if (N.Contains(TEXT("forward")) || N.Contains(TEXT("fwd"))) return EAxis::Forward;
	if (N.Contains(TEXT("right")) || N.Contains(TEXT("side")) || N.Contains(TEXT("lateral")) || N.Contains(TEXT("strafe"))) return EAxis::Right;
	if (N.Contains(TEXT("speed")) || N.Contains(TEXT("velocity"))) return EAxis::Speed;
	return EAxis::Unknown;
}
} // namespace

bool HandleAuditLocomotion(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	TArray<UAnimSequence*> Sequences;
	TArray<FString> Paths;
	if (FString One; Payload->TryGetStringField(TEXT("animationPath"), One) && !One.IsEmpty()) Paths.Add(One);
	const TArray<TSharedPtr<FJsonValue>>* Many = nullptr;
	if (Payload->TryGetArrayField(TEXT("animationPaths"), Many) && Many)
	{
		for (const TSharedPtr<FJsonValue>& V : *Many) Paths.Add(V->AsString());
	}
	for (const FString& P : Paths)
	{
		UAnimSequence* S = Cast<UAnimSequence>(McpLoadAsset(SanitizeProjectRelativePath(P)));
		if (!S)
		{
			Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No animation sequence at %s"), *P), TEXT("ASSET_NOT_FOUND"));
			return true;
		}
		Sequences.Add(S);
	}
	UBlendSpace* Blend = nullptr;
	if (FString B; Payload->TryGetStringField(TEXT("blendSpacePath"), B) && !B.IsEmpty())
	{
		Blend = Cast<UBlendSpace>(McpLoadAsset(SanitizeProjectRelativePath(B)));
		if (!Blend)
		{
			Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No blend space at %s"), *B), TEXT("ASSET_NOT_FOUND"));
			return true;
		}
		for (const FBlendSample& S : Blend->GetBlendSamples())
		{
			if (UAnimSequence* A = Cast<UAnimSequence>(S.Animation.Get())) Sequences.AddUnique(A);
		}
	}
	if (Sequences.IsEmpty())
	{
		Self.SendAutomationError(Socket, RequestId, TEXT("Give animationPath, animationPaths or blendSpacePath (with sequence samples)"), TEXT("MISSING_PARAMETER"));
		return true;
	}
	USkeletalMesh* Mesh = nullptr;
	if (FString M; Payload->TryGetStringField(TEXT("skeletalMeshPath"), M) && !M.IsEmpty())
	{
		Mesh = Cast<USkeletalMesh>(McpLoadAsset(SanitizeProjectRelativePath(M)));
		if (!Mesh)
		{
			Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No skeletal mesh at %s"), *M), TEXT("ASSET_NOT_FOUND"));
			return true;
		}
	}
	else if (USkeleton* Sk = Sequences[0]->GetSkeleton())
	{
		Mesh = Sk->GetPreviewMesh(true);
	}
	FBodyFrame Body;
	FString Why;
	if (!FindLimbs(Payload, Mesh, Body, Why))
	{
		Self.SendAutomationError(Socket, RequestId, Why, TEXT("NO_FEET"));
		return true;
	}
	const double Rate = McpCharJson::Number(Payload, TEXT("sampleRate"), 120.0, 10.0, 1000.0);
	const FAuditOptions Options = ReadAuditOptions(Payload);
	TArray<TSharedPtr<FJsonValue>> ClipRows;
	TArray<FClipMotion> Motions;
	TMap<UAnimSequence*, FClipMotion> MotionOf;
	TMap<UAnimSequence*, FVector2D> VelocityOf;
	int32 SkateFailed = 0, Unplanted = 0; // clips that skate; clips no foot of which ever plants (they fail too)
	for (UAnimSequence* S : Sequences)
	{
		FClip Clip;
		if (!ReadClip(S, Body, Rate, Clip, Why))
		{
			Self.SendAutomationError(Socket, RequestId, Why, TEXT("EMPTY_ANIMATION"));
			return true;
		}
		const FClipAudit A = AuditClip(Clip, Body, Options);
		SkateFailed += !A.bPass && A.ContactSamples > 0 ? 1 : 0;
		Unplanted += A.ContactSamples == 0 ? 1 : 0;
		ClipRows.Add(MakeShared<FJsonValueObject>(A.Json));
		Motions.Add(A.Motion);
		MotionOf.Add(S, A.Motion);
		const double Rad = FMath::DegreesToRadians(A.Motion.DirectionDeg);
		VelocityOf.Add(S, A.Motion.Speed * FVector2D(FMath::Cos(Rad), FMath::Sin(Rad))); // (forward, right)
	}
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("feetFrom"), Body.From);
	TArray<TSharedPtr<FJsonValue>> Limbs;
	for (const FLimb& L : Body.Limbs)
	{
		TSharedPtr<FJsonObject> O = MakeShared<FJsonObject>();
		O->SetStringField(TEXT("ankle"), L.Ankle.ToString());
		if (!L.Toe.IsNone()) O->SetStringField(TEXT("ball"), L.Toe.ToString());
		Limbs.Add(MakeShared<FJsonValueObject>(O));
	}
	Result->SetArrayField(TEXT("feet"), Limbs);
	Result->SetArrayField(TEXT("forward"), {MakeShared<FJsonValueNumber>(McpCharJson::RoundTo(Body.Forward.X, 0.001)), MakeShared<FJsonValueNumber>(McpCharJson::RoundTo(Body.Forward.Y, 0.001))});
	Result->SetArrayField(TEXT("clips"), ClipRows);
	TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
	auto Rule = [&](const TCHAR* Name, int32 Checked, int32 Failed)
	{
		TSharedPtr<FJsonObject> R = MakeShared<FJsonObject>();
		R->SetNumberField(TEXT("checked"), Checked);
		R->SetNumberField(TEXT("failed"), Failed);
		Rules->SetObjectField(Name, R);
	};
	Rule(TEXT("skate"), Sequences.Num(), SkateFailed + Unplanted);
	int32 Failed = SkateFailed + Unplanted;
	// Coverage: of a set, or of a blend space's clips.
	bool bCover = Blend != nullptr || Sequences.Num() > 1;
	Payload->TryGetBoolField(TEXT("coverage"), bCover);
	if (bCover)
	{
		TArray<double> Edges;
		const TArray<TSharedPtr<FJsonValue>>* E = nullptr;
		if (Payload->TryGetArrayField(TEXT("speedRings"), E) && E)
		{
			for (const TSharedPtr<FJsonValue>& V : *E) Edges.Add(V->AsNumber());
		}
		const double Idle = McpCharJson::Number(Payload, TEXT("idleSpeed"), 10.0, 0.0, 1000.0);
		const FCoverage C = Cover(Motions, static_cast<int32>(McpCharJson::Number(Payload, TEXT("sectors"), 8.0, 1.0, 72.0)), Edges, Idle);
		TSharedPtr<FJsonObject> Cov = MakeShared<FJsonObject>();
		Cov->SetNumberField(TEXT("sectors"), C.Sectors);
		Cov->SetBoolField(TEXT("idle"), C.bIdle);
		TArray<TSharedPtr<FJsonValue>> Rings;
		for (const FRingCoverage& R : C.Rings)
		{
			TSharedPtr<FJsonObject> O = MakeShared<FJsonObject>();
			O->SetNumberField(TEXT("low"), R.Low);
			O->SetNumberField(TEXT("high"), FMath::Min(R.High, 1e6));
			TArray<TSharedPtr<FJsonValue>> Names, Holes;
			for (int32 I : R.Clips) Names.Add(MakeShared<FJsonValueString>(Motions[I].Name));
			for (double H : R.HolesDeg) Holes.Add(MakeShared<FJsonValueNumber>(McpCharJson::RoundTo(H)));
			O->SetArrayField(TEXT("clips"), Names);
			O->SetArrayField(TEXT("holesDeg"), Holes);
			O->SetNumberField(TEXT("maxGapDeg"), McpCharJson::RoundTo(R.MaxGapDeg));
			Rings.Add(MakeShared<FJsonValueObject>(O));
		}
		Cov->SetArrayField(TEXT("rings"), Rings);
		Result->SetObjectField(TEXT("coverage"), Cov);
		Rule(TEXT("coverage"), C.Sectors * C.Rings.Num(), C.Holes());
		Failed += C.Holes();
	}
	// A blend space's samples against what their clips' feet do.
	if (Blend)
	{
		TArray<EAxis> Axes;
		const int32 NumAxes = Blend->IsA<UBlendSpace1D>() ? 1 : 2;
		for (int32 I = 0; I < 2; ++I)
		{
			const FBlendParameter& P = Blend->GetBlendParameter(I);
			Axes.Add(I < NumAxes ? AxisOf(P.DisplayName) : EAxis::Unknown);
		}
		const bool bKnown = Axes.Contains(EAxis::Speed) || Axes.Contains(EAxis::Forward) || Axes.Contains(EAxis::Right);
		TArray<TSharedPtr<FJsonValue>> Rows;
		int32 Mismatched = 0;
		for (const FBlendSample& S : Blend->GetBlendSamples())
		{
			UAnimSequence* A = Cast<UAnimSequence>(S.Animation.Get());
			if (!A || !VelocityOf.Contains(A)) continue;
			double Speed = 0.0, Dir = 0.0, Fwd = 0.0, Right = 0.0;
			bool bSpeed = false, bComp = false;
			for (int32 I = 0; I < 2; ++I)
			{
				const double V = S.SampleValue[I];
				switch (Axes[I])
				{
				case EAxis::Speed: Speed = V; bSpeed = true; break;
				case EAxis::Direction: Dir = V; break;
				case EAxis::Forward: Fwd = V; bComp = true; break;
				case EAxis::Right: Right = V; bComp = true; break;
				default: break;
				}
			}
			const FVector2D Declared = bComp ? FVector2D(Fwd, Right) : (bSpeed ? Speed * FVector2D(FMath::Cos(FMath::DegreesToRadians(Dir)), FMath::Sin(FMath::DegreesToRadians(Dir))) : FVector2D::ZeroVector);
			const FVector2D Measured = VelocityOf[A];
			const double Slide = (Declared - Measured).Size();
			const bool bBad = bKnown && Slide > Options.SkateThreshold;
			Mismatched += bBad ? 1 : 0;
			TSharedPtr<FJsonObject> O = MakeShared<FJsonObject>();
			O->SetStringField(TEXT("animation"), A->GetName());
			O->SetArrayField(TEXT("sampleValue"), {MakeShared<FJsonValueNumber>(McpCharJson::RoundTo(S.SampleValue.X)), MakeShared<FJsonValueNumber>(McpCharJson::RoundTo(S.SampleValue.Y))});
			O->SetNumberField(TEXT("declaredSpeed"), McpCharJson::RoundTo(Declared.Size()));
			O->SetNumberField(TEXT("declaredDirectionDeg"), McpCharJson::RoundTo(FMath::RadiansToDegrees(FMath::Atan2(Declared.Y, Declared.X))));
			O->SetNumberField(TEXT("measuredSpeed"), McpCharJson::RoundTo(Measured.Size()));
			O->SetNumberField(TEXT("measuredDirectionDeg"), McpCharJson::RoundTo(MotionOf[A].DirectionDeg));
			O->SetNumberField(TEXT("slide"), McpCharJson::RoundTo(Slide));
			O->SetBoolField(TEXT("skates"), bBad);
			Rows.Add(MakeShared<FJsonValueObject>(O));
		}
		TSharedPtr<FJsonObject> BS = MakeShared<FJsonObject>();
		BS->SetStringField(TEXT("path"), Blend->GetPathName());
		TArray<TSharedPtr<FJsonValue>> AxisNames;
		for (int32 I = 0; I < NumAxes; ++I) AxisNames.Add(MakeShared<FJsonValueString>(Blend->GetBlendParameter(I).DisplayName));
		BS->SetArrayField(TEXT("axes"), AxisNames);
		BS->SetBoolField(TEXT("axesRead"), bKnown);
		BS->SetArrayField(TEXT("samples"), Rows);
		Result->SetObjectField(TEXT("blendSpace"), BS);
		Rule(TEXT("blend_space"), Rows.Num(), Mismatched);
		Failed += Mismatched;
	}
	Result->SetObjectField(TEXT("rules"), Rules);
	Result->SetStringField(TEXT("verdict"), Failed == 0 ? TEXT("pass") : TEXT("fail"));
	Self.SendAutomationResponse(Socket, RequestId, true,
		FString::Printf(TEXT("Locomotion of %d clip(s): %s (%d skating%s)"), Sequences.Num(), Failed == 0 ? TEXT("pass") : TEXT("fail"), SkateFailed,
			Unplanted > 0 ? *FString::Printf(TEXT(", %d with no foot planted: see the clip's why"), Unplanted) : TEXT("")), Result);
	return true;
}
} // namespace McpLocomotion
