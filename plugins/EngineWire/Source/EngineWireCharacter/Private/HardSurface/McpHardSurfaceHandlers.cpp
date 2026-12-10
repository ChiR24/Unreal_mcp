// Copyright (c) 2025 EngineWire Contributors
// manage_geometry compile_hard_surface and audit_hard_surface.

#include "HardSurface/McpHardSurface.h"
#include "HardSurface/McpHardSurfaceActions.h"
#include "McpCharJson.h"

#include "Dom/JsonObject.h"
#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetOutputs.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "Materials/MaterialInterface.h"
#endif

namespace McpHardSurface
{
namespace
{
FAuditOptions ReadAuditOptions(const TSharedPtr<FJsonObject>& Payload, const FProgram* Program)
{
	FAuditOptions O;
	double V = 0.0;
	if (Payload->TryGetNumberField(TEXT("surfaceSamples"), V)) O.SurfaceSamples = FMath::Clamp(static_cast<int32>(V), 16, 200000);
	if (Payload->TryGetNumberField(TEXT("volumeSamples"), V)) O.VolumeSamples = FMath::Clamp(static_cast<int32>(V), 100, 1000000);
	if (Payload->TryGetNumberField(TEXT("auditTolerance"), V)) O.Tolerance = FMath::Max(1e-6, V);
	O.HardAngleDeg = Program ? Program->HardAngleDeg : 30.0;
	if (Payload->TryGetNumberField(TEXT("hardAngle"), V)) O.HardAngleDeg = FMath::Clamp(V, 1.0, 179.0);
	if (Payload->TryGetNumberField(TEXT("minThickness"), V)) O.MinThickness = FMath::Max(0.0, V);
	if (Payload->TryGetNumberField(TEXT("minAngle"), V)) O.MinAngleDeg = FMath::Clamp(V, 0.0, 30.0);
	if (Payload->TryGetNumberField(TEXT("maxSliverShare"), V)) O.MaxSliverShare = FMath::Clamp(V, 0.0, 1.0);
	return O;
}

} // namespace

#if MCP_HAS_FULL_GEOMETRY_SCRIPT
bool HandleCompileHardSurface(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	FProgram Program;
	FString Why, Code;
	if (!ParseProgram(Payload, Program, Why, Code))
	{
		Self.SendAutomationError(Socket, RequestId, Why, Code);
		return true;
	}
	const FString Kernel = Payload->HasField(TEXT("kernel")) ? Payload->GetStringField(TEXT("kernel")).ToLower() : FString(TEXT("manifold"));
	if (Kernel != TEXT("manifold") && Kernel != TEXT("engine"))
	{
		Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("kernel '%s' is not manifold or engine"), *Kernel), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	const FString Collision = Payload->HasField(TEXT("collision")) ? Payload->GetStringField(TEXT("collision")).ToLower() : FString(TEXT("complex"));
	if (Collision != TEXT("box") && Collision != TEXT("complex") && Collision != TEXT("none"))
	{
		Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("collision '%s' is not box, complex or none"), *Collision), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	FString AssetPath;
	if (!McpCharJson::OutputPath(Payload, TEXT("/Game/GeneratedMeshes/"), TEXT("SM_HardSurface"), AssetPath, Why))
	{
		Self.SendAutomationError(Socket, RequestId, Why, TEXT("INVALID_PATH"));
		return true;
	}
	// A static mesh there is replaced in place; any other asset there is refused before anything is built.
	UObject* Existing = nullptr;
	if (!McpCheckOwnOutputPath(AssetPath, UStaticMesh::StaticClass(), nullptr, Existing, Why, Code))
	{
		Self.SendAutomationError(Socket, RequestId, Why, Code);
		return true;
	}
	int32 Slots = 1;
	for (const FPart& Part : Program.Parts) Slots = FMath::Max(Slots, Part.Material + 1);
	TArray<UMaterialInterface*> Materials;
	Materials.Init(nullptr, Slots);
	const TArray<TSharedPtr<FJsonValue>>* MaterialPaths = nullptr;
	if (Payload->TryGetArrayField(TEXT("materials"), MaterialPaths) && MaterialPaths)
	{
		for (int32 I = 0; I < MaterialPaths->Num() && I < 64; ++I)
		{
			const FString Path = (*MaterialPaths)[I]->AsString();
			UMaterialInterface* Material = Path.IsEmpty() ? nullptr : Cast<UMaterialInterface>(McpLoadAsset(SanitizeProjectRelativePath(Path)));
			if (!Path.IsEmpty() && !Material)
			{
				Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("materials[%d]: no material at %s"), I, *Path), TEXT("ASSET_NOT_FOUND"));
				return true;
			}
			if (I >= Materials.Num()) Materials.SetNum(I + 1);
			Materials[I] = Material;
		}
	}
	TArray<FInstance> Instances;
	if (!Expand(Program, Instances, Why, Code))
	{
		Self.SendAutomationError(Socket, RequestId, Why, Code);
		return true;
	}
	McpSpatial::FMesh Built;
	TSharedPtr<FJsonObject> Stats;
	if (!Evaluate(Program, Instances, Kernel == TEXT("engine"), Built, Stats, Why, Code))
	{
		Self.SendAutomationError(Socket, RequestId, Why, Code);
		return true;
	}
	if (Built.NumTriangles() == 0)
	{
		Self.SendAutomationResponse(Socket, RequestId, false, TEXT("The program leaves no solid (every part is cut away or the intersections are empty). Nothing was written."),
			Stats, TEXT("EMPTY_RESULT"));
		return true;
	}
	const bool bReplacing = Existing != nullptr;
	UStaticMesh* Written = McpWriteStaticMesh(Built, Materials, AssetPath, FVector::ZeroVector, Collision, Code, Why);
	if (!Written)
	{
		Self.SendAutomationError(Socket, RequestId, Why, Code);
		return true;
	}
	// The proof reads the asset back as the engine stored it, not the mesh in memory.
	McpSpatial::FMesh Stored;
	if (!McpSpatialMeshes::ReadStaticMesh(Written, FTransform::Identity, Stored, Why))
	{
		Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s was written but could not be read back: %s"), *Written->GetPathName(), *Why), TEXT("READ_BACK_FAILED"));
		return true;
	}
	const TSharedPtr<FJsonObject> Proof = Audit(Stored, &Program, Instances, ReadAuditOptions(Payload, &Program));
	TSharedPtr<FJsonObject> Result = Stats;
	Result->SetStringField(TEXT("assetPath"), Written->GetPathName());
	Result->SetBoolField(TEXT("replaced"), bReplacing);
	Result->SetNumberField(TEXT("parts"), Program.Parts.Num());
	Result->SetNumberField(TEXT("materialSlots"), Materials.Num());
	Result->SetArrayField(TEXT("changedAssets"), {MakeShared<FJsonValueString>(Written->GetPathName())});
	if (Payload->HasField(TEXT("placeActor")) && Payload->GetBoolField(TEXT("placeActor")))
	{
		UWorld* World = McpHandlerUtils::GetEditorWorld();
		FVector Location = FVector::ZeroVector;
		const TSharedPtr<FJsonObject>* L = nullptr;
		if (Payload->TryGetObjectField(TEXT("location"), L) && L)
		{
			(*L)->TryGetNumberField(TEXT("x"), Location.X);
			(*L)->TryGetNumberField(TEXT("y"), Location.Y);
			(*L)->TryGetNumberField(TEXT("z"), Location.Z);
		}
		const FString Label = Payload->HasField(TEXT("actorLabel")) ? Payload->GetStringField(TEXT("actorLabel")) : Written->GetName();
		AStaticMeshActor* Placed = nullptr;
		if (World)
		{
			for (TActorIterator<AStaticMeshActor> It(World); It; ++It)
			{
				if (It->GetActorLabel() == Label) Placed = *It; // a rerun moves the same actor
			}
			if (!Placed) Placed = World->SpawnActor<AStaticMeshActor>(Location, FRotator::ZeroRotator);
		}
		if (Placed)
		{
			Placed->Modify();
			Placed->SetActorLocation(Location);
			Placed->GetStaticMeshComponent()->SetStaticMesh(Written);
			Placed->SetActorLabel(Label);
			Result->SetStringField(TEXT("actorName"), Placed->GetActorLabel());
		}
	}
	const FString Verdict = Proof->GetStringField(TEXT("verdict"));
	Result->SetStringField(TEXT("verdict"), Verdict);
	Result->SetObjectField(TEXT("proof"), Proof);
	Self.SendAutomationResponse(Socket, RequestId, true,
		FString::Printf(TEXT("Built %s through %s: %d triangles from %d copies of %d parts; proof %s."), *Written->GetPathName(), *Kernel, Built.NumTriangles(), Instances.Num(),
			Program.Parts.Num(), *Verdict),
		Result);
	return true;
}

