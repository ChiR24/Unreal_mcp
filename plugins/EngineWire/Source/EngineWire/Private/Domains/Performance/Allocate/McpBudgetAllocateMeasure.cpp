// Copyright (c) 2025 EngineWire Contributors
//
// allocate_budgets with measure (McpBudgetAllocateCall.h): every drop's loss rendered on the views instead of modelled,
// image-driven as in Lindstrom and Turk's image-driven simplification. Every texture is set to LODBias 0 and every mesh
// to LOD 0 first, since a drop is the absolute LODBias or MinLOD a plan sets and its loss is counted from full detail;
// each view is then captured as the game shows it (a scene capture, final colour) twice, the second giving the
// renderer's own noise; then each texture drop (its LODBias, the resource rebuilt) and each mesh LOD drop (a MinLOD
// override on its components that follow the mesh's MinLOD, which the engine clamps each view's LOD to exactly as the
// mesh's; a component with its own override keeps it, as a plan leaves it) is set alone, every view captured, and set
// back to full detail. When the measure ends or is cancelled, every texture and component is put back as found. A drop's
// loss is the squared luminance error it adds over the views' pixels (8-bit scale, less the noise). The modelled loss
// misjudges what only a render shows: a shiny strap whose LOD bends its normals changes far more of the picture than a
// rough plank that loses as many triangles. A slot group's variant material is set on its components' slot the same way
// and its loss is the swap's (FSlotGroup::SwapLoss). One capture a frame on the core ticker, so the editor stays live; a
// cancel puts the drop back at the next frame.

#include "Domains/Performance/Allocate/McpBudgetAllocateCall.h"

#include "Components/StaticMeshComponent.h"
#include "Containers/Ticker.h"
#include "Domains/Inspect/View/McpInspectViewIds.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"

