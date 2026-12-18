// Copyright (c) 2025 EngineWire Contributors
//
// manage_ai measure_racing_car: finds the car in Play, builds the test pad, runs the programme (McpRacingMeasureRun.cpp)
// from the core ticker, and puts everything back.

#include "RacingLine/McpRacingMeasure.h"
#include "RacingLine/McpRacingTrack.h"

#include "Components/PrimitiveComponent.h"
#include "Components/SkinnedMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Pawn.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "UObject/UnrealType.h"

namespace McpRacingMeasure
{
namespace
{
bool IsChaosMovement(const UClass* Class)
{
	for (; Class; Class = Class->GetSuperClass())
	{
		if (Class->GetPathName() == TEXT("/Script/ChaosVehicles.ChaosVehicleMovementComponent"))
		{
			return true;
		}
	}
	return false;
}

// Each wheel's actor-local X (its bone on the mesh, now) and whether its wheel class steers.
void ReadWheels(FRun& Run, APawn* Pawn, UObject* Movement)
{
	const FArrayProperty* Setups = FindFProperty<FArrayProperty>(Movement->GetClass(), TEXT("WheelSetups"));
	const FStructProperty* Inner = Setups ? CastField<FStructProperty>(Setups->Inner) : nullptr;
	const USkinnedMeshComponent* Mesh = Cast<USkinnedMeshComponent>(Pawn->GetRootComponent());
	if (!Inner || !Mesh)
	{
		return;
	}
	const FClassProperty* ClassField = FindFProperty<FClassProperty>(Inner->Struct, TEXT("WheelClass"));
	const FNameProperty* BoneField = FindFProperty<FNameProperty>(Inner->Struct, TEXT("BoneName"));
	FScriptArrayHelper Helper(Setups, Setups->ContainerPtrToValuePtr<void>(Movement));
	for (int32 I = 0; ClassField && BoneField && I < Helper.Num(); ++I)
	{
		const UClass* WheelClass = Cast<UClass>(ClassField->GetObjectPropertyValue_InContainer(Helper.GetRawPtr(I)));
		const FName Bone = BoneField->GetPropertyValue_InContainer(Helper.GetRawPtr(I));
		const FBoolProperty* Steers = WheelClass ? FindFProperty<FBoolProperty>(WheelClass, TEXT("bAffectedBySteering")) : nullptr;
		if (Steers && Mesh->GetBoneIndex(Bone) != INDEX_NONE)
		{
			Run.WheelX.Add(Pawn->GetActorTransform().InverseTransformPosition(Mesh->GetBoneLocation(Bone)).X);
			Run.WheelSteers.Add(Steers->GetPropertyValue_InContainer(WheelClass->GetDefaultObject()));
		}
	}
}
} // namespace

void Input(UObject* Movement, const TCHAR* Function, float Value)
{
	UFunction* Fn = Movement ? Movement->FindFunction(Function) : nullptr;
	if (!Fn)
	{
		return;
	}
	const int32 Size = FMath::Max<int32>(1, Fn->ParmsSize);
	uint8* Params = static_cast<uint8*>(FMemory_Alloca(Size));
	FMemory::Memzero(Params, Size);
	for (TFieldIterator<FProperty> It(Fn); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
	{
		if (const FFloatProperty* Float = CastField<FFloatProperty>(*It))
		{
			Float->SetPropertyValue_InContainer(Params, Value);
		}
		else if (const FBoolProperty* Bool = CastField<FBoolProperty>(*It))
		{
			Bool->SetPropertyValue_InContainer(Params, Value != 0.f);
		}
	}
	Movement->ProcessEvent(Fn, Params);
}

void FRun::Drive(float Throttle, float Brake, float Steering)
{
	Input(Movement.Get(), TEXT("SetThrottleInput"), Throttle);
	Input(Movement.Get(), TEXT("SetBrakeInput"), Brake);
	Input(Movement.Get(), TEXT("SetSteeringInput"), Steering);
	Input(Movement.Get(), TEXT("SetHandbrakeInput"), 0.f);
}

void FRun::Place(double Along, double Across)
{
	PlacedAt = PadTop + FVector(Along, Across, Lift);
	++Placings;
	Car->SetActorLocationAndRotation(PlacedAt, FRotator::ZeroRotator, false, nullptr, ETeleportType::ResetPhysics);
	Body->SetPhysicsLinearVelocity(FVector::ZeroVector);
	Body->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
	Input(Movement.Get(), TEXT("ResetVehicle"));
}

void FRun::Finish()
{
	Stage = EStage::Done;
	if (APawn* Pawn = Car.Get())
	{
		Drive(0.f, 0.f, 0.f);
		Pawn->SetActorTransform(Home, false, nullptr, ETeleportType::ResetPhysics);
		if (UPrimitiveComponent* Chassis = Body.Get())
		{
			Chassis->SetPhysicsLinearVelocity(FVector::ZeroVector);
			Chassis->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
		}
		Input(Movement.Get(), TEXT("ResetVehicle"));
		Pawn->SetActorTickEnabled(bTicked);
		if (NeedsController && Movement.IsValid())
		{
			NeedsController->SetPropertyValue_InContainer(Movement.Get(), bNeededController);
		}
	}
	if (AActor* Ground = Pad.Get())
	{
		Ground->Destroy();
	}
	UEngineWireSubsystem* Owner = Bridge.Get();
	if (!Owner)
	{
		return;
	}
	// The measurement ends on a later tick, after the dispatch: answered inside the request's brackets again (principal,
	// change watch, undo block, journal), which a reply sent straight from the ticker would skip. The run is held until then.
	Owner->RunLatentReply(RequestId, TEXT("manage_ai measure_racing_car"), [this, Keep = AsShared(), Owner]()
	{
		const TSharedPtr<FJsonObject> Car_ = Report();
		if (!Error.IsEmpty() || Car_->GetArrayField(TEXT("accel")).Num() == 0 || Grip <= 0.0)
		{
			Owner->SendAutomationError(Socket, RequestId, Error.IsEmpty() ? FString(TEXT("The car did not move under full throttle, or never turned: its inputs reach no engine (a Chaos vehicle needs a torque curve and driven wheels).")) : Error, TEXT("MEASURE_FAILED"));
			return;
		}
		const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
		Result->SetObjectField(TEXT("car"), Car_);
		const TSharedPtr<FJsonObject> Runs = MakeShared<FJsonObject>();
		Runs->SetStringField(TEXT("accelEnded"), AccelEnd);
		Runs->SetStringField(TEXT("coastEnded"), CoastEnd);
		Runs->SetStringField(TEXT("gripEnded"), GripEnd);
		Runs->SetStringField(TEXT("steerMapEnded"), MapEnd);
		Runs->SetStringField(TEXT("surface"), Surface);
		Runs->SetNumberField(TEXT("samples"), AccelRun.Num() + CoastRun.Num() + BrakeRun.Num() + Lateral.Num() + Gains.Num());
		Result->SetObjectField(TEXT("runs"), Runs);
		Owner->SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s measured: grip %.2f g, up to %.2f g of acceleration, %.2f g of braking, top speed %.0f km/h%s."),
			*Car->GetActorLabel(), Car_->GetNumberField(TEXT("gripG")), Car_->GetNumberField(TEXT("accelG")), Car_->GetNumberField(TEXT("brakeG")),
			Car_->GetNumberField(TEXT("topSpeedKmh")), bTopReached ? TEXT("") : TEXT(" (not reached on the pad)")), Result);
	});
}
} // namespace McpRacingMeasure

