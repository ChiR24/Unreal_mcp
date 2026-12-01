// Copyright (c) 2025 EngineWire Contributors
//
// build_environment populate_lanes: pedestrians or cars that drive the level's built lanes in the game. It makes the wander
// StateTree and the entity config (McpLaneAgentsAssets.cpp), has the engine build the config's template, and places a
// Mass Spawner that spawns them on the lanes at Begin Play from a ZoneGraph spawn point generator. Before any of that
// counts as ready it checks what would stop the agents: the lanes judged for the agent's size and turn (verify_lane_graph:
// a lane end leading nowhere strands them), and room on the lanes for as many as asked (past it the generator stacks
// them on the same points). verify_lane_agents then watches them in Play.

#include "Agents/McpLaneAgentsAssets.h"

#if MCP_HAS_ZONEGRAPH && MCP_HAS_MASS // the engine plugin this file reads is linked (EngineWireZoneGraph.Build.cs)

#include "EditorAssetLibrary.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Lanes/McpLanes.h"
#include "MassEntityConfigAsset.h"
#include "MassEntitySpawnDataGeneratorBase.h"
#include "MassSpawnerTypes.h"
#include "ScopedTransaction.h"
#include "StateTree.h"

namespace McpLaneAgents
{
namespace
{
const FName AgentsTag(TEXT("McpLaneAgents"));

template <typename T>
T* Field(UObject* Owner, const TCHAR* Name)
{
	const FArrayProperty* Property = CastField<FArrayProperty>(Owner->GetClass()->FindPropertyByName(Name));
	const FStructProperty* Item = Property ? CastField<FStructProperty>(Property->Inner) : nullptr;
	return Item && Item->Struct == T::ElementType::StaticStruct() ? Property->ContainerPtrToValuePtr<T>(Owner) : nullptr;
}

// The spawner's protected settings, by reflection (AMassSpawner is not exported from UE 5.7).
bool SetUpSpawner(AActor* Spawner, UMassEntityConfigAsset* Config, int32 Count, double MinGap, FString& Error)
{
	UClass* GeneratorClass = FindObject<UClass>(nullptr, TEXT("/Script/MassSpawner.MassEntityZoneGraphSpawnPointsGenerator"));
	const FIntProperty* CountField = CastField<FIntProperty>(Spawner->GetClass()->FindPropertyByName(TEXT("Count")));
	const FBoolProperty* Auto = CastField<FBoolProperty>(Spawner->GetClass()->FindPropertyByName(TEXT("bAutoSpawnOnBeginPlay")));
	TArray<FMassSpawnedEntityType>* Types = Field<TArray<FMassSpawnedEntityType>>(Spawner, TEXT("EntityTypes"));
	TArray<FMassSpawnDataGenerator>* Generators = Field<TArray<FMassSpawnDataGenerator>>(Spawner, TEXT("SpawnDataGenerators"));
	if (!GeneratorClass || !CountField || !Auto || !Types || !Generators)
	{
		Error = TEXT("This engine's Mass Spawner lacks Count, EntityTypes, SpawnDataGenerators or the ZoneGraph spawn point generator.");
		return false;
	}
	Spawner->Modify();
	CountField->SetPropertyValue_InContainer(Spawner, Count);
	Auto->SetPropertyValue_InContainer(Spawner, true);
	Types->Reset();
	FMassSpawnedEntityType& Type = Types->AddDefaulted_GetRef();
	Type.EntityConfig = Config;
	Generators->Reset();
	FMassSpawnDataGenerator& Generator = Generators->AddDefaulted_GetRef();
	Generator.GeneratorClass = GeneratorClass;
	Generator.GeneratorInstance = NewObject<UMassEntitySpawnDataGeneratorBase>(Spawner, GeneratorClass, NAME_None, RF_Transactional);
	for (const TPair<const TCHAR*, double>& Gap : {TPair<const TCHAR*, double>(TEXT("MinGap"), MinGap), TPair<const TCHAR*, double>(TEXT("MaxGap"), MinGap * 3.0)})
	{
		if (const FFloatProperty* Property = CastField<FFloatProperty>(GeneratorClass->FindPropertyByName(Gap.Key)))
		{
			Property->SetPropertyValue_InContainer(Generator.GeneratorInstance, static_cast<float>(Gap.Value));
		}
	}
	Spawner->PostEditChange();
	return true;
}

// A wandering agent at a lane's end takes a lane it leads into, else changes to a lane beside it (the engine's ZG Find
// Wander Target): so where verify_lane_graph sees dead ends and cut-off parts, the agents are stranded only at a lane end
// with neither, and kept apart only from what neither kind of move reaches.
void WanderChecks(const McpLanes::FGraph& Graph, TArray<TSharedPtr<FJsonValue>>& Problems)
{
	McpLanes::FGraph Wander = Graph;
	for (McpLanes::FLane& Lane : Wander.Lanes)
	{
		for (const int32 Beside : Lane.Adjacent)
		{
			Lane.Next.AddUnique(Beside);
		}
	}
	int32 Largest = INDEX_NONE, Parts = 0;
	const TArray<int32> Part = McpLanes::Components(Wander, Largest, Parts);
	TArray<TSharedPtr<FJsonValue>> Stranded, Apart;
	const auto Row = [](const FVector& At, int32 Lane)
	{
		const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
		Out->SetField(TEXT("at"), McpLanes::Point(At));
		Out->SetNumberField(TEXT("lane"), Lane);
		return MakeShared<FJsonValueObject>(Out);
	};
	int32 NStranded = 0, NApart = 0;
	for (int32 Index = 0; Index < Graph.Lanes.Num(); ++Index)
	{
		const McpLanes::FLane& Lane = Graph.Lanes[Index];
		if (Lane.Points.Num() >= 2 && Lane.Next.IsEmpty() && Lane.Adjacent.IsEmpty() && NStranded++ < 50)
		{
			Stranded.Add(Row(Lane.Points.Last(), Index));
		}
		if (Lane.Points.Num() >= 2 && Part[Index] != Largest && NApart++ < 50)
		{
			Apart.Add(Row(Lane.Middle(), Index));
		}
	}
	McpLanes::AddProblem(Problems, TEXT("stranded"), TEXT("Lane ends leading nowhere with no lane beside them to change to: an agent there stands for good."), Stranded, NStranded);
	McpLanes::AddProblem(Problems, TEXT("cut_off"), FString::Printf(TEXT("Lanes outside the largest part agents can move through (%d parts): an agent there never reaches the rest, or none reaches it."), Parts), Apart, NApart);
}
} // namespace

bool MakeProfile(const TSharedPtr<FJsonObject>& Payload, FProfile& Out, FString& Error)
{
	Out.Kind = GetJsonStringField(Payload, TEXT("agent"), TEXT("pedestrian")).ToLower();
	if (Out.Kind == TEXT("car"))
	{
		Out.RadiusCm = 120.0;
		Out.SpeedCmS = 800.0;
		Out.SpeedVariance = 0.0;  // the engine's lane following has no car following: cars at one speed never catch up
		Out.TurnRadiusCm = 500.0;
		Out.Mesh = TEXT("/Engine/BasicShapes/Cube.Cube");
		Out.MeshScale = FVector(4.2, 1.8, 1.4);
	}
	else if (Out.Kind != TEXT("pedestrian"))
	{
		Error = TEXT("agent is pedestrian or car.");
		return false;
	}
	Out.RadiusCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("radiusCm"), Out.RadiusCm), 5.0, 2000.0);
	Out.SpeedCmS = FMath::Clamp(GetJsonNumberField(Payload, TEXT("speedCmS"), Out.SpeedCmS), 10.0, 10000.0);
	Out.SpeedVariance = FMath::Clamp(GetJsonNumberField(Payload, TEXT("speedVariance"), Out.SpeedVariance), 0.0, 1.0);
	Out.TurnRadiusCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("turnRadiusCm"), Out.TurnRadiusCm), 0.0, 100000.0);
	Out.Mesh = GetJsonStringField(Payload, TEXT("mesh"), Out.Mesh);
	return true;
}