namespace McpBudgetAllocate
{
namespace
{
// A texture's drop, a mesh's LOD drop, or a slot group's variant material (At the group, Drop the candidate).
enum class EStep : uint8
{
	Texture,
	Mesh,
	Swap,
	Plan
};
struct FStep
{
	EStep Kind = EStep::Texture;
	int32 At = 0;
	int32 Drop = 0;
};

struct FRun
{
	TWeakObjectPtr<UEngineWireSubsystem> Self;
	FString RequestId;
	TSharedPtr<FMcpBridgeWebSocket> Socket;
	TSharedPtr<FCall> Call;
	TWeakObjectPtr<UWorld> World;
	FHeldComponents Components;
	TArray<TArray<float>> Base;                                           // per view: luminance at full detail
	TArray<double> Noise;                                                 // per view: a second full capture's error
	TArray<FStep> Steps;
	int32 Step = -2; // -2, -1: the two full captures
	int32 View = 0;
	double Started = 0.0;
	bool bCancelled = false;
};

TArray<float> Capture(FRun& Run, int32 View)
{
	const FView& Seer = Run.Call->Sight.Views[View];
	++Run.Call->Captures;
	const TArray<FLinearColor> Pixels = McpInspectHandlers::McpCapturePass(Run.World.Get(), Seer.Origin, Seer.Rotation, float(Seer.FovDegrees), Seer.Size, SCS_FinalColorLDR);
	TArray<float> Out;
	Out.Reserve(Pixels.Num());
	for (const FLinearColor& Pixel : Pixels)
	{
		Out.Add(255.f * FMath::Clamp(0.2126f * Pixel.R + 0.7152f * Pixel.G + 0.0722f * Pixel.B, 0.f, 1.f));
	}
	return Out;
}

double Error(const TArray<float>& A, const TArray<float>& B)
{
	double Sum = 0.0;
	for (int32 At = 0; At < A.Num() && At < B.Num(); ++At)
	{
		Sum += FMath::Square(double(A[At]) - B[At]);
	}
	return Sum;
}

// A step's drop set (bOn) or put back, for the captures only: render state, nothing recorded or marked unsaved.
void Set(FRun& Run, const FStep& Step, bool bOn)
{
	FProblem& Problem = Run.Call->Problem;
	if (Step.Kind == EStep::Plan)
	{
		SetPlan(Problem, Run.Call->Plans[Step.At], Run.Components, bOn);
	}
	else if (Step.Kind == EStep::Swap)
	{
		SetCandidate(Problem, Step.At, bOn ? Step.Drop : INDEX_NONE);
	}
	else if (Step.Kind == EStep::Texture)
	{
		SetTextureDrop(Problem, Step.At, bOn ? Step.Drop : 0);
		return;
	}
	else
	{
		SetMeshDrop(Problem, Run.Components, Step.At, bOn ? Step.Drop : 0);
	}
	if (UWorld* World = Run.World.Get())
	{
		World->SendAllEndOfFrameUpdates();
	}
}

void Finish(FRun& Run, const TCHAR* Code = nullptr, const FString& Why = FString())
{
	PutBack(Run.Call->Problem, Run.Components);
	if (UWorld* World = Run.World.Get())
	{
		World->SendAllEndOfFrameUpdates();
	}
	UEngineWireSubsystem* Self = Run.Self.Get();
	if (!Self)
	{
		return;
	}
	Self->ClearAutomationRequestCancellation(Run.RequestId);
	Run.Call->MeasureSeconds = FPlatformTime::Seconds() - Run.Started;
	Self->RunLatentReply(Run.RequestId, TEXT("system_control allocate_budgets"), [&]() {
		if (Code)
		{
			Self->SendAutomationError(Run.Socket, Run.RequestId, Why, Code);
			return;
		}
		Answer(*Self, Run.RequestId, Run.Socket, *Run.Call);
	});
}

// One capture; false once the run has answered.
bool Tick(FRun& Run)
{
	const int32 Views = Run.Call->Sight.Views.Num();
	const bool bStep = Run.Steps.IsValidIndex(Run.Step);
	if (!Run.Self.IsValid() || !Run.World.IsValid() || Run.bCancelled)
	{
		if (bStep && Run.View > 0)
		{
			Set(Run, Run.Steps[Run.Step], false);
		}
		Finish(Run, TEXT("CANCELLED"), TEXT("The measure was cancelled or the level closed; every texture and mesh is as it was."));
		return false;
	}
	if (Run.Step < 0)
	{
		const TArray<float> Frame = Capture(Run, Run.View);
		if (Run.Step == -2)
		{
			Run.Base.Add(Frame);
		}
		else
		{
			Run.Noise.Add(Error(Run.Base[Run.View], Frame));
		}
	}
	else if (bStep)
	{
		const FStep& Step = Run.Steps[Run.Step];
		if (Run.View == 0)
		{
			Set(Run, Step, true);
		}
		const double Added = FMath::Max(0.0, Error(Run.Base[Run.View], Capture(Run, Run.View)) - Run.Noise[Run.View]);
		FProblem& Problem = Run.Call->Problem;
		TArray<double>& Measured = Step.Kind == EStep::Plan ? Run.Call->Joint : Step.Kind == EStep::Swap ? Problem.Groups[Step.At].SwapLoss
			: Step.Kind == EStep::Mesh ? Problem.Meshes[Step.At].Measured : Problem.Textures[Step.At].Measured;
		Measured[Step.Kind == EStep::Plan ? Step.At : Step.Drop] += Added;
		if (Run.View == Views - 1)
		{
			Set(Run, Step, false);
		}
	}
	if (++Run.View < Views)
	{
		return true;
	}
	Run.View = 0;
	if (++Run.Step >= Run.Steps.Num())
	{
		// Every drop measured: the plans solved, and each that fits rendered whole before the answer.
		if (!Run.Call->bSolved)
		{
			KeepMonotone(Run.Call->Problem);
			SolvePlans(*Run.Call);
			for (const int32 Plan : PlansToRender(*Run.Call))
			{
				Run.Call->Joint[Plan] = 0.0;
				Run.Steps.Add({EStep::Plan, Plan, 0});
			}
			if (Run.Step < Run.Steps.Num())
			{
				return true;
			}
		}
		Finish(Run);
		return false;
	}
	if (UEngineWireSubsystem* Self = Run.Self.Get())
	{
		Self->SendProgressUpdate(Run.RequestId, 100.f * float(Run.Step + 2) / float(Run.Steps.Num() + 2), FString::Printf(TEXT("rendering drop %d of %d on %d views"), Run.Step + 1, Run.Steps.Num(), Views));
	}
	return true;
}
} // namespace

void StartMeasure(UEngineWireSubsystem& Subsystem, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const TSharedRef<FCall>& Call)
{
	const TSharedRef<FRun> Run = MakeShared<FRun>();
	Run->Self = &Subsystem;
	Run->RequestId = RequestId;
	Run->Socket = Socket;
	Run->Call = Call;
	FProblem& Problem = Call->Problem;
	TMap<const UStaticMesh*, int32> MeshAt;
	for (int32 At = 0; At < Problem.Meshes.Num(); ++At)
	{
		MeshAt.Add(Problem.Meshes[At].Mesh.Get(), At);
	}
	Run->World = Call->World;
	for (TActorIterator<AActor> It(Call->World.Get()); It; ++It)
	{
		TInlineComponentArray<UStaticMeshComponent*> Meshes(*It);
		for (UStaticMeshComponent* Component : Meshes)
		{
			// One with its own MinLOD override draws at it whatever the mesh's MinLOD: no plan moves it, nor does a step.
			const int32* At = Component->bOverrideMinLOD ? nullptr : MeshAt.Find(Component->GetStaticMesh());
			if (At)
			{
				Run->Components.FindOrAdd(*At).Add({Component, Component->bOverrideMinLOD != 0, Component->MinLOD});
			}
		}
	}
	// Every drop of every asset, each measured alone from full detail, which the two first captures render.
	SetFullDetail(Problem, Run->Components);
	if (UWorld* World = Call->World.Get())
	{
		World->SendAllEndOfFrameUpdates();
	}
	for (int32 At = 0; At < Problem.Textures.Num(); ++At)
	{
		Problem.Textures[At].Measured.Init(0.0, MaxDrop(Problem.Textures[At]) + 1);
		for (int32 Drop = 1; Drop <= MaxDrop(Problem.Textures[At]); ++Drop)
		{
			Run->Steps.Add({EStep::Texture, At, Drop});
		}
	}
	for (int32 At = 0; At < Problem.Meshes.Num(); ++At)
	{
		Problem.Meshes[At].Measured.Init(0.0, MeshMaxDrop(Problem.Meshes[At]) + 1);
		for (int32 Drop = 1; Drop <= MeshMaxDrop(Problem.Meshes[At]); ++Drop)
		{
			Run->Steps.Add({EStep::Mesh, At, Drop});
		}
	}
	for (int32 At = 0; At < Problem.Groups.Num(); ++At)
	{
		for (int32 Candidate = 1; Candidate < Problem.Groups[At].Candidates.Num(); ++Candidate)
		{
			Run->Steps.Add({EStep::Swap, At, Candidate});
		}
	}
	Run->Started = FPlatformTime::Seconds();
	Subsystem.RegisterAutomationRequestCancellation(RequestId, [Weak = TWeakPtr<FRun>(Run)]() {
		if (const TSharedPtr<FRun> Pinned = Weak.Pin())
		{
			Pinned->bCancelled = true;
		}
	});
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Run](float) { return Tick(*Run); }));
}
} // namespace McpBudgetAllocate
