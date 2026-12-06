// Copyright (c) 2025 EngineWire Contributors

#include "Water/McpWaterScene.h"

#include "Components/PrimitiveComponent.h"
#include "Components/SplineComponent.h"
#include "EngineUtils.h"
#include "Foundation/Reflection/McpReflectRead.h"
#include "GameFramework/Actor.h"
#include "Math/InterpCurve.h"
#include "PhysicsEngine/BodyInstance.h"

namespace McpWater
{
namespace
{
UObject* ComponentOf(AActor* Actor, UClass* Class)
{
	if (!Class)
	{
		return nullptr;
	}
	TInlineComponentArray<UActorComponent*> Components(Actor);
	for (UActorComponent* Component : Components)
	{
		if (Component && Component->IsA(Class))
		{
			return Component;
		}
	}
	return nullptr;
}

EKind KindOf(const UClass* Class)
{
	const auto Is = [Class](const TCHAR* Path)
	{
		const UClass* Base = McpReflect::FindClass(Path);
		return Base && Class->IsChildOf(Base);
	};
	return Is(TEXT("/Script/Water.WaterBodyRiver")) ? EKind::River
		: Is(TEXT("/Script/Water.WaterBodyLake")) ? EKind::Lake
		: Is(TEXT("/Script/Water.WaterBodyOcean")) ? EKind::Ocean : EKind::Custom;
}

void ReadFloater(AActor* Actor, UObject* Buoyancy, FFloater& Out)
{
	Out.Actor = Actor;
	Out.Buoyancy = Buoyancy;
	Out.Body = Cast<UPrimitiveComponent>(Actor->GetRootComponent());
	const UScriptStruct* DataType = nullptr;
	const void* Data = McpReflect::Struct(Buoyancy, Buoyancy->GetClass(), TEXT("BuoyancyData"), DataType);
	Out.Coefficient = McpReflect::Number(Data, DataType, TEXT("BuoyancyCoefficient"), 0.0);
	Out.MaxForce = McpReflect::Number(Data, DataType, TEXT("MaxBuoyantForce"), TNumericLimits<float>::Max());
	if (!Out.Body)
	{
		return;
	}
	Out.bSimulates = Out.Body->BodyInstance.bSimulatePhysics;
	Out.MassKg = Out.Body->CalculateMass();
	// The centre of mass of uniform density: the collision bounds' centre, moved by the body's nudge.
	const FTransform& ToWorld = Out.Body->GetComponentTransform();
	const FVector LocalCentre = ToWorld.InverseTransformPosition(Out.Body->Bounds.Origin) + Out.Body->BodyInstance.COMNudge;
	Out.CentreOfMass = ToWorld.TransformPosition(LocalCentre);
	FScriptArrayHelper* Pontoons = nullptr;
	FProperty* Inner = nullptr;
	TOptional<FScriptArrayHelper> Storage;
	if (!McpReflect::Array(Data, DataType, TEXT("Pontoons"), Pontoons, Inner, Storage))
	{
		return;
	}
	const FStructProperty* PontoonType = CastField<FStructProperty>(Inner);
	if (!PontoonType)
	{
		return;
	}
	for (int32 Index = 0; Index < Pontoons->Num(); ++Index)
	{
		const uint8* Pontoon = Pontoons->GetRawPtr(Index);
		FName Socket = NAME_None;
		if (const FNameProperty* SocketField = CastField<FNameProperty>(McpReflect::Field(PontoonType->Struct, TEXT("CenterSocket"))))
		{
			Socket = *SocketField->ContainerPtrToValuePtr<FName>(Pontoon);
		}
		const FVector* Relative = McpReflect::Typed<FVector>(Pontoon, PontoonType->Struct, TEXT("RelativeLocation"));
		const FVector World = Socket != NAME_None && Out.Body->DoesSocketExist(Socket) ? Out.Body->GetSocketLocation(Socket)
			: ToWorld.TransformPosition(Relative ? *Relative : FVector::ZeroVector);
		McpBuoyancy::FPontoon Entry;
		Entry.Radius = McpReflect::Number(Pontoon, PontoonType->Struct, TEXT("Radius"), 0.0);
		// In the body's frame about the centre of mass, with Z kept up so the water line is level.
		const FVector Offset = ToWorld.InverseTransformVector(World - Out.CentreOfMass);
		Entry.Local = FVector(Offset.X, Offset.Y, World.Z - Out.CentreOfMass.Z);
		Out.Pontoons.Add(Entry);
		Out.PontoonWorld.Add(World);
	}
}
} // namespace

const TCHAR* KindName(EKind Kind)
{
	switch (Kind)
	{
	case EKind::River: return TEXT("river");
	case EKind::Lake: return TEXT("lake");
	case EKind::Ocean: return TEXT("ocean");
	default: return TEXT("custom");
	}
}

bool Read(UWorld* World, FScene& Out)
{
	UClass* BodyClass = McpReflect::FindClass(TEXT("/Script/Water.WaterBody"));
	if (!World || !BodyClass)
	{
		return false;
	}
	UClass* ComponentClass = McpReflect::FindClass(TEXT("/Script/Water.WaterBodyComponent"));
	UClass* ZoneClass = McpReflect::FindClass(TEXT("/Script/Water.WaterZone"));
	UClass* BuoyancyClass = McpReflect::FindClass(TEXT("/Script/Water.BuoyancyComponent"));
	Out.bHasZoneClass = ZoneClass != nullptr;
	Out.GravityCm = -World->GetGravityZ();
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		AActor* Actor = *It;
		if (!IsValid(Actor))
		{
			continue;
		}
		if (Actor->IsA(BodyClass))
		{
			FBody Body;
			Body.Actor = Actor;
			Body.Kind = KindOf(Actor->GetClass());
			Body.Spline = Actor->FindComponentByClass<USplineComponent>();
			Body.Component = ComponentOf(Actor, ComponentClass);
			Body.Metadata = McpReflect::Object(Body.Component, Body.Component ? Body.Component->GetClass() : nullptr, TEXT("WaterSplineMetadata"));
			Body.Metadata = Body.Metadata ? Body.Metadata : McpReflect::Object(Actor, Actor->GetClass(), TEXT("WaterSplineMetadata"));
			Out.Bodies.Add(Body);
		}
		else if (ZoneClass && Actor->IsA(ZoneClass))
		{
			Out.Zones.Add(Actor);
		}
		if (UObject* Buoyancy = ComponentOf(Actor, BuoyancyClass))
		{
			ReadFloater(Actor, Buoyancy, Out.Floaters.AddDefaulted_GetRef());
		}
	}
	return true;
}

