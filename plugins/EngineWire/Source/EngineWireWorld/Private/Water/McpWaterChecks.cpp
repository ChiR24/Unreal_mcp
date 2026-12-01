// Copyright (c) 2025 EngineWire Contributors
//
// verify_water's checks of each water body: its shape, a river's flow, the ground under and beside it, and whether a
// water zone renders it.

#include "Water/McpWaterVerify.h"

#include "Components/SplineComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Responses/McpResponseVerify.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "Foundation/Reflection/McpReflectRead.h"
#include "GameFramework/Actor.h"

namespace McpWaterVerify
{
namespace
{
TSharedPtr<FJsonObject> Spot(const FVector& At)
{
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetNumberField(TEXT("x"), McpRoundTo(At.X, 1.0));
	Out->SetNumberField(TEXT("y"), McpRoundTo(At.Y, 1.0));
	Out->SetNumberField(TEXT("z"), McpRoundTo(At.Z, 1.0));
	return Out;
}

TSharedPtr<FJsonObject> Finding(const TCHAR* Check, const FString& Text, const FVector* At = nullptr)
{
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("check"), Check);
	Out->SetStringField(TEXT("text"), Text);
	if (At)
	{
		Out->SetObjectField(TEXT("at"), Spot(*At));
	}
	return Out;
}

// The ground under a point: the first world-static surface a ray from Top down to Bottom meets, ignoring water bodies.
bool GroundAt(UWorld* World, const McpWater::FScene& Scene, const FVector& Top, double Bottom, double& OutZ)
{
	FCollisionQueryParams Params(SCENE_QUERY_STAT(McpWaterGround), true);
	for (const McpWater::FBody& Body : Scene.Bodies)
	{
		Params.AddIgnoredActor(Body.Actor);
	}
	FHitResult Hit;
	if (World->LineTraceSingleByObjectType(Hit, Top, FVector(Top.X, Top.Y, Bottom), FCollisionObjectQueryParams(ECC_WorldStatic), Params))
	{
		OutZ = Hit.ImpactPoint.Z;
		return true;
	}
	return false;
}

bool SegmentsCross(const FVector2D& P, const FVector2D& P2, const FVector2D& Q, const FVector2D& Q2, FVector2D& OutAt)
{
	const FVector2D R = P2 - P, S = Q2 - Q;
	const double Den = R.X * S.Y - R.Y * S.X;
	if (FMath::Abs(Den) < 1e-9)
	{
		return false;
	}
	const FVector2D QP = Q - P;
	const double T = (QP.X * S.Y - QP.Y * S.X) / Den, U = (QP.X * R.Y - QP.Y * R.X) / Den;
	OutAt = P + T * R;
	return T > 0.0 && T < 1.0 && U > 0.0 && U < 1.0;
}

void CheckShape(const McpWater::FBody& Body, const FOptions& Options, TArray<TSharedPtr<FJsonValue>>& Out)
{
	if (!Body.Spline)
	{
		Out.Add(MakeShared<FJsonValueObject>(Finding(TEXT("shape"), TEXT("It has no water spline, so it has no shape."))));
		return;
	}
	const int32 Points = Body.Spline->GetNumberOfSplinePoints();
	const bool bLoop = Body.Kind != McpWater::EKind::River;
	if (Points < (bLoop ? 3 : 2))
	{
		Out.Add(MakeShared<FJsonValueObject>(Finding(TEXT("shape"), FString::Printf(TEXT("Its spline has %d point(s); a %s needs %d or more."), Points, McpWater::KindName(Body.Kind), bLoop ? 3 : 2))));
		return;
	}
	if (bLoop && !Body.Spline->IsClosedLoop())
	{
		Out.Add(MakeShared<FJsonValueObject>(Finding(TEXT("shape"), TEXT("Its shoreline spline is open, so the water has no inside."))));
	}
	const TArray<FVector> Shore = McpWater::Sample(Body.Spline, Options.SampleCm, bLoop);
	const int32 N = Shore.Num();
	for (int32 A = 0; A + 1 < N + (bLoop ? 1 : 0); ++A)
	{
		for (int32 B = A + 2; B + 1 < N + (bLoop ? 1 : 0); ++B)
		{
			if (bLoop && A == 0 && B == N - 1)
			{
				continue;
			}
			FVector2D At;
			if (SegmentsCross(FVector2D(Shore[A]), FVector2D(Shore[(A + 1) % N]), FVector2D(Shore[B]), FVector2D(Shore[(B + 1) % N]), At))
			{
				const FVector Where(At, Shore[A].Z);
				Out.Add(MakeShared<FJsonValueObject>(Finding(TEXT("shape"), FString::Printf(TEXT("Its %s crosses itself, so the water surface folds over."), bLoop ? TEXT("shoreline") : TEXT("course")), &Where)));
				return;
			}
		}
	}
}

void CheckRiver(UWorld* World, const McpWater::FScene& Scene, const McpWater::FBody& Body, const FOptions& Options, TArray<TSharedPtr<FJsonValue>>& Out)
{
	const double Length = Body.Spline->GetSplineLength();
	const int32 Steps = FMath::Clamp(FMath::CeilToInt(Length / Options.SampleCm), 1, 4096);
	// The flow runs from the spline's start unless the velocity along it is set backward.
	const bool bForward = McpWater::MetadataAt(Body, TEXT("WaterVelocityScalar"), 0.5f * (Body.Spline->GetNumberOfSplinePoints() - 1), 1.0) >= 0.0;
	double RiseStart = -1.0, Rise = 0.0;
	FVector RiseAt = FVector::ZeroVector;
	int32 Buried = 0, Hanging = 0;
	FVector BuriedAt = FVector::ZeroVector, HangingAt = FVector::ZeroVector;
	FVector Previous = FVector::ZeroVector;
	for (int32 Step = 0; Step <= Steps; ++Step)
	{
		const double Along = Length * (bForward ? Step : Steps - Step) / Steps;
		const FVector At = Body.Spline->GetLocationAtDistanceAlongSpline(Along, ESplineCoordinateSpace::World);
		if (Step > 0 && At.Z - Previous.Z > Options.UphillToleranceCm)
		{
			RiseStart = RiseStart < 0.0 ? Along : RiseStart;
			Rise += At.Z - Previous.Z;
			RiseAt = RiseAt.IsZero() ? At : RiseAt;
		}
		else if (RiseStart >= 0.0)
		{
			Out.Add(MakeShared<FJsonValueObject>(Finding(TEXT("flow"), FString::Printf(TEXT("It flows uphill by %.0f cm over %.0f m."), Rise, FMath::Abs(Along - RiseStart) / 100.0), &RiseAt)));
			RiseStart = -1.0;
			Rise = 0.0;
			RiseAt = FVector::ZeroVector;
		}
		Previous = At;
		const float Key = Body.Spline->GetInputKeyAtDistanceAlongSpline(Along);
		const double Depth = McpWater::MetadataAt(Body, TEXT("Depth"), Key, 128.0);
		double Ground = 0.0;
		const bool bHit = GroundAt(World, Scene, At + FVector(0, 0, 5000.0), At.Z - Options.GroundTraceCm, Ground);
		if (bHit && Ground > At.Z + Options.UphillToleranceCm)
		{
			BuriedAt = Buried++ ? BuriedAt : At;
		}
		else if (!bHit || Ground < At.Z - 2.0 * Depth - 300.0)
		{
			HangingAt = Hanging++ ? HangingAt : At;
		}
	}
	if (RiseStart >= 0.0)
	{
		Out.Add(MakeShared<FJsonValueObject>(Finding(TEXT("flow"), FString::Printf(TEXT("It flows uphill by %.0f cm to its end."), Rise), &RiseAt)));
	}
	if (Buried)
	{
		Out.Add(MakeShared<FJsonValueObject>(Finding(TEXT("ground"), FString::Printf(TEXT("The ground rises above its surface at %d of %d points along it, so the water is hidden under it."), Buried, Steps + 1), &BuriedAt)));
	}
	if (Hanging)
	{
		Out.Add(MakeShared<FJsonValueObject>(Finding(TEXT("ground"), FString::Printf(TEXT("Its surface hangs more than twice its depth (plus 3 m) above the ground at %d of %d points, with no bed under it."), Hanging, Steps + 1), &HangingAt)));
	}
}

// A lake's shore should meet the ground: where the ground under the shoreline lies well below the surface, the water
// stands as a wall with nothing holding it.
void CheckShore(UWorld* World, const McpWater::FScene& Scene, const McpWater::FBody& Body, const FOptions& Options, TArray<TSharedPtr<FJsonValue>>& Out)
{
	int32 Spills = 0;
	FVector SpillAt = FVector::ZeroVector;
	const TArray<FVector> Shore = McpWater::Sample(Body.Spline, Options.SampleCm, true);
	for (const FVector& At : Shore)
	{
		double Ground = 0.0;
		if (!GroundAt(World, Scene, At + FVector(0, 0, 5000.0), At.Z - Options.GroundTraceCm, Ground) || Ground < At.Z - 200.0)
		{
			SpillAt = Spills++ ? SpillAt : At;
		}
	}
	if (Spills)
	{
		Out.Add(MakeShared<FJsonValueObject>(Finding(TEXT("ground"), FString::Printf(TEXT("At %d of %d shoreline points the ground is more than 2 m below the surface, so the water stands as a wall there."), Spills, Shore.Num()), &SpillAt)));
	}
}
} // namespace

