// Copyright (c) 2025 EngineWire Contributors
//
// system_control allocate_budgets (McpBudgetAllocate.h): the request read, the budgets resolved (request, else
// manifest), the views gathered and the level's textures and meshes with them; then the answer at once
// (McpBudgetAllocateAnswer.cpp), or after rendering every drop's loss on the views (McpBudgetAllocateMeasure.cpp).

#include "Domains/Performance/Allocate/McpBudgetAllocateCall.h"

#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "EngineWireSubsystem.h"
#include "Foundation/Budget/McpBudgetManifest.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"

namespace McpBudgetAllocate
{
namespace
{
// A budget in MB: the request's, else the manifest's; Source says which.
double BudgetOf(const TSharedPtr<FJsonObject>& Payload, const McpBudgetManifest::FResolved& Budgets, const TCHAR* Key, FString& Source)
{
	double Value = 0.0;
	if (Payload->TryGetNumberField(Key, Value))
	{
		Source = TEXT("request");
		return Value;
	}
	const McpBudgetManifest::FValue* Set = Budgets.Find(Key);
	Source = Set ? Set->Source : FString();
	return Set ? Set->Value : 0.0;
}
} // namespace

bool Prepare(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, FCall& Call)
{
	McpBudgetManifest::FResolved Budgets;
	FString Code, Message;
	if (!McpBudgetManifest::ResolveForRequest(Payload, Budgets, Code, Message))
	{
		Subsystem.SendAutomationError(Socket, RequestId, Message, Code);
		return false;
	}
	const double TextureMB = Call.TextureMB = BudgetOf(Payload, Budgets, TEXT("textureMemoryMB"), Call.TextureSource);
	const double MeshMB = Call.MeshMB = BudgetOf(Payload, Budgets, TEXT("meshMemoryMB"), Call.MeshSource);
	const double AssetMB = Call.AssetMB = BudgetOf(Payload, Budgets, TEXT("assetMemoryMB"), Call.AssetSource);
	if (!Payload->TryGetNumberField(TEXT("texelsPerMetre"), Call.Texels))
	{
		const McpBudgetManifest::FValue* Density = Budgets.Find(TEXT("texelsPerMetre"));
		Call.Texels = Density ? Density->Value : 0.0;
	}
	Payload->TryGetNumberField(TEXT("trianglesPerMetre"), Call.Detail);
	Payload->TryGetBoolField(TEXT("apply"), Call.bApply);
	Payload->TryGetBoolField(TEXT("measure"), Call.bMeasure);
	Payload->TryGetStringField(TEXT("strategy"), Call.Strategy);
	Payload->TryGetNumberField(TEXT("limit"), Call.Limit);
	FString TriangleSource, DrawSource, FrameSource;
	const double TrianglesPerView = BudgetOf(Payload, Budgets, TEXT("maxTrianglesPerView"), TriangleSource);
	const double DrawCallsPerView = BudgetOf(Payload, Budgets, TEXT("maxDrawCallsPerView"), DrawSource);
	FFrameModel Frame;
	const TSharedPtr<FJsonObject>* Model = nullptr;
	if (Payload->TryGetObjectField(TEXT("frameModel"), Model))
	{
		double PerMillion = 0.0, PerThousand = 0.0;
		(*Model)->TryGetNumberField(TEXT("baseMs"), Frame.BaseMs);
		(*Model)->TryGetNumberField(TEXT("msPerMillionTriangles"), PerMillion);
		(*Model)->TryGetNumberField(TEXT("msPerThousandDraws"), PerThousand);
		Frame.MsPerTriangle = PerMillion / 1e6;
		Frame.MsPerDraw = PerThousand / 1e3;
	}
	const double FrameMs = Model ? BudgetOf(Payload, Budgets, TEXT("frameTimeMs"), FrameSource) : 0.0;
	if (TextureMB <= 0.0 && MeshMB <= 0.0 && AssetMB <= 0.0 && TrianglesPerView <= 0.0 && DrawCallsPerView <= 0.0 && FrameMs <= 0.0)
	{
		Subsystem.SendAutomationError(Socket, RequestId, TEXT("No budget to fit: set textureMemoryMB, meshMemoryMB, assetMemoryMB, maxTrianglesPerView or maxDrawCallsPerView in the budget manifest (set_budgets) or send one, or send a frameModel for frameTimeMs."), TEXT("NOT_BUDGETED"));
		return false;
	}
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	if (!World || (GEditor && GEditor->PlayWorld))
	{
		Subsystem.SendAutomationError(Socket, RequestId, TEXT("allocate_budgets edits the editor's level: load one, and stop Play first."), TEXT("NO_WORLD"));
		return false;
	}
	Call.World = World;
	FSight& Sight = Call.Sight;
	const TArray<FView>& Views = Sight.Views;
	if (!GatherViews(World, Payload, Sight, Call.ViewSource, Message))
	{
		Subsystem.SendAutomationError(Socket, RequestId, Message, TEXT("INVALID_ARGUMENT"));
		return false;
	}
	FProblem& Problem = Call.Problem;
	int32& NotBuilt = Call.NotBuilt;
	Gather(World, Sight, Problem, NotBuilt);
	GatherMeshes(World, Sight, Problem.Meshes);
	if (Problem.Textures.IsEmpty() && Problem.Meshes.IsEmpty())
	{
		Subsystem.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No texture or mesh the level's static meshes draw has data built for this platform (%d textures without; an editor running without rendering builds none)."), NotBuilt), TEXT("NOT_MEASURED"));
		return false;
	}
	if ((TrianglesPerView > 0.0 || DrawCallsPerView > 0.0 || FrameMs > 0.0) && Views.IsEmpty())
	{
		Subsystem.SendAutomationError(Socket, RequestId, TEXT("Per-view budgets need views: the level has no camera or player start; send views."), TEXT("NO_VIEWS"));
		return false;
	}
	Problem.TextureBudget = TextureMB * BytesPerMB;
	Problem.MeshBudget = MeshMB * BytesPerMB;
	Problem.AssetBudget = AssetMB * BytesPerMB;
	for (const FView& View : Views)
	{
		Problem.Views.Add(View.Name);
	}
	Problem.TrianglesPerView = Call.TrianglesPerView = TrianglesPerView;
	Problem.DrawCallsPerView = Call.DrawCallsPerView = DrawCallsPerView;
	Problem.FrameMs = Call.FrameMs = FrameMs;
	Problem.Frame = Frame;
	// With views, each use wants what they see; without, the density targets.
	Problem.TexelTarget = Views.IsEmpty() ? TargetOf(Problem.Textures, Call.Texels) : 0.0;
	Problem.MeshTarget = Views.IsEmpty() ? MeshTargetOf(Problem.Meshes, Call.Detail) : 0.0;
	if (Call.bMeasure && Views.IsEmpty())
	{
		Subsystem.SendAutomationError(Socket, RequestId, TEXT("measure renders the views: the level has no camera or player start; send views."), TEXT("NO_VIEWS"));
		return false;
	}
	// Variant materials come with measure: a swap's loss is only known rendered.
	bool bVariants = Call.bMeasure;
	int32 MaxVariants = 3;
	Payload->TryGetBoolField(TEXT("variants"), bVariants);
	Payload->TryGetNumberField(TEXT("maxVariants"), MaxVariants);
	if (bVariants && !Call.bMeasure)
	{
		Subsystem.SendAutomationError(Socket, RequestId, TEXT("variants swap slot materials, and what a swap changes is only known rendered: send measure: true too."), TEXT("NEEDS_MEASURE"));
		return false;
	}
	if (bVariants)
	{
		AddVariants(Sight, Problem, FMath::Clamp(MaxVariants, 1, 8));
	}
	return true;
}

bool Handle(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const TSharedRef<FCall> Call = MakeShared<FCall>();
	if (!Prepare(Subsystem, RequestId, Payload, Socket, *Call))
	{
		return true;
	}
	if (Call->bMeasure)
	{
		StartMeasure(Subsystem, RequestId, Socket, Call);
		return true;
	}
	Answer(Subsystem, RequestId, Socket, *Call);
	return true;
}
} // namespace McpBudgetAllocate
