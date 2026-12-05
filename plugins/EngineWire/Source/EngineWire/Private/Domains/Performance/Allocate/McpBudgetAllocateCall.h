// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Domains/Performance/Allocate/McpBudgetAllocate.h"

class UEngineWireSubsystem;
class UStaticMeshComponent;

// One allocate_budgets call (McpBudgetAllocateHandler.cpp): the request as read, the problem gathered from the level,
// and, when the losses are measured, the run that renders them first (McpBudgetAllocateMeasure.cpp).
namespace McpBudgetAllocate
{
struct FCall
{
	FProblem Problem;
	FSight Sight;
	TWeakObjectPtr<UWorld> World;
	FString ViewSource;
	double TextureMB = 0.0, MeshMB = 0.0, AssetMB = 0.0;
	FString TextureSource, MeshSource, AssetSource;
	double Texels = 0.0, Detail = 0.0;
	double TrianglesPerView = 0.0, DrawCallsPerView = 0.0, FrameMs = 0.0;
	FString Strategy = TEXT("allocate");
	bool bApply = false;
	bool bMeasure = false;
	int32 Limit = 25;
	int32 NotBuilt = 0;
	/** Renders and seconds the measure took (0 when the losses are modelled). */
	int32 Captures = 0;
	double MeasureSeconds = 0.0;
	/** The plans, once solved (SolvePlans): full detail, multiple-choice allocation, e-graph allocation over variants
	 *  (the multiple-choice one again without variants), per-asset caps; and each one's loss rendered jointly with
	 *  measure (-1: not rendered). */
	bool bSolved = false;
	TArray<FPlan> Plans;
	TArray<double> Joint;
};

void SolvePlans(FCall& Call);
/** The plans worth rendering jointly: each that fits, when full detail does not (the e-graph one only with variants). */
TArray<int32> PlansToRender(const FCall& Call);

/** A component a measure draws a mesh's drops on (one that follows the mesh's MinLOD), with its MinLOD override as found,
 *  which the measure puts back. */
struct FHeldComponent
{
	TWeakObjectPtr<UStaticMeshComponent> Component;
	bool bOverrideMinLOD = false;
	int32 MinLOD = 0;
};
/** Per mesh (FProblem::Meshes), its components a measure draws on. */
using FHeldComponents = TMap<int32, TArray<FHeldComponent>>;

/** A measure's render state, nothing recorded or marked unsaved: texture At at LODBias Drop (its resource rebuilt when
 *  that changes it), and mesh At drawn no finer than LOD Drop on its held components (their MinLOD override). */
void SetTextureDrop(const FProblem& Problem, int32 At, int32 Drop);
void SetMeshDrop(const FProblem& Problem, const FHeldComponents& Components, int32 At, int32 Drop);
/** Every texture at LODBias 0 and every mesh at LOD 0: the full detail each drop's loss is rendered against. */
void SetFullDetail(FProblem& Problem, const FHeldComponents& Components);
/** Sets a whole plan on the level (bOn: its drops, MinLODs and variant slots) or puts full detail back. */
void SetPlan(FProblem& Problem, const FPlan& Plan, const FHeldComponents& Components, bool bOn);
/** Every texture's LODBias and every held component's MinLOD override as gathered (a step puts its own slots back). */
void PutBack(const FProblem& Problem, const FHeldComponents& Components);
/** Measured drop losses made non-decreasing in the drop (a lighter deeper drop is the renderer's noise). */
void KeepMonotone(FProblem& Problem);

/** Reads the request and gathers the level into Call; false when it has answered with a refusal. */
bool Prepare(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, FCall& Call);
/** Solves Call's problem both ways, applies the chosen plan when asked, and answers. */
void Answer(UEngineWireSubsystem& Subsystem, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, FCall& Call);
/** Renders every drop of every texture and mesh (and every variant swap) on the views, one capture a frame, records each
 *  one's squared error over their pixels as its loss (FTexture::Measured, FMesh::Measured, FSlotGroup::SwapLoss), solves
 *  the plans, renders each that fits whole (FCall::Joint), then answers as Answer does. */
void StartMeasure(UEngineWireSubsystem& Subsystem, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const TSharedRef<FCall>& Call);
} // namespace McpBudgetAllocate
