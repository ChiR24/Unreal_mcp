// Copyright (c) 2025 EngineWire Contributors
//
// verify_customizable_object's run: the object compiled (the compiler's errors and warnings caught from the log), its
// enum and bool parameters read as choices, and the planned instances generated one after another on the editor's
// ticker, each measured (triangles, vertices, bones, materials, time) once Mutable reports it done.

#include "Mutable/McpMutable.h"

#if MCP_HAS_MUTABLE
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/OutputDeviceRedirector.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Materials/MaterialInterface.h"
#include "Mutable/McpMutableCompileLog.h"
#include "MuCO/CustomizableObject.h"
#include "MuCO/CustomizableObjectInstance.h"
#include "MuCO/CustomizableObjectParameterTypeDefinitions.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "UObject/StrongObjectPtr.h"

namespace McpMutable
{
namespace
{
FString Name(EUpdateResult Result)
{
	switch (Result)
	{
	case EUpdateResult::Success: return TEXT("Success");
	case EUpdateResult::Warning: return TEXT("Warning");
	case EUpdateResult::ErrorOptimized: return TEXT("ErrorOptimized");
	case EUpdateResult::ErrorReplaced: return TEXT("ErrorReplaced");
	case EUpdateResult::ErrorDiscarded: return TEXT("ErrorDiscarded");
	case EUpdateResult::Error16BitBoneIndex: return TEXT("Error16BitBoneIndex");
	case EUpdateResult::ErrorUncompiled: return TEXT("ErrorUncompiled");
	default: return TEXT("Error");
	}
}

class FSweep : public TSharedFromThis<FSweep>
{
public:
	TWeakObjectPtr<UEngineWireSubsystem> Bridge;
	FString RequestId;
	TSharedPtr<FMcpBridgeWebSocket> Socket;
	TStrongObjectPtr<UCustomizableObject> Object;
	TArray<FChoice> Choices;
	TArray<FString> Unswept, Errors, Warnings;
	TArray<TArray<int32>> Plan;
	TArray<FOutcome> Outcomes;
	FBudget Budget;
	int32 Pairs = 0, Covered = 0;
	double Deadline = 0.0, Started = 0.0;
	bool bWaiting = false;
	TSharedPtr<FJsonObject> Extra;
	TStrongObjectPtr<UCustomizableObjectInstance> Instance;

	void Start()
	{
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Self = AsShared()](float) { return Self->Tick(); }));
	}

private:
	bool Tick()
	{
		if (FPlatformTime::Seconds() > Deadline || Outcomes.Num() == Plan.Num())
		{
			Finish(Outcomes.Num() < Plan.Num());
			return false;
		}
		if (!bWaiting)
		{
			Launch(Plan[Outcomes.Num()]);
		}
		return true;
	}

	void Launch(const TArray<int32>& Picks)
	{
		Instance.Reset(NewObject<UCustomizableObjectInstance>(GetTransientPackage()));
		Instance->SetObject(Object.Get());
		for (int32 Choice = 0; Choice < Choices.Num(); ++Choice)
		{
			if (Choices[Choice].bBool)
			{
				Instance->SetBoolParameterSelectedOption(Choices[Choice].Name, Picks[Choice] == 1);
			}
			else
			{
				Instance->SetIntParameterSelectedOption(Choices[Choice].Name, Choices[Choice].Options[Picks[Choice]]);
			}
		}
		bWaiting = true;
		Started = FPlatformTime::Seconds();
		FInstanceUpdateNativeDelegate Done;
		Done.AddSP(this, &FSweep::Updated);
		Instance->UpdateSkeletalMeshAsyncResult(Done, true, true);
	}

	void Updated(const FUpdateContext& Context)
	{
		FOutcome& Outcome = Outcomes.AddDefaulted_GetRef();
		Outcome.Picks = Plan[Outcomes.Num() - 1];
		Outcome.Result = Name(Context.UpdateResult);
		Outcome.Milliseconds = 1000.0 * (FPlatformTime::Seconds() - Started);
		TArray<FString> Looks;
		for (const FName& Component : Instance->GetComponentNames())
		{
			const USkeletalMesh* Mesh = Instance->GetComponentMeshSkeletalMesh(Component);
			const FSkeletalMeshRenderData* Render = Mesh ? Mesh->GetResourceForRendering() : nullptr;
			const FSkeletalMeshLODRenderData* Lod = Render && !Render->LODRenderData.IsEmpty() ? &Render->LODRenderData[0] : nullptr;
			TArray<FString> Drawn;
			for (const FSkeletalMaterial& Material : Mesh ? Mesh->GetMaterials() : TArray<FSkeletalMaterial>())
			{
				Drawn.Add(GetPathNameSafe(Material.MaterialInterface));
			}
			for (const UMaterialInterface* Override : Instance->GetSkeletalMeshComponentOverrideMaterials(Component))
			{
				Drawn.Add(GetPathNameSafe(Override));
			}
			Drawn.Add(GetPathNameSafe(Mesh ? Mesh->GetOverlayMaterial() : nullptr));
			const int32 Triangles = Lod ? static_cast<int32>(Lod->GetTotalFaces()) : 0, Vertices = Lod ? static_cast<int32>(Lod->GetNumVertices()) : 0;
			Outcome.Triangles += Triangles;
			Outcome.Vertices += Vertices;
			Outcome.Bones = FMath::Max(Outcome.Bones, Mesh ? Mesh->GetRefSkeleton().GetRawBoneNum() : 0);
			Outcome.Materials += Mesh ? Mesh->GetMaterials().Num() : 0;
			Looks.Add(FString::Printf(TEXT("%s: %d/%d [%s]"), *Component.ToString(), Triangles, Vertices, *FString::Join(Drawn, TEXT(","))));
		}
		Outcome.Look = FString::Join(Looks, TEXT("; "));
		bWaiting = false;
	}

	void Finish(bool bTimedOut)
	{
		UEngineWireSubsystem* Live = Bridge.Get();
		if (!Live)
		{
			return;
		}
		if (bTimedOut)
		{
			Warnings.Add(FString::Printf(TEXT("Stopped after %d of %d instances: the time ran out (timeoutSeconds)."), Outcomes.Num(), Plan.Num()));
		}
		const TSharedPtr<FJsonObject> Result = Judge(Choices, Outcomes, Budget, Errors, Warnings, Unswept, Pairs, Covered);
		Result->SetStringField(TEXT("objectPath"), Object->GetPathName());
		if (Extra)
		{
			for (const auto& Field : Extra->Values)
			{
				Result->SetField(Field.Key, Field.Value);
			}
		}
		Live->SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s: %d instances of %d choices; %s."), *Object->GetName(), Outcomes.Num(), Choices.Num(),
			*Result->GetStringField(TEXT("verdict"))), Result);
		Instance.Reset();
	}
};
} // namespace