void JudgeBodies(UWorld* World, const McpWater::FScene& Scene, const FOptions& Options, FVerdict& Out)
{
	TMap<FString, int32> Kinds;
	for (const McpWater::FBody& Body : Scene.Bodies)
	{
		if (Options.Only.Num() && !Options.Only.Contains(Body.Actor))
		{
			continue;
		}
		++Out.Checked;
		TArray<TSharedPtr<FJsonValue>> Problems;
		CheckShape(Body, Options, Problems);
		if (Body.Spline && Body.Kind == McpWater::EKind::River && Body.Spline->GetNumberOfSplinePoints() >= 2)
		{
			CheckRiver(World, Scene, Body, Options, Problems);
		}
		else if (Body.Spline && Body.Kind == McpWater::EKind::Lake && Body.Spline->GetNumberOfSplinePoints() >= 3)
		{
			CheckShore(World, Scene, Body, Options, Problems);
		}
		if (Scene.bHasZoneClass && !McpWater::ZoneAt(Scene, Body.Actor->GetComponentsBoundingBox().GetCenter()))
		{
			Problems.Add(MakeShared<FJsonValueObject>(Finding(TEXT("zone"), Scene.Zones.Num() ? TEXT("No water zone holds it, so it is not rendered.") : TEXT("The level has no water zone, so no water is rendered."))));
		}
		if (Body.Component && !McpReflect::Object(Body.Component, Body.Component->GetClass(), TEXT("WaterMaterial")))
		{
			Problems.Add(MakeShared<FJsonValueObject>(Finding(TEXT("material"), TEXT("It has no water material, so its surface draws nothing."))));
		}
		const TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetStringField(TEXT("actor"), McpActorRef(Body.Actor));
		Entry->SetStringField(TEXT("kind"), McpWater::KindName(Body.Kind));
		Entry->SetNumberField(TEXT("splinePoints"), Body.Spline ? Body.Spline->GetNumberOfSplinePoints() : 0);
		Entry->SetNumberField(TEXT("lengthM"), Body.Spline ? McpRoundTo(Body.Spline->GetSplineLength() / 100.0, 10.0) : 0.0);
		Entry->SetBoolField(TEXT("ok"), Problems.Num() == 0);
		Entry->SetArrayField(TEXT("problems"), Problems);
		for (const TSharedPtr<FJsonValue>& Problem : Problems)
		{
			++Kinds.FindOrAdd(Problem->AsObject()->GetStringField(TEXT("check")));
		}
		Out.Problems += Problems.Num();
		Out.Bodies.Add(MakeShared<FJsonValueObject>(Entry));
	}
	for (const TPair<FString, int32>& Kind : Kinds)
	{
		Out.Summary.Add(FString::Printf(TEXT("%d %s"), Kind.Value, *Kind.Key));
	}
}
} // namespace McpWaterVerify
