// Copyright (c) 2025 EngineWire Contributors
//
// manage_ai verify_nne_model: a neural network model asset (UNNEModelData) tried on every registered NNE runtime, or
// the ones named. A CPU or GPU runtime that can take the model makes an instance, gets concrete input shapes (each
// variable dimension set to batch), and runs it on the same inputs (input, repeated to fill, else a fixed ramp) runs
// times; RDG and NPU runtimes report only whether they can take it. Problems: no_runtime (none ran it), run_failed (a
// runtime that took the model could not run it), non_finite (NaN or infinity in an output), runtimes_disagree (two
// runtimes' outputs further apart than tolerance) and not_cooked (a runtime that runs it is left out of the model's
// target runtimes, so a packaged game has no data for it).

#if MCP_HAS_NNE // the NNE module is linked (EngineWireGameplayAI.Build.cs)

#include "Playtest/McpNne.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "HAL/PlatformTime.h"
#include "NNE.h"
#include "NNEModelData.h"
#include "NNERuntimeCPU.h"
#include "NNERuntimeGPU.h"
#include "NNERuntimeNPU.h"
#include "NNERuntimeRDG.h"
#include "Traversal/McpTraversal.h"

namespace McpPlaytest
{
bool HandleVerifyNneModel(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	using namespace UE::NNE;
	const FString Path = GetJsonStringField(Payload, TEXT("modelPath"));
	TObjectPtr<UNNEModelData> Model = Path.IsEmpty() ? nullptr : LoadObject<UNNEModelData>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!Model)
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("modelPath: %s is no NNE model data asset (import an .onnx file to make one)."), *Path), TEXT("NOT_AN_NNE_MODEL"));
		return true;
	}
	TArray<FString> Names = GetAllRuntimeNames();
	const TArray<TSharedPtr<FJsonValue>>* Asked = nullptr;
	if (Payload->TryGetArrayField(TEXT("runtimes"), Asked))
	{
		Names.Reset();
		for (const TSharedPtr<FJsonValue>& Each : *Asked)
		{
			Names.Add(Each->AsString());
		}
	}
	const uint32 Batch = static_cast<uint32>(FMath::Clamp(GetJsonNumberField(Payload, TEXT("batch"), 1.0), 1.0, 4096.0));
	const int32 Runs = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("runs"), 10.0)), 1, 1000);
	const double Tolerance = FMath::Max(GetJsonNumberField(Payload, TEXT("tolerance"), 1e-3), 0.0);
	TArray<float> Given;
	const TArray<TSharedPtr<FJsonValue>>* Input = nullptr;
	if (Payload->TryGetArrayField(TEXT("input"), Input))
	{
		for (const TSharedPtr<FJsonValue>& Each : *Input)
		{
			Given.Add(static_cast<float>(Each->AsNumber()));
		}
	}
	const TArrayView<const FString> Targets = Model->GetTargetRuntimes();
	TArray<FTry> Tries;
	for (const FString& Name : Names)
	{
		if (const TWeakInterfacePtr<INNERuntimeCPU> Cpu = GetRuntime<INNERuntimeCPU>(Name); Cpu.IsValid())
		{
			FTry& Try = Tries.AddDefaulted_GetRef();
			Try.Runtime = Name;
			Try.Kind = TEXT("cpu");
			Try.bTakes = Cpu->CanCreateModelCPU(Model) == EResultStatus::Ok;
			const TSharedPtr<IModelCPU> Made = Try.bTakes ? Cpu->CreateModelCPU(Model) : nullptr;
			const TSharedPtr<IModelInstanceCPU> Instance = Made ? Made->CreateModelInstanceCPU() : nullptr;
			Instance ? RunModel(*Instance, Batch, Given, Runs, Try) : void(Try.Error = Try.bTakes ? TEXT("no model instance was made") : FString());
		}
		if (const TWeakInterfacePtr<INNERuntimeGPU> Gpu = GetRuntime<INNERuntimeGPU>(Name); Gpu.IsValid())
		{
			FTry& Try = Tries.AddDefaulted_GetRef();
			Try.Runtime = Name;
			Try.Kind = TEXT("gpu");
			Try.bTakes = Gpu->CanCreateModelGPU(Model) == EResultStatus::Ok;
			const TSharedPtr<IModelGPU> Made = Try.bTakes ? Gpu->CreateModelGPU(Model) : nullptr;
			const TSharedPtr<IModelInstanceGPU> Instance = Made ? Made->CreateModelInstanceGPU() : nullptr;
			Instance ? RunModel(*Instance, Batch, Given, Runs, Try) : void(Try.Error = Try.bTakes ? TEXT("no model instance was made") : FString());
		}
		if (const TWeakInterfacePtr<INNERuntimeRDG> Rdg = GetRuntime<INNERuntimeRDG>(Name); Rdg.IsValid())
		{
			FTry& Try = Tries.AddDefaulted_GetRef();
			Try.Runtime = Name;
			Try.Kind = TEXT("rdg");
			Try.bTakes = Rdg->CanCreateModelRDG(Model) == EResultStatus::Ok;
		}
		if (const TWeakInterfacePtr<INNERuntimeNPU> Npu = GetRuntime<INNERuntimeNPU>(Name); Npu.IsValid())
		{
			FTry& Try = Tries.AddDefaulted_GetRef();
			Try.Runtime = Name;
			Try.Kind = TEXT("npu");
			Try.bTakes = Npu->CanCreateModelNPU(Model) == EResultStatus::Ok;
		}
	}
	TArray<TSharedPtr<FJsonValue>> Rows, Problems, Failed, NonFinite, Disagree, NotCooked;
	const FTry* Reference = nullptr;
	for (FTry& Try : Tries)
	{
		Try.Row->SetStringField(TEXT("runtime"), Try.Runtime);
		Try.Row->SetStringField(TEXT("kind"), Try.Kind);
		Try.Row->SetBoolField(TEXT("takesModel"), Try.bTakes);
		Try.Row->SetBoolField(TEXT("ran"), Try.bRan);
		if (Try.bRan)
		{
			Try.Row->SetNumberField(TEXT("msPerRun"), FMath::RoundToDouble(Try.Ms * 1000.0) / 1000.0);
			if (!Try.bFinite)
			{
				NonFinite.Add(MakeShared<FJsonValueObject>(Try.Row));
			}
			if (!Targets.IsEmpty() && !Targets.Contains(Try.Runtime))
			{
				NotCooked.Add(MakeShared<FJsonValueObject>(Try.Row));
			}
			// Against the first runtime that ran: the largest difference, relative to the output's size. Outputs of other
			// counts or lengths disagree outright: only the overlapping prefix used to be compared.
			const bool bShapesDiffer = Reference && (Try.Outputs.Num() != Reference->Outputs.Num() ||
				[&Try, Reference]() { for (int32 O = 0; O < Try.Outputs.Num(); ++O) if (Try.Outputs[O].Num() != Reference->Outputs[O].Num()) return true; return false; }());
			double Worst = 0.0;
			for (int32 O = 0; Reference && O < FMath::Min(Try.Outputs.Num(), Reference->Outputs.Num()); ++O)
			{
				for (int32 E = 0; E < FMath::Min(Try.Outputs[O].Num(), Reference->Outputs[O].Num()); ++E)
				{
					const double Gap = FMath::Abs(Try.Outputs[O][E] - Reference->Outputs[O][E]) / (1.0 + FMath::Abs(Reference->Outputs[O][E]));
					Worst = FMath::IsFinite(Gap) ? FMath::Max(Worst, Gap) : Worst;
				}
			}
			if (Reference)
			{
				Try.Row->SetStringField(TEXT("comparedWith"), Reference->Runtime);
				Try.Row->SetNumberField(TEXT("largestDifference"), Worst);
				Try.Row->SetBoolField(TEXT("outputShapesDiffer"), bShapesDiffer);
				if (Worst > Tolerance || bShapesDiffer)
				{
					Disagree.Add(MakeShared<FJsonValueObject>(Try.Row));
				}
			}
			Reference = Reference ? Reference : &Try;
		}
		else if (Try.bTakes && !Try.Error.IsEmpty())
		{
			Try.Row->SetStringField(TEXT("error"), Try.Error);
			Failed.Add(MakeShared<FJsonValueObject>(Try.Row));
		}
		Rows.Add(MakeShared<FJsonValueObject>(Try.Row));
	}
	if (!Reference)
	{
		Problems.Add(MakeShared<FJsonValueObject>(MakeShared<FJsonObject>()));
		Problems.Last()->AsObject()->SetStringField(TEXT("check"), TEXT("no_runtime"));
		Problems.Last()->AsObject()->SetStringField(TEXT("text"), FString::Printf(TEXT("No CPU or GPU runtime of %d registered ran the model: enable a runtime plugin (NNERuntimeORT) that takes its format."), Names.Num()));
	}
	McpTraversal::AddProblem(Problems, TEXT("run_failed"), TEXT("Runtimes that took the model but could not run it."), Failed);
	McpTraversal::AddProblem(Problems, TEXT("non_finite"), TEXT("Runtimes whose outputs hold NaN or infinity."), NonFinite);
	McpTraversal::AddProblem(Problems, TEXT("runtimes_disagree"), TEXT("Runtimes whose outputs differ from the first by more than tolerance."), Disagree);
	McpTraversal::AddProblem(Problems, TEXT("not_cooked"), TEXT("Runtimes that run the model in the editor but are not among its target runtimes, so a packaged game has no data for them."), NotCooked);
	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Result->SetArrayField(TEXT("problems"), Problems);
	Result->SetArrayField(TEXT("runtimes"), Rows);
	TArray<TSharedPtr<FJsonValue>> TargetValues;
	for (const FString& Each : Targets)
	{
		TargetValues.Add(MakeShared<FJsonValueString>(Each));
	}
	Result->SetArrayField(TEXT("targetRuntimes"), TargetValues);
	const int32 Ran = Tries.FilterByPredicate([](const FTry& T) { return T.bRan; }).Num();
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s: %d of %d runtimes ran it; %s."), *Model->GetName(), Ran, Names.Num(),
		Problems.IsEmpty() ? TEXT("no problems") : *FString::Printf(TEXT("%d kinds of problem"), Problems.Num())), Result);
	return true;
}
} // namespace McpPlaytest

#else // !MCP_HAS_NNE

#include "EngineWireSubsystem.h"
#include "Playtest/McpPlaytest.h"

namespace McpPlaytest
{
// This engine's NNE has none of the runtime interfaces verify_nne_model loads a model through (FeatureDetection.json
// NNE_API), so it cannot try a model here.
bool HandleVerifyNneModel(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Bridge.SendAutomationError(Socket, RequestId, TEXT("verify_nne_model needs UE 5.5 or later: it runs a model through NNE's CPU, GPU, RDG and NPU runtime interfaces, which this engine does not have. Nothing was run."), TEXT("UNSUPPORTED_VERSION"));
	return true;
}
} // namespace McpPlaytest

#endif // MCP_HAS_NNE