double MetadataAt(const FBody& Body, FName Curve, float InputKey, double Default)
{
	const FInterpCurveFloat* Values = Body.Metadata ? McpReflect::Typed<FInterpCurveFloat>(Body.Metadata, Body.Metadata->GetClass(), Curve) : nullptr;
	return Values && Values->Points.Num() ? Values->Eval(InputKey, static_cast<float>(Default)) : Default;
}

double SurfaceZ(const FBody& Body, const FVector& Location)
{
	return Body.Spline ? Body.Spline->FindLocationClosestToWorldLocation(Location, ESplineCoordinateSpace::World).Z : Body.Actor->GetActorLocation().Z;
}

TArray<FVector> Sample(const USplineComponent* Spline, double StepCm, bool bClosed)
{
	TArray<FVector> Out;
	if (!Spline)
	{
		return Out;
	}
	const double Length = Spline->GetSplineLength();
	const int32 Steps = FMath::Clamp(FMath::CeilToInt(Length / FMath::Max(1.0, StepCm)), 1, 4096);
	for (int32 Step = 0; Step <= Steps - (bClosed ? 1 : 0); ++Step)
	{
		Out.Add(Spline->GetLocationAtDistanceAlongSpline(Length * Step / Steps, ESplineCoordinateSpace::World));
	}
	return Out;
}

bool Covers(const FBody& Body, const FVector& Location)
{
	if (!Body.Spline || Body.Kind == EKind::Ocean)
	{
		return Body.Kind == EKind::Ocean;
	}
	if (Body.Kind == EKind::River)
	{
		const float Key = Body.Spline->FindInputKeyClosestToWorldLocation(Location);
		const FVector Closest = Body.Spline->GetLocationAtSplineInputKey(Key, ESplineCoordinateSpace::World);
		const double HalfWidth = 0.5 * MetadataAt(Body, TEXT("RiverWidth"), Key, 1024.0);
		return FVector::Dist2D(Closest, Location) <= HalfWidth;
	}
	// Even-odd rule over the shore sampled every 100 cm.
	const TArray<FVector> Shore = Sample(Body.Spline, 100.0, true);
	bool bInside = false;
	for (int32 I = 0, J = Shore.Num() - 1; I < Shore.Num(); J = I++)
	{
		if ((Shore[I].Y > Location.Y) != (Shore[J].Y > Location.Y) &&
			Location.X < (Shore[J].X - Shore[I].X) * (Location.Y - Shore[I].Y) / (Shore[J].Y - Shore[I].Y) + Shore[I].X)
		{
			bInside = !bInside;
		}
	}
	return bInside;
}

AActor* ZoneAt(const FScene& Scene, const FVector& Location)
{
	for (AActor* Zone : Scene.Zones)
	{
		const FVector2D* Extent = McpReflect::Typed<FVector2D>(Zone, Zone->GetClass(), TEXT("ZoneExtent"));
		const FVector Local = Zone->GetActorTransform().InverseTransformPositionNoScale(Location);
		if (Extent && FMath::Abs(Local.X) <= 0.5 * Extent->X && FMath::Abs(Local.Y) <= 0.5 * Extent->Y)
		{
			return Zone;
		}
	}
	return nullptr;
}

const FBody* Under(const FScene& Scene, const FVector& Location)
{
	const FBody* Best = nullptr;
	double BestZ = TNumericLimits<double>::Lowest();
	for (const FBody& Body : Scene.Bodies)
	{
		const double Z = Covers(Body, Location) ? SurfaceZ(Body, Location) : TNumericLimits<double>::Lowest();
		if (Z > BestZ)
		{
			Best = &Body;
			BestZ = Z;
		}
	}
	return Best;
}
} // namespace McpWater
