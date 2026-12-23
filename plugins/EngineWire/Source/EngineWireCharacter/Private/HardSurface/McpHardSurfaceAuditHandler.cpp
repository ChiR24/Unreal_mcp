// Copyright (c) 2025 EngineWire Contributors
// manage_geometry audit_hard_surface: the mesh and its program read on the game thread, the program's parts tessellated
// and the mesh audited on a worker thread, the answer sent from the game thread.

#include "HardSurface/McpHardSurfaceActions.h"
#include "HardSurface/McpHardSurfaceRequest.h"
#include "McpCharWork.h"

#include "Dom/JsonObject.h"
#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#endif

namespace McpHardSurface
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

#if MCP_HAS_FULL_GEOMETRY_SCRIPT
namespace
{
/** One audit, carried between its steps as plain data. */
struct FHsAuditWork
{
	McpSpatial::FMesh Stored;
	FString MeshName;
	FProgram Program;
	bool bProgram = false;
	FAuditOptions Options;
	TArray<FInstance> Instances;
	TSharedPtr<FJsonObject> Proof;
	FString Why, Code;
	// The audit's part of the memory the compiles share, from before the mesh is read until it has answered.
	McpCharWork::FHoldRef Hold = MakeShared<McpCharWork::FHold, ESPMode::ThreadSafe>();
};

/** The mesh of the first actor named Name (label, object name or path) that shows one, among those a path-restricted
 *  caller may reach, in every loaded level of the editor world (a hidden sublevel's included): two levels can each hold
 *  an actor of that name, and one without a mesh does not hide the other. */
UStaticMesh* MeshOfActorNamed(UWorld* World, const FString& Name)
{
	if (!World) return nullptr;
	for (TActorIterator<AActor> It(World, AActor::StaticClass(), EActorIteratorFlags::SkipPendingKill); It; ++It)
	{
		AActor* Actor = *It;
		if (!Actor || !McpCapabilityPrincipal::ActiveRequestPermitsObject(Actor)) continue;
		if (!Actor->GetActorLabel().Equals(Name, ESearchCase::IgnoreCase) && !Actor->GetName().Equals(Name, ESearchCase::IgnoreCase)
			&& !Actor->GetPathName().Equals(Name, ESearchCase::IgnoreCase)) continue;
		TInlineComponentArray<UStaticMeshComponent*> Components(Actor);
		for (const UStaticMeshComponent* Component : Components)
		{
			if (Component && Component->GetStaticMesh()) return Component->GetStaticMesh();
		}
	}
	return nullptr;
}

void HsAnswerAudit(UEngineWireSubsystem& Self, const TSharedRef<FHsAuditWork, ESPMode::ThreadSafe>& W, const McpCharWork::FRun& Run, const TSharedPtr<FMcpBridgeWebSocket>& Socket)
{
	if (!McpCharWork::Commit(Self, Run)) return McpCharWork::Cancelled(Self, Run, Socket, TEXT("the audit was stopped; it changes nothing."));
	if (!W->Proof.IsValid()) return McpCharWork::Failed(Self, Run, Socket, W->Why, W->Code);
	const TSharedPtr<FJsonObject> Proof = W->Proof;
	Proof->SetStringField(TEXT("mesh"), W->MeshName);
	Proof->SetBoolField(TEXT("programChecked"), W->bProgram);
	int32 Broken = 0;
	for (const auto& Rule : Proof->GetObjectField(TEXT("rules"))->Values) Broken += Rule.Value->AsObject()->GetNumberField(TEXT("failed")) > 0;
	McpCharWork::End(Self, Run);
	Self.SendAutomationResponse(Socket, Run.RequestId, true,
		FString::Printf(TEXT("Hard-surface audit of %s: %s (%d of %d rules broken)%s"), *W->MeshName, *Proof->GetStringField(TEXT("verdict")), Broken,
			Proof->GetObjectField(TEXT("rules"))->Values.Num(),
			*(Broken > 0 ? TEXT(": ") + FMcpRuleJudge::InWords(Proof->GetArrayField(TEXT("violations"))) : FString())),
		Proof);
}
} // namespace

