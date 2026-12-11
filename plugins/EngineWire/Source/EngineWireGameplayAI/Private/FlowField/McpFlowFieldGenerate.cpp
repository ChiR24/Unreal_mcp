// Copyright (c) 2025 EngineWire Contributors
//
// manage_ai generate_flow_field: solves a flow field to the goals over the navmesh (McpFlowFieldNav, cutting every step
// the mesh does not join), stores it in a field actor whose Blueprint carries the FlowField behaviour, gives each unit
// Blueprint named the FollowFlowField behaviour, and proves the result with verify_flow_field.

#include "FlowField/McpFlowFieldStore.h"

#include "Common/McpActorStore.h"

#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Safety/McpSafeOperations.h"
#include "Engine/Blueprint.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpOwnTransaction.h"
#include "GameFramework/Pawn.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpFlowFieldActions
{
namespace
{
TSharedPtr<FJsonValue> Number(double Value) { return MakeShared<FJsonValueNumber>(Value); }
} // namespace

bool HandleGenerateFlowField(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	using namespace McpFlowFieldNav;
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	if (!World || McpHandlerUtils::IsPlaySessionRunning())
	{
		Bridge.SendAutomationError(Socket, RequestId, World ? TEXT("Stop Play In Editor first: the level cannot change while it plays.") : TEXT("No editor level is open."), World ? TEXT("PIE_ACTIVE") : TEXT("NO_WORLD"));
		return true;
	}
	const auto Refuse = [&](const FString& Code, const FString& Message)
	{
		Bridge.SendAutomationError(Socket, RequestId, Message, Code);
		return true;
	};
	const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
	if (!Payload->TryGetArrayField(TEXT("goals"), Entries) || !Entries->Num())
	{
		return Refuse(TEXT("INVALID_ARGUMENT"), TEXT("goals is required: the actors (labels or names) or [x, y, z] points units should arrive at."));
	}
	// Every unit must be a Pawn Blueprint before anything changes.
	TArray<UBlueprint*> Units;
	const TArray<TSharedPtr<FJsonValue>>* UnitPaths = nullptr;
	if (Payload->TryGetArrayField(TEXT("units"), UnitPaths))
	{
		for (const TSharedPtr<FJsonValue>& Path : *UnitPaths)
		{
			UBlueprint* Unit = LoadObject<UBlueprint>(nullptr, *Path->AsString());
			if (!Unit || !Unit->ParentClass || !Unit->ParentClass->IsChildOf(APawn::StaticClass()))
			{
				return Refuse(TEXT("NOT_A_PAWN"), FString::Printf(TEXT("units names %s, which is no Pawn Blueprint: only a pawn takes movement input."), *Path->AsString()));
			}
			if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Unit))
			{
				return Refuse(TEXT("PATH_NOT_PERMITTED"), FString::Printf(TEXT("%s is outside this caller's paths. Nothing was changed."), *Path->AsString()));
			}
			Units.Add(Unit);
		}
	}
	if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(World->GetCurrentLevel()))
	{
		return Refuse(TEXT("PATH_NOT_PERMITTED"), TEXT("The current level is outside this caller's paths. Nothing was changed."));
	}
	const double Radius = AgentRadius(World);
	const double CellCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("cellCm"), Radius > 0.0 ? FMath::Clamp(Radius, 25.0, 200.0) : 50.0), 10.0, 1000.0);
	const int32 MaxCells = FMath::Clamp(GetJsonIntField(Payload, TEXT("maxCells"), 250000), 100, 4000000);
	FBox Bounds;
	FNavGrid Nav;
	FReadError Error;
	TArray<int32> GoalCells;
	TArray<FString> GoalNames;
	if (!Area(World, GetJsonStringField(Payload, TEXT("area")), Bounds, Error) ||
		!Read(World, Bounds, CellCm, MaxCells, GetJsonStringField(Payload, TEXT("filterClass")), Nav, Error) ||
		!Goals(World, Nav, *Entries, GoalCells, GoalNames, Error))
	{
		return Refuse(Error.Code, Error.Message);
	}
	TArray<int32> Unwalkable;
	int32 Rounds = 0;
	const McpFlowField::FFlow Field = SolveWalkable(Nav, GoalCells, Unwalkable, Rounds);
	TArray<FVector> GoalPoints;
	for (const int32 Cell : GoalCells)
	{
		GoalPoints.Add(Nav.At(Cell));
	}

	const FString BlueprintPath = GetJsonStringField(Payload, TEXT("blueprintPath"), TEXT("/Game/AI/BP_FlowField"));
	FString Why;
	UBlueprint* FieldBlueprint = McpActorStore::ActorBlueprint(BlueprintPath, TEXT("a flow field"), Why);
	if (!FieldBlueprint)
	{
		return Refuse(TEXT("INVALID_ARGUMENT"), Why);
	}
	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	const TSharedPtr<FJsonObject> FieldReport = MakeShared<FJsonObject>();
	if (!McpBlueprintBehaviour::AuthorRecipeFile(Bridge, RequestId, Socket, FieldBlueprint, TEXT("AI"), TEXT("FlowField"), {}, FieldReport))
	{
		return true;
	}
	// The field actor and its data are one undo step from here, taken back when a later step is refused.
	FMcpOwnTransaction Transaction(FText::FromString(TEXT("Generate Flow Field")));
	UClass* FieldClass = FieldBlueprint->GeneratedClass;
	const FString Label = GetJsonStringField(Payload, TEXT("name"), TEXT("FlowField"));
	AActor* FieldActor = FieldClass ? McpActorStore::Place(World, FieldClass, McpFlowFieldStore::FieldTag, Label) : nullptr;
	if (!FieldActor)
	{
		Transaction.Undo();
		return Refuse(TEXT("SPAWN_FAILED"), FString::Printf(TEXT("Could not place a %s in the level."), *FieldBlueprint->GetName()));
	}
	McpFlowFieldStore::Write(FieldActor, Nav, Field, GoalPoints, GetJsonStringField(Payload, TEXT("filterClass")));

	const FString ClassPath = FieldClass->GetPathName();
	const double StopCm = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("stopCm"), 1.5 * CellCm));
	TArray<TSharedPtr<FJsonValue>> UnitRows;
	for (UBlueprint* Unit : Units)
	{
		const TMap<FString, TSharedPtr<FJsonValue>> Values = {
			{TEXT("FieldType"), MakeShared<FJsonValueString>(TEXT("Object:") + ClassPath)},
			{TEXT("FieldClass"), MakeShared<FJsonValueString>(ClassPath)},
			{TEXT("StopCm"), Number(StopCm)},
		};
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		if (!McpBlueprintBehaviour::AuthorRecipeFile(Bridge, RequestId, Socket, Unit, TEXT("AI"), TEXT("FollowFlowField"), Values, Row))
		{
			return Transaction.Undo(), true; // the recipe answered, and put the unit Blueprint back itself
		}
		Row->SetStringField(TEXT("unit"), Unit->GetPathName());
		UnitRows.Add(MakeShared<FJsonValueObject>(Row));
	}
	Result->SetStringField(TEXT("field"), FieldActor->GetActorLabel());
	Result->SetStringField(TEXT("blueprint"), FieldBlueprint->GetPathName());
	Result->SetBoolField(TEXT("compiled"), FieldReport->HasField(TEXT("compiled")) && FieldReport->GetBoolField(TEXT("compiled")));
	Result->SetNumberField(TEXT("cells"), Nav.Grid.Num());
	Result->SetNumberField(TEXT("open"), Field.Open);
	Result->SetNumberField(TEXT("reached"), Field.Reached);
	Result->SetNumberField(TEXT("ledgeRounds"), Rounds);
	Result->SetNumberField(TEXT("cellCm"), CellCm);

	FJudged Judged;
	const TSharedPtr<FJsonObject> Check = MakeShared<FJsonObject>();
	Check->SetStringField(TEXT("field"), FieldActor->GetActorLabel());
	Check->SetNumberField(TEXT("maxCells"), FMath::Max(MaxCells, Nav.Grid.Num()));
	if (Payload->HasField(TEXT("filterClass")))
	{
		Check->SetStringField(TEXT("filterClass"), GetJsonStringField(Payload, TEXT("filterClass")));
	}
	if (!Judge(World, Check, Judged))
	{
		Transaction.Undo();
		return Refuse(Judged.ErrorCode, FString::Printf(TEXT("verify_flow_field could not judge the field, so it was taken back and nothing was saved: %s"), *Judged.Message));
	}
	Transaction.Keep();
	// Saved only once every unit took the recipe and the field was judged: an undo takes back memory, never a saved file,
	// so a refusal at any step leaves nothing written on disk.
	for (int32 At = 0; At < Units.Num(); ++At)
	{
		UnitRows[At]->AsObject()->SetBoolField(TEXT("saved"), McpSafeAssetSave(Units[At]));
	}
	Result->SetBoolField(TEXT("saved"), McpSafeAssetSave(FieldBlueprint));
	Result->SetArrayField(TEXT("units"), UnitRows);
	Result->SetStringField(TEXT("verdict"), Judged.Result->GetStringField(TEXT("verdict")));
	Result->SetObjectField(TEXT("verify"), Judged.Result);
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s: a %d x %d field of %.0f cm to %d goal(s) for %d unit Blueprint(s); verify_flow_field: %s"),
		*FieldActor->GetActorLabel(), Nav.Grid.Width, Nav.Grid.Height, CellCm, GoalCells.Num(), Units.Num(), *Judged.Message), Result);
	return true;
}
} // namespace McpFlowFieldActions
