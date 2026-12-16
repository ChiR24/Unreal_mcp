// Copyright (c) 2025 EngineWire Contributors
//
// manage_ai plan_racing_line: the minimum-curvature line round a closed track with its speed profile (McpRacingLine),
// put in the game as a line actor (McpRacingStore) whose RacingTargetAt gives a driver the point to steer for and the
// speed to hold; each driver Blueprint named gets a behaviour that drives it: a Chaos wheeled vehicle through its
// steering, throttle and brake inputs (DriveRacingLine), a Character by its walk speed and movement input
// (FollowRacingLine). The result is proven with verify_racing_line.

#include "RacingLine/McpRacingTrack.h"

#include "Common/McpActorStore.h"
#include "RacingLine/McpRacingPlanUndo.h"

#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/Blueprint.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Safety/McpSafeOperations.h"
#include "Safety/McpSafeOperationsAssetClassification.h"
#include "ScopedTransaction.h"
#include "GameFramework/Character.h"
#include "Interfaces/IPluginManager.h"
#include "UObject/UnrealType.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpRacingActions
{
namespace
{
// Which behaviour drives a Blueprint: DriveRacingLine for a Chaos wheeled vehicle, FollowRacingLine for a Character.
const TCHAR* DriverRecipe(const UBlueprint* Unit)
{
	const UClass* Parent = Unit ? Unit->ParentClass : nullptr;
	for (const UClass* Class = Parent; Class; Class = Class->GetSuperClass())
	{
		if (Class->GetPathName() == TEXT("/Script/ChaosVehicles.WheeledVehiclePawn"))
		{
			return TEXT("DriveRacingLine");
		}
	}
	return Parent && Parent->IsChildOf(ACharacter::StaticClass()) ? TEXT("FollowRacingLine") : nullptr;
}

// What a DriveRacingLine driver takes from the measured car (plan_racing_line's car): the curvature one unit of steering
// input gives at every 250 cm/s of speed (1/cm), and the rear axle it steers from. With no map measured, the small-angle
// bicycle model's tan(max steer) / wheelbase, 40 degrees and 270 cm when those are not given either.
TArray<double> SteerGains(const TSharedPtr<FJsonObject>& Payload, double& OutRearAxle)
{
	const TSharedPtr<FJsonObject>* Measured = nullptr;
	const TSharedPtr<FJsonObject> Car = Payload->TryGetObjectField(TEXT("car"), Measured) && Measured ? *Measured : MakeShared<FJsonObject>();
	OutRearAxle = GetJsonNumberField(Car, TEXT("rearAxleCm"), 0.0);
	TArray<FVector2D> Table;
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	if (Car->TryGetArrayField(TEXT("steer"), Rows))
	{
		for (const TSharedPtr<FJsonValue>& Row : *Rows)
		{
			const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
			if (Row->TryGetArray(Pair) && Pair->Num() == 2 && (*Pair)[1]->AsNumber() > 0.0)
			{
				Table.Emplace((*Pair)[0]->AsNumber() / 0.036, (*Pair)[1]->AsNumber() / 100.0);
			}
		}
	}
	if (Table.Num() == 0)
	{
		const double Wheelbase = FMath::Max(10.0, GetJsonNumberField(Car, TEXT("wheelbaseCm"), 270.0));
		return {FMath::Tan(FMath::DegreesToRadians(GetJsonNumberField(Payload, TEXT("maxSteerDegrees"), 40.0))) / Wheelbase};
	}
	Table.Sort([](const FVector2D& A, const FVector2D& B) { return A.X < B.X; });
	TArray<double> Out;
	// Bins up to 1000 km/h at most: past the last row the table holds its last gain anyway.
	for (int32 I = 0; I <= FMath::CeilToInt(FMath::Min(Table.Last().X, 1000.0 / 0.036) / 250.0) + 1; ++I)
	{
		Out.Add(McpRacingLine::Lookup(Table, I * 250.0, Table[0].Y));
	}
	return Out;
}

// Sets the class default of each tuning value, and every placed driver that still held the old default.
void Tune(UBlueprint* Driver, UWorld* World, const TArray<double>& Gains, double RearAxle, FPlanUndo& Undo)
{
	UClass* Class = Driver->GeneratedClass;
	UObject* Defaults = Class ? Class->GetDefaultObject() : nullptr;
	const FNumericProperty* Axle = Class ? FindFProperty<FNumericProperty>(Class, TEXT("RacingRearAxle")) : nullptr;
	if (!Defaults)
	{
		return;
	}
	const double OldAxle = Axle ? Axle->GetFloatingPointPropertyValue(Axle->ContainerPtrToValuePtr<void>(Defaults)) : 0.0;
	// Each driver undoes its own car's steering shaping, read from its own vehicle movement component: a placed car can
	// carry a steering curve of its own, not its Blueprint's.
	const FObjectProperty* MovementField = FindFProperty<FObjectProperty>(Class, TEXT("VehicleMovementComponent"));
	TArray<UObject*> Targets = {Defaults};
	for (TActorIterator<AActor> It(World, Class); It; ++It)
	{
		Targets.Add(*It);
	}
	for (UObject* Each : Targets)
	{
		Undo.Keep(Each);
		Each->Modify();
		McpRacingStore::WriteFloats(Each, TEXT("RacingSteerGains"), Gains);
		McpRacingStore::WriteFloats(Each, TEXT("RacingSteerInverse"),
			McpRacingSteer::Inverse(McpRacingSteer::Read(MovementField ? MovementField->GetObjectPropertyValue_InContainer(Each) : nullptr)));
		void* Value = Axle ? Axle->ContainerPtrToValuePtr<void>(Each) : nullptr;
		if (Value && (Each == Defaults || Axle->GetFloatingPointPropertyValue(Value) == OldAxle))
		{
			Axle->SetFloatingPointPropertyValue(Value, RearAxle);
		}
	}
}
} // namespace

bool HandlePlanRacingLine(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	const auto Refuse = [&](const FString& Code, const FString& Message)
	{
		Bridge.SendAutomationError(Socket, RequestId, Message, Code);
		return true;
	};
	if (!World || McpHandlerUtils::IsPlaySessionRunning())
	{
		return Refuse(World ? TEXT("PIE_ACTIVE") : TEXT("NO_WORLD"), World ? TEXT("Stop Play In Editor first: the level cannot change while it plays.") : TEXT("No editor level is open."));
	}
	if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(World->PersistentLevel))
	{
		return Refuse(TEXT("PATH_NOT_PERMITTED"), TEXT("The open level is outside this caller's paths, so no line can be placed in it."));
	}
	FString Code, Error;
	USplineComponent* Spline = McpRacingTrack::Centre(World, GetJsonStringField(Payload, TEXT("track")), Code, Error);
	if (!Spline)
	{
		return Refuse(Code, Error);
	}
	// Every driver must be one a behaviour can drive, and the caller's to change with its placed cars, before anything changes.
	TArray<TPair<UBlueprint*, const TCHAR*>> Drivers;
	const TArray<TSharedPtr<FJsonValue>>* DriverPaths = nullptr;
	if (Payload->TryGetArrayField(TEXT("drivers"), DriverPaths))
	{
		for (const TSharedPtr<FJsonValue>& Path : *DriverPaths)
		{
			UBlueprint* Unit = LoadObject<UBlueprint>(nullptr, *Path->AsString());
			const TCHAR* Recipe = DriverRecipe(Unit);
			if (!Recipe)
			{
				return Refuse(TEXT("NOT_A_DRIVER"), FString::Printf(TEXT("drivers names %s, which is neither a Chaos wheeled vehicle nor a Character Blueprint."), *Path->AsString()));
			}
			const TSharedPtr<IPlugin> Chaos = IPluginManager::Get().FindPlugin(TEXT("ChaosVehiclesPlugin"));
			if (FCString::Strcmp(Recipe, TEXT("DriveRacingLine")) == 0 && !(Chaos.IsValid() && Chaos->IsEnabled()))
			{
				return Refuse(TEXT("CHAOSVEHICLESPLUGIN_PLUGIN_NOT_ENABLED"), TEXT("Driving a wheeled vehicle needs the ChaosVehiclesPlugin plugin enabled."));
			}
			const FString Package = Unit->GetOutermost()->GetName();
			bool bPermitted = !McpSafeOperations::IsEngineContentPackage(Package) && McpCapabilityPrincipal::ActiveRequestPermitsPath(Package);
			for (TActorIterator<AActor> It(World, Unit->GeneratedClass ? Unit->GeneratedClass.Get() : AActor::StaticClass()); bPermitted && Unit->GeneratedClass && It; ++It)
			{
				bPermitted = McpCapabilityPrincipal::ActiveRequestPermitsObject(*It);
			}
			if (!bPermitted)
			{
				return Refuse(TEXT("PATH_NOT_PERMITTED"), FString::Printf(TEXT("%s, or a car of it placed in the level, is engine content or outside this caller's paths."), *Package));
			}
			Drivers.Emplace(Unit, Recipe);
		}
	}
	const McpRacingTrack::FRead Track = McpRacingTrack::Read(World, Spline, McpRacingTrack::Options(Payload));
	McpRacingLine::FLine Line = McpRacingLine::Solve(Track.Track);
	McpRacingLine::Profile(Line, McpRacingTrack::Car(Payload));

	// From here every step is put back if a later one fails: the Blueprints through their snapshots, the line actor as
	// the one undo step it is placed in.
	FPlanUndo Undo;
	const FString LinePath = GetJsonStringField(Payload, TEXT("blueprintPath"), TEXT("/Game/AI/BP_RacingLine"));
	UBlueprint* Had = McpActorStore::FindBlueprint(LinePath);
	Undo.Snapshot(Had);
	UBlueprint* LineBlueprint = McpRacingStore::LineBlueprint(LinePath, Error);
	if (!LineBlueprint)
	{
		Undo.PutBack();
		return Refuse(TEXT("INVALID_ARGUMENT"), Error);
	}
	Undo.NewLine = Had ? nullptr : LineBlueprint;
	const auto Failed = [&](const FString& Why, const FString& FailCode)
	{
		Undo.PutBack();
		return FailCode.IsEmpty() ? true : Refuse(FailCode, Why + TEXT(" Everything this call changed was put back."));
	};
	const TSharedPtr<FJsonObject> LineReport = MakeShared<FJsonObject>();
	if (!McpBlueprintBehaviour::AuthorRecipeFile(Bridge, RequestId, Socket, LineBlueprint, TEXT("AI"), TEXT("RacingLine"), {}, LineReport))
	{
		return Failed(FString(), FString()); // AuthorRecipeFile answered
	}
	const FString ClassPath = LineBlueprint->GeneratedClass ? LineBlueprint->GeneratedClass->GetPathName() : FString();
	TArray<TSharedPtr<FJsonValue>> Rows, Assets;
	Assets.Add(MakeShared<FJsonValueString>(LineBlueprint->GetPathName()));
	for (const TPair<UBlueprint*, const TCHAR*>& Driver : Drivers)
	{
		const TMap<FString, TSharedPtr<FJsonValue>> Values = {
			{TEXT("LineType"), MakeShared<FJsonValueString>(TEXT("Object:") + ClassPath)},
			{TEXT("LineClass"), MakeShared<FJsonValueString>(ClassPath)},
		};
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Undo.Snapshot(Driver.Key);
		if (!McpBlueprintBehaviour::AuthorRecipeFile(Bridge, RequestId, Socket, Driver.Key, TEXT("AI"), Driver.Value, Values, Row))
		{
			return Failed(FString(), FString()); // AuthorRecipeFile answered; the drivers before it are put back too
		}
		if (FCString::Strcmp(Driver.Value, TEXT("DriveRacingLine")) == 0)
		{
			double RearAxle = 0.0;
			const TArray<double> Gains = SteerGains(Payload, RearAxle);
			Tune(Driver.Key, World, Gains, RearAxle, Undo);
			Row->SetNumberField(TEXT("rearAxleCm"), RearAxle);
			Row->SetNumberField(TEXT("steerGainBins"), Gains.Num());
		}
		Row->SetStringField(TEXT("driver"), Driver.Key->GetPathName());
		Row->SetStringField(TEXT("behaviour"), Driver.Value);
		Row->SetBoolField(TEXT("saved"), McpSafeAssetSave(Driver.Key));
		Rows.Add(MakeShared<FJsonValueObject>(Row));
		Assets.Add(MakeShared<FJsonValueString>(Driver.Key->GetPathName()));
	}

	const FText Title = NSLOCTEXT("McpRacing", "PlanRacingLine", "Plan Racing Line");
	const bool bOutermost = GEditor->Trans && !GEditor->IsTransactionActive();
	AActor* LineActor = nullptr;
	{
		FScopedTransaction Transaction(Title);
		LineActor = LineBlueprint->GeneratedClass ? McpActorStore::Place(World, LineBlueprint->GeneratedClass, McpRacingStore::LineTag, TEXT("RacingLine_") + Track.Name) : nullptr;
		if (LineActor)
		{
			LineActor->Modify();
			McpRacingStore::Write(LineActor, Track, Line);
		}
	}
	const auto UndoPlace = [&]()
	{
		const int32 Last = bOutermost ? GEditor->Trans->GetQueueLength() - 1 : INDEX_NONE;
		const FTransaction* Top = Last >= 0 ? GEditor->Trans->GetTransaction(Last) : nullptr;
		if (Top && GEditor->Trans->GetUndoCount() == 0 && Top->GetTitle().EqualTo(Title))
		{
			GEditor->UndoTransaction(false);
		}
	};
	if (!LineActor)
	{
		UndoPlace();
		return Failed(FString::Printf(TEXT("Could not place a %s in the level."), *LineBlueprint->GetName()), TEXT("SPAWN_FAILED"));
	}
	const FString Label = LineActor->GetActorLabel();
	const TSharedPtr<FJsonObject> Check = MakeShared<FJsonObject>(*Payload);
	Check->SetStringField(TEXT("line"), Label);
	FJudged Judged;
	if (!Judge(World, Check, Judged))
	{
		UndoPlace();
		return Failed(FString::Printf(TEXT("verify_racing_line could not judge the line: %s."), *Judged.Message), Judged.ErrorCode);
	}
	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("line"), Label);
	Result->SetStringField(TEXT("blueprint"), LineBlueprint->GetPathName());
	Result->SetBoolField(TEXT("compiled"), LineReport->HasField(TEXT("compiled")) && LineReport->GetBoolField(TEXT("compiled")));
	Result->SetBoolField(TEXT("saved"), McpSafeAssetSave(LineBlueprint));
	Result->SetArrayField(TEXT("drivers"), Rows);
	Result->SetArrayField(TEXT("changedAssets"), Assets);
	TArray<TSharedPtr<FJsonValue>> Affected;
	Affected.Add(MakeShared<FJsonValueString>(Label));
	Result->SetArrayField(TEXT("affectedActors"), Affected);
	Result->SetNumberField(TEXT("points"), Line.Points.Num());
	Result->SetNumberField(TEXT("lapSeconds"), FMath::RoundToDouble(Line.LapSeconds * 1000.0) / 1000.0);
	Result->SetStringField(TEXT("verdict"), Judged.Result->GetStringField(TEXT("verdict")));
	Result->SetObjectField(TEXT("verify"), Judged.Result);
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s: %d points, a %.2f s lap, for %d driver Blueprint(s) (placing the line is one undo step); verify_racing_line: %s"),
		*Label, Line.Points.Num(), Line.LapSeconds, Drivers.Num(), *Judged.Message), Result);
	return true;
}
} // namespace McpRacingActions