bool HandlePopulateLanes(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const auto Refuse = [&](const TCHAR* Code, const FString& Message)
	{
		Bridge.SendAutomationError(Socket, RequestId, Message, Code);
		return true;
	};
	if (GEditor && GEditor->PlayWorld)
	{
		return Refuse(TEXT("PIE_ACTIVE"), TEXT("Stop Play first: the spawner is placed in the editor's level."));
	}
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	FProfile Profile;
	FString Error;
	const FString Folder = GetJsonStringField(Payload, TEXT("path"), TEXT("/Game/EngineWire/LaneAgents"));
	const FString Name = GetJsonStringField(Payload, TEXT("name"), TEXT(""));
	if (!World || !MakeProfile(Payload, Profile, Error) || !FPackageName::IsValidLongPackageName(Folder / TEXT("A")) || (!Name.IsEmpty() && !FName::IsValidXName(Name, INVALID_OBJECTNAME_CHARACTERS)))
	{
		return Refuse(TEXT("INVALID_ARGUMENT"), Error.IsEmpty() ? FString(TEXT("path is a content folder (/Game/...) and name a plain asset name.")) : Error);
	}
	const FString Base = Name.IsEmpty() ? (Profile.Kind == TEXT("car") ? TEXT("LaneCars") : TEXT("LanePedestrians")) : Name;
	const int32 Count = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("count"), 40.0)), 1, 20000);
	McpLanes::FGraph Graph;
	TArray<AActor*> Stale;
	if (!McpLanes::Read(World, Graph, Stale, Error) || Graph.Lanes.IsEmpty())
	{
		return Refuse(TEXT("NO_LANE_GRAPH"), Error.IsEmpty() ? FString(TEXT("The lanes were never built: build ZoneGraph (or build_lane_graph) first.")) : Error);
	}
	// The lanes judged for this agent, and the room on them: the generator puts a point every MinGap to 3 MinGap.
	McpLanes::FAgent Agent;
	Agent.WidthCm = 2.0 * Profile.RadiusCm;
	Agent.TurnRadiusCm = Profile.TurnRadiusCm;
	TSharedPtr<FJsonObject> Lanes;
	McpLanes::Judge(World, Agent, false, Lanes, Error);
	const double MinGap = 2.0 * Profile.RadiusCm + 50.0;
	int32 Room = 0;
	FVector Centre = FVector::ZeroVector;
	for (const McpLanes::FLane& Lane : Graph.Lanes)
	{
		Room += FMath::FloorToInt32(Lane.Length / (2.0 * MinGap));
		Centre += Lane.Middle() / Graph.Lanes.Num();
	}
	TArray<TSharedPtr<FJsonValue>> Problems;
	if (Lanes.IsValid())
	{
		Problems = Lanes->GetArrayField(TEXT("problems")).FilterByPredicate([](const TSharedPtr<FJsonValue>& Row)
		{
			const FString Check = Row->AsObject()->GetStringField(TEXT("check"));
			return Check != TEXT("dead_end") && Check != TEXT("cut_off");
		});
	}
	WanderChecks(Graph, Problems);
	McpLanes::AddProblem(Problems, TEXT("over_capacity"), FString::Printf(TEXT("%d agents asked, room on the lanes for about %d: the spawner puts the rest on the same points, on top of one another."), Count, Room), {}, Count > Room ? Count - Room : 0);
	TArray<FString> Errors;
	UStateTree* Tree = MakeTree(Folder / (TEXT("ST_") + Base), Errors);
	UMassEntityConfigAsset* Config = Tree ? MakeConfig(Folder / (TEXT("DA_") + Base), Tree, Profile, Errors) : nullptr;
	if (!Config)
	{
		return Refuse(TEXT("AGENT_ASSETS_FAILED"), FString::Join(Errors, TEXT(" ")));
	}
	TArray<FString> Messages;
	if (!Validate(*Config, *World, Messages))
	{
		return Refuse(TEXT("AGENT_CONFIG_INVALID"), TEXT("The engine could not build the agent from its config: ") + FString::Join(Messages, TEXT(" ")));
	}
	UClass* SpawnerClass = FindObject<UClass>(nullptr, TEXT("/Script/MassSpawner.MassSpawner"));
	const FString Label = Base + TEXT("Spawner");
	AActor* Spawner = nullptr;
	for (TActorIterator<AActor> It(World, SpawnerClass); It && SpawnerClass && !Spawner; ++It)
	{
		Spawner = It->GetActorLabel() == Label ? *It : nullptr;
	}
	const FScopedTransaction Transaction(NSLOCTEXT("EngineWire", "PopulateLanes", "Populate Lanes"));
	if (SpawnerClass && !Spawner)
	{
		Spawner = World->SpawnActor<AActor>(SpawnerClass, FTransform(Centre));
		if (Spawner)
		{
			Spawner->SetActorLabel(Label);
			Spawner->Tags.AddUnique(AgentsTag);
		}
	}
	if (!Spawner || !SetUpSpawner(Spawner, Config, Count, MinGap, Error))
	{
		return Refuse(TEXT("AGENT_ASSETS_FAILED"), Error.IsEmpty() ? FString(TEXT("The MassGameplay plugin's Mass Spawner is not loaded.")) : Error);
	}
	const bool bSaved = UEditorAssetLibrary::SaveLoadedAsset(Tree, false) && UEditorAssetLibrary::SaveLoadedAsset(Config, false);
	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ready") : TEXT("problems"));
	Result->SetStringField(TEXT("agent"), Profile.Kind);
	Result->SetNumberField(TEXT("count"), Count);
	Result->SetNumberField(TEXT("room"), Room);
	Result->SetNumberField(TEXT("radiusCm"), Profile.RadiusCm);
	Result->SetNumberField(TEXT("speedCmS"), Profile.SpeedCmS);
	Result->SetStringField(TEXT("stateTree"), Tree->GetPathName());
	Result->SetStringField(TEXT("entityConfig"), Config->GetPathName());
	Result->SetStringField(TEXT("spawner"), Spawner->GetActorLabel());
	Result->SetNumberField(TEXT("lanes"), Graph.Lanes.Num());
	Result->SetBoolField(TEXT("saved"), bSaved);
	Result->SetArrayField(TEXT("problems"), Problems);
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%d %s agents on %d lanes, spawned at Begin Play by %s; %s. Watch them in Play with verify_lane_agents."), Count, *Profile.Kind,
		Graph.Lanes.Num(), *Label, Problems.IsEmpty() ? TEXT("ready") : *FString::Printf(TEXT("%d kinds of problem"), Problems.Num())), Result);
	return true;
}
} // namespace McpLaneAgents

#endif // MCP_HAS_ZONEGRAPH && MCP_HAS_MASS