bool HandleAuditHardSurface(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UStaticMesh* Mesh = nullptr;
	const FString MeshPath = Payload->HasField(TEXT("meshPath")) ? Payload->GetStringField(TEXT("meshPath")) : FString();
	const FString ActorName = Payload->HasField(TEXT("actorName")) ? Payload->GetStringField(TEXT("actorName")) : FString();
	if (!MeshPath.IsEmpty()) Mesh = Cast<UStaticMesh>(McpLoadAsset(SanitizeProjectRelativePath(MeshPath)));
	else if (!ActorName.IsEmpty()) Mesh = MeshOfActorNamed(McpHandlerUtils::GetEditorWorld(), ActorName);
	if (!Mesh)
	{
		Self.SendAutomationError(Socket, RequestId,
			MeshPath.IsEmpty() && ActorName.IsEmpty() ? TEXT("Name the mesh: meshPath (a static mesh asset) or actorName (a static mesh actor)")
				: FString::Printf(TEXT("No static mesh at %s"), MeshPath.IsEmpty() ? *ActorName : *MeshPath),
			MeshPath.IsEmpty() && ActorName.IsEmpty() ? TEXT("INVALID_ARGUMENT") : TEXT("ASSET_NOT_FOUND"));
		return true;
	}
	const TSharedRef<FHsAuditWork, ESPMode::ThreadSafe> W = MakeShared<FHsAuditWork, ESPMode::ThreadSafe>();
	W->MeshName = Mesh->GetPathName();
	FString Why, Code;
	// The memory the audit holds is taken before what it holds is read (MEMORY_BUSY while other compiles hold it).
	auto Need = [&W, &Why, &Code](int64 Bytes) { return McpCharWork::Need(W->Hold, Bytes, TEXT("This audit"), Why, Code); };
	if (!Need(McpCharWork::MeshReadBytes(Mesh)) || !McpSpatialMeshes::ReadStaticMesh(Mesh, FTransform::Identity, W->Stored, Why) || !Need(McpCharWork::MeshBytes(W->Stored)))
	{
		Self.SendAutomationError(Socket, RequestId, Why, Code.IsEmpty() ? TEXT("READ_FAILED") : *Code);
		return true;
	}
	const int64 StoredHeld = McpCharWork::MeshBytes(W->Stored);
	W->bProgram = Payload->HasField(TEXT("parts"));
	if (W->bProgram && (!ParseProgram(Payload, W->Program, Why, Code) || !ReadMeshParts(W->Program, [&Need, StoredHeld](int64 Bytes) { return Need(StoredHeld + Bytes); }, Why, Code)))
	{
		Self.SendAutomationError(Socket, RequestId, Why, Code);
		return true;
	}
	// What the proof holds: the program's copies tessellated, and its trees over the mesh.
	if (!Need(StoredHeld + W->Program.MeshBytes + HeldTriangleBytes * ((W->bProgram ? ProgramTriangles(W->Program) : 0) + W->Stored.NumTriangles())))
	{
		Self.SendAutomationError(Socket, RequestId, Why, Code);
		return true;
	}
	W->Options = ReadAuditOptions(Payload, W->bProgram ? &W->Program : nullptr);
	const McpCharWork::FRun Run = McpCharWork::Begin(Self, RequestId, TEXT("manage_geometry audit_hard_surface"));
	if (!McpCharWork::Then(Run, [W, Run, StoredHeld]()
	{
		// The copies as tessellated and repaired, counted again where a repair can give a mesh part more triangles.
		auto Admit = [&W, StoredHeld](int64 Triangles, FString& OutWhy, FString& OutCode)
		{
			return McpCharWork::Need(W->Hold, StoredHeld + W->Program.MeshBytes + HeldTriangleBytes * (Triangles + W->Stored.NumTriangles()), TEXT("This audit"), OutWhy, OutCode);
		};
		if (W->bProgram && !Expand(W->Program, W->Instances, W->Why, W->Code, Run.Flag(), Admit)) return;
		W->Proof = Audit(W->Stored, W->bProgram ? &W->Program : nullptr, W->Instances, W->Options, Run.Flag());
	}, [W, Run, Socket](UEngineWireSubsystem& Owner) { HsAnswerAudit(Owner, W, Run, Socket); }))
	{
		McpCharWork::Refused(Self, Run, Socket, FString::Printf(TEXT("The audit did not start: %s."), McpCharWork::NoWorker()), TEXT("WORKER_UNAVAILABLE"));
	}
	return true;
}
#else
bool HandleAuditHardSurface(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Self.SendAutomationError(Socket, RequestId, TEXT("audit_hard_surface needs Geometry Script, which this engine lacks"), TEXT("GEOMETRY_SCRIPT_UNAVAILABLE"));
	return true;
}
#endif
} // namespace McpHardSurface