bool Compile(UCustomizableObject& Object, TArray<FString>& OutErrors, TArray<FString>& OutWarnings)
{
	FMutableCompileLog Log;
	GLog->AddOutputDevice(&Log);
	bool bFinished = false, bFailed = false, bErrors = false;
	FCompileParams Params;
	Params.bAsync = false;
	Params.bSkipIfCompiled = false;
	Params.bSkipIfNotOutOfDate = false;
	Params.CallbackNative.BindLambda([&](const FCompileCallbackParams& Result)
	{
		bFinished = true;
		bFailed = Result.bRequestFailed;
		bErrors = Result.bErrors;
	});
	Object.Compile(Params);
	// Lines another device's redirector still holds from the compiler's threads are delivered before the device goes.
	GLog->FlushThreadedLogs();
	GLog->RemoveOutputDevice(&Log);
	Log.Take(OutErrors, OutWarnings);
	if ((bFailed || bErrors || !bFinished) && OutErrors.IsEmpty())
	{
		OutErrors.Add(bFinished ? TEXT("The compiler reported errors (see the Mutable message log).") : TEXT("The compile did not finish."));
	}
	return OutErrors.IsEmpty();
}

void StartSweep(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, UCustomizableObject& Object,
	const TSharedPtr<FJsonObject>& Extra)
{
	const TSharedRef<FSweep> Sweep = MakeShared<FSweep>();
	Sweep->Bridge = &Bridge;
	Sweep->RequestId = RequestId;
	Sweep->Socket = Socket;
	Sweep->Object.Reset(&Object);
	Sweep->Extra = Extra;
	Sweep->Budget.MaxTriangles = static_cast<int32>(GetJsonNumberField(Payload, TEXT("maxTriangles"), 0.0));
	Sweep->Budget.MaxBones = static_cast<int32>(GetJsonNumberField(Payload, TEXT("maxBones"), 0.0));
	Sweep->Budget.MaxMaterials = static_cast<int32>(GetJsonNumberField(Payload, TEXT("maxMaterials"), 0.0));
	Sweep->Budget.SlowMs = GetJsonNumberField(Payload, TEXT("slowMs"), 2000.0);
	Sweep->Deadline = FPlatformTime::Seconds() + FMath::Clamp(GetJsonNumberField(Payload, TEXT("timeoutSeconds"), 120.0), 5.0, 1800.0);
	Compile(Object, Sweep->Errors, Sweep->Warnings);
	for (int32 Index = 0; Index < Object.GetParameterCount() && Sweep->Errors.IsEmpty(); ++Index)
	{
		const FString& Name = Object.GetParameterName(Index);
		const EMutableParameterType Type = Object.GetParameterTypeByName(Name);
		FChoice Choice;
		Choice.Name = Name;
		if (Type == EMutableParameterType::Bool && !Object.IsParameterMultidimensional(Name))
		{
			Choice.bBool = true;
			Choice.Options = {TEXT("false"), TEXT("true")};
			Choice.Default = Object.GetBoolParameterDefaultValue(Name) ? 1 : 0;
		}
		else if (Type == EMutableParameterType::Int && !Object.IsParameterMultidimensional(Name))
		{
			for (int32 Value = 0; Value < Object.GetEnumParameterNumValues(Name); ++Value)
			{
				Choice.Options.Add(Object.GetEnumParameterValue(Name, Value));
			}
			Choice.Default = Object.GetEnumParameterDefaultValue(Name);
		}
		if (Choice.Options.IsEmpty())
		{
			Sweep->Unswept.Add(Name);
			continue;
		}
		Sweep->Choices.Add(MoveTemp(Choice));
	}
	if (Sweep->Errors.IsEmpty())
	{
		Sweep->Plan = PlanSweep(Sweep->Choices, FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("maxInstances"), 64.0)), 1, 1024), Sweep->Pairs, Sweep->Covered);
	}
	Sweep->Start();
}
} // namespace McpMutable
#endif