bool HandleAuditHardSurface(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UStaticMesh* Mesh = nullptr;
	const FString MeshPath = Payload->HasField(TEXT("meshPath")) ? Payload->GetStringField(TEXT("meshPath")) : FString();
	const FString ActorName = Payload->HasField(TEXT("actorName")) ? Payload->GetStringField(TEXT("actorName")) : FString();
	if (!MeshPath.IsEmpty()) Mesh = Cast<UStaticMesh>(McpLoadAsset(SanitizeProjectRelativePath(MeshPath)));
	else if (!ActorName.IsEmpty())
	{
		if (UWorld* World = McpHandlerUtils::GetEditorWorld())
		{
			for (TActorIterator<AActor> It(World); It && !Mesh; ++It)
			{
				if (It->GetActorLabel() != ActorName && It->GetName() != ActorName) continue;
				if (UStaticMeshComponent* Component = It->FindComponentByClass<UStaticMeshComponent>()) Mesh = Component->GetStaticMesh();
			}
		}
	}
	if (!Mesh)
	{
		Self.SendAutomationError(Socket, RequestId,
			MeshPath.IsEmpty() && ActorName.IsEmpty() ? TEXT("Name the mesh: meshPath (a static mesh asset) or actorName (a static mesh actor)")
				: FString::Printf(TEXT("No static mesh at %s"), MeshPath.IsEmpty() ? *ActorName : *MeshPath),
			MeshPath.IsEmpty() && ActorName.IsEmpty() ? TEXT("INVALID_ARGUMENT") : TEXT("ASSET_NOT_FOUND"));
		return true;
	}
	FString Why, Code;
	McpSpatial::FMesh Stored;
	if (!McpSpatialMeshes::ReadStaticMesh(Mesh, FTransform::Identity, Stored, Why))
	{
		Self.SendAutomationError(Socket, RequestId, Why, TEXT("READ_FAILED"));
		return true;
	}
	FProgram Program;
	TArray<FInstance> Instances;
	const bool bProgram = Payload->HasField(TEXT("parts"));
	if (bProgram && (!ParseProgram(Payload, Program, Why, Code) || !Expand(Program, Instances, Why, Code)))
	{
		Self.SendAutomationError(Socket, RequestId, Why, Code);
		return true;
	}
	const TSharedPtr<FJsonObject> Proof = Audit(Stored, bProgram ? &Program : nullptr, Instances, ReadAuditOptions(Payload, bProgram ? &Program : nullptr));
	Proof->SetStringField(TEXT("mesh"), Mesh->GetPathName());
	Proof->SetBoolField(TEXT("programChecked"), bProgram);
	int32 Broken = 0;
	for (const auto& Rule : Proof->GetObjectField(TEXT("rules"))->Values) Broken += Rule.Value->AsObject()->GetNumberField(TEXT("failed")) > 0;
	Self.SendAutomationResponse(Socket, RequestId, true,
		FString::Printf(TEXT("Hard-surface audit of %s: %s (%d of %d rules broken)"), *Mesh->GetPathName(), *Proof->GetStringField(TEXT("verdict")), Broken,
			Proof->GetObjectField(TEXT("rules"))->Values.Num()),
		Proof);
	return true;
}
#else
bool HandleCompileHardSurface(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Self.SendAutomationError(Socket, RequestId, TEXT("compile_hard_surface needs Geometry Script, which this engine lacks"), TEXT("GEOMETRY_SCRIPT_UNAVAILABLE"));
	return true;
}
bool HandleAuditHardSurface(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Self.SendAutomationError(Socket, RequestId, TEXT("audit_hard_surface needs Geometry Script, which this engine lacks"), TEXT("GEOMETRY_SCRIPT_UNAVAILABLE"));
	return true;
}
#endif
} // namespace McpHardSurface
