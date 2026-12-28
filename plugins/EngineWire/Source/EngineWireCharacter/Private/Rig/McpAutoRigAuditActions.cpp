// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics audit_skin_weights: the mesh is read on the game thread, its skin proved on a worker with that alone
// (posing a suit of two hundred thousand triangles through its joints takes seconds), and the proof answered on the game thread.

#include "Rig/McpAutoRigActions.h"
#include "McpCharWork.h"
#include "Rig/McpAutoRig.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "EngineWireSubsystem.h"
#include MCP_SKIN_WEIGHT_PROFILE_HEADER

namespace McpAutoRig
{
namespace
{
struct FAuditWork
{
	FSurface Surface;
	FSkeleton Skeleton;
	TArray<TArray<FInfluence>> Weights;
	FAuditOptions Options;
	FString Name, Path;
	TSharedPtr<FJsonObject> Proof;
};
} // namespace

bool HandleAuditSkinWeights(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	FTarget T;
	FString Why, Code;
	if (!LoadTarget(Payload, false, T, Why, Code))
	{
		Self.SendAutomationError(Socket, RequestId, Why, Code);
		return true;
	}
	// A profile the mesh lacks would read as the default weights (a write starts it from them): an audit refuses it.
	FString Profile;
	Payload->TryGetStringField(TEXT("profile"), Profile);
	if (!Profile.IsEmpty() && !T.Mesh->GetSkinWeightProfiles().ContainsByPredicate([&Profile](const FSkinWeightProfileInfo& P) { return P.Name.ToString() == Profile; }))
	{
		Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s has no skin weight profile %s"), *T.Mesh->GetName(), *Profile), TEXT("PROFILE_NOT_FOUND"));
		return true;
	}
	const McpCharWork::FRun Run = McpCharWork::Begin(Self, RequestId, TEXT("animation_physics audit_skin_weights"));
	const TSharedRef<FAuditWork, ESPMode::ThreadSafe> Work = MakeShared<FAuditWork, ESPMode::ThreadSafe>();
	Work->Weights = WeightsOf(T);
	Work->Surface = MoveTemp(T.Surface);
	Work->Skeleton = MoveTemp(T.Skeleton);
	Work->Options = ReadAudit(Payload);
	Work->Options.Sweep.Stop = Run.Flag();
	Work->Name = T.Mesh->GetName();
	Work->Path = T.Mesh->GetPathName();
	const auto Prove = [Work]() { Work->Proof = AuditSkin(Work->Surface, Work->Skeleton, Work->Weights, Work->Options); };
	const auto Answer = [Work, Run, Socket](UEngineWireSubsystem& Owner)
	{
		if (McpCharWork::Cancelling(Owner, Run)) return McpCharWork::Cancelled(Owner, Run, Socket, TEXT("the audit was stopped. It only reads, so nothing has changed."));
		McpCharWork::End(Owner, Run);
		Work->Proof->SetStringField(TEXT("skeletalMeshPath"), Work->Path);
		Owner.SendAutomationResponse(Socket, Run.RequestId, true,
			FString::Printf(TEXT("Skin audit of %s: %s (%d rules broken)"), *Work->Name, *Work->Proof->GetStringField(TEXT("verdict")), static_cast<int32>(Work->Proof->GetNumberField(TEXT("failedRules")))),
			Work->Proof);
	};
	if (!McpCharWork::Then(Run, Prove, Answer)) McpCharWork::Refused(Self, Run, Socket, FString::Printf(TEXT("The audit did not start: %s."), McpCharWork::NoWorker()), TEXT("WORKER_UNAVAILABLE"));
	return true;
}
} // namespace McpAutoRig