namespace McpRacingActions
{
namespace
{
// The tickers of the measurements started, so module shutdown can remove those still running.
TArray<FTSTicker::FDelegateHandle>& Running()
{
	static TArray<FTSTicker::FDelegateHandle> Handles;
	return Handles;
}
} // namespace

bool HandleMeasureRacingCar(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	using namespace McpRacingMeasure;
	const auto Refuse = [&](const FString& Code, const FString& Message)
	{
		Bridge.SendAutomationError(Socket, RequestId, Message, Code);
		return true;
	};
	UWorld* World = McpHandlerUtils::GetPlayWorld();
	if (!World)
	{
		return Refuse(TEXT("NOT_PLAYING"), TEXT("The car is measured by driving it: start Play In Editor (control_editor play) first."));
	}
	const FString Name = GetJsonStringField(Payload, TEXT("actorName"));
	APawn* Pawn = Cast<APawn>(Name.IsEmpty() ? nullptr : FindActorByNameInWorldForMcp(World, Name, false));
	UObject* Movement = nullptr;
	for (UActorComponent* Each : Pawn ? Pawn->GetComponents() : TSet<UActorComponent*>())
	{
		Movement = Each && IsChaosMovement(Each->GetClass()) ? Each : Movement;
	}
	UPrimitiveComponent* Body = Pawn ? Cast<UPrimitiveComponent>(Pawn->GetRootComponent()) : nullptr;
	if (!Movement || !Body || !Body->IsSimulatingPhysics())
	{
		return Refuse(Pawn ? TEXT("NOT_A_VEHICLE") : TEXT("ACTOR_NOT_FOUND"), Pawn ? FString::Printf(TEXT("%s is no Chaos vehicle with a simulating body."), *Name)
			: FString::Printf(TEXT("actorName '%s' is no pawn in the Play world."), *Name));
	}
	const TSharedRef<FRun> Run = MakeShared<FRun>();
	Run->Bridge = &Bridge;
	Run->Socket = Socket;
	Run->RequestId = RequestId;
	Run->World = World;
	Run->Car = Pawn;
	Run->Movement = Movement;
	Run->Body = Body;
	Run->Home = Pawn->GetActorTransform();
	Run->WallDeadline = FPlatformTime::Seconds() + FMath::Clamp(GetJsonNumberField(Payload, TEXT("timeoutSeconds"), 600.0), 60.0, 3600.0);
	ReadWheels(*Run, Pawn, Movement);
	Run->Shape = McpRacingSteer::Read(Movement);
	Run->Undo = McpRacingSteer::Inverse(Run->Shape, 200);
	// The ground under the car: its height (the car keeps its ride height on the pad) and its physical material.
	FCollisionQueryParams Query(SCENE_QUERY_STAT(McpRacingMeasure), false, Pawn);
	Query.bReturnPhysicalMaterial = true;
	FHitResult Hit;
	const FVector At = Pawn->GetActorLocation();
	UPhysicalMaterial* Material = nullptr;
	if (World->LineTraceSingleByChannel(Hit, At, At - FVector(0.0, 0.0, 10000.0), ECC_Visibility, Query))
	{
		Run->Lift = FMath::Clamp(At.Z - Hit.ImpactPoint.Z, 10.0, 500.0);
		Material = Hit.PhysMaterial.Get();
	}
	Run->Surface = Material ? Material->GetPathName() : TEXT("default");
	// A clear sky box for the pad, a kilometre or more above the level.
	bool bClear = false;
	for (int32 Up = 1; Up <= 5 && !bClear; ++Up)
	{
		Run->PadTop = FVector(At.X, At.Y, At.Z + 100000.0 * Up);
		bClear = !World->OverlapAnyTestByChannel(Run->PadTop + FVector(0.0, 0.0, 1000.0), FQuat::Identity, ECC_WorldStatic, FCollisionShape::MakeBox(FVector(Run->PadHalf, Run->PadHalf, 3000.0)));
	}
	if (!bClear)
	{
		return Refuse(TEXT("SPAWN_FAILED"), TEXT("No clear space for the 3 km test pad 1 to 5 km above the car: the level has geometry there in every slot."));
	}
	FActorSpawnParameters Spawn;
	Spawn.ObjectFlags |= RF_Transient;
	AStaticMeshActor* Pad = World->SpawnActor<AStaticMeshActor>(Run->PadTop - FVector(0.0, 0.0, 100.0), FRotator::ZeroRotator, Spawn);
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!Pad || !Cube)
	{
		return Refuse(TEXT("SPAWN_FAILED"), TEXT("Could not place the test pad (/Engine/BasicShapes/Cube) in the Play world."));
	}
	UStaticMeshComponent* Surface = Pad->GetStaticMeshComponent();
	Surface->SetMobility(EComponentMobility::Movable);
	Surface->SetStaticMesh(Cube);
	Surface->SetWorldScale3D(FVector(Run->PadHalf / 50.0, Run->PadHalf / 50.0, 2.0));
	Surface->SetCollisionProfileName(TEXT("BlockAll"));
	if (Material)
	{
		Surface->SetPhysMaterialOverride(Material);
	}
	Run->Pad = Pad;
	// The car's own driver (its Tick) is paused, and inputs are taken without a controller, while the programme drives.
	Run->bTicked = Pawn->IsActorTickEnabled();
	Pawn->SetActorTickEnabled(false);
	Run->NeedsController = FindFProperty<FBoolProperty>(Movement->GetClass(), TEXT("bRequiresControllerForInputs"));
	if (Run->NeedsController)
	{
		Run->bNeededController = Run->NeedsController->GetPropertyValue_InContainer(Movement);
		Run->NeedsController->SetPropertyValue_InContainer(Movement, false);
	}
	Run->Place(-(Run->PadHalf - 3000.0), 0.0);
	Run->Begin(EStage::Accel);
	Running().Add(FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Run](float) { return Run->Tick(); }), 0.f));
	return true;
}

void StopMeasurements()
{
	for (const FTSTicker::FDelegateHandle& Handle : Running())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(Handle); // one already finished is a no-op
	}
	Running().Reset();
}
} // namespace McpRacingActions
