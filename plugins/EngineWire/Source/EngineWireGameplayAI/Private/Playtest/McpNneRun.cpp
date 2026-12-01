// Copyright (c) 2025 EngineWire Contributors
//
// One run of an NNE model instance from CPU memory: concrete input shapes, inputs filled, outputs read back as floats.

#if MCP_HAS_NNE // the NNE module is linked (EngineWireGameplayAI.Build.cs)

#include "Playtest/McpNne.h"

#include "Dom/JsonValue.h"
#include "HAL/PlatformTime.h"
#include "NNETypes.h"

namespace McpPlaytest
{
namespace
{
template <typename T>
TArray<TSharedPtr<FJsonValue>> Dims(TConstArrayView<T> Data)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	for (const T Each : Data)
	{
		Out.Add(MakeShared<FJsonValueNumber>(static_cast<double>(Each)));
	}
	return Out;
}
} // namespace

void RunModel(UE::NNE::IModelInstanceRunSync& Instance, uint32 Batch, const TArray<float>& Given, int32 Runs, FTry& Try)
{
	using namespace UE::NNE;
	TArray<FTensorShape> Shapes;
	TArray<TSharedPtr<FJsonValue>> Inputs, Outputs;
	for (const FTensorDesc& Desc : Instance.GetInputTensorDescs())
	{
		TArray<uint32> Concrete;
		for (const int32 Dim : Desc.GetShape().GetData())
		{
			Concrete.Add(Dim < 0 ? Batch : static_cast<uint32>(Dim));
		}
		Shapes.Add(FTensorShape::Make(Concrete));
		const TSharedPtr<FJsonObject> Input = MakeShared<FJsonObject>();
		Input->SetStringField(TEXT("name"), Desc.GetName());
		Input->SetArrayField(TEXT("shape"), Dims<int32>(Desc.GetShape().GetData()));
		Input->SetNumberField(TEXT("bytesPerElement"), Desc.GetElementByteSize());
		Inputs.Add(MakeShared<FJsonValueObject>(Input));
	}
	Try.Row->SetArrayField(TEXT("inputs"), Inputs);
	if (Instance.SetInputTensorShapes(Shapes) != EResultStatus::Ok)
	{
		Try.Error = TEXT("the input shapes were refused");
		return;
	}
	// IREE's CPU session refuses bindings that do not start on a 64-byte boundary ("Input bindings memory need to be
	// aligned with 64 bytes"), which the default heap gives no promise of: the runtime took the model and failed every run.
	using FTensorBuffer = TArray<uint8, TAlignedHeapAllocator<64>>;
	TArray<FTensorBuffer> InBuffers, OutBuffers;
	TArray<FTensorBindingCPU> InBindings, OutBindings;
	const TConstArrayView<FTensorDesc> InDescs = Instance.GetInputTensorDescs();
	for (int32 I = 0; I < Shapes.Num(); ++I)
	{
		FTensorBuffer& Buffer = InBuffers.AddZeroed_GetRef();
		Buffer.SetNumZeroed(Shapes[I].Volume() * InDescs[I].GetElementByteSize());
		if (InDescs[I].GetDataType() == ENNETensorDataType::Float)
		{
			float* Values = reinterpret_cast<float*>(Buffer.GetData());
			for (uint64 E = 0; E < Shapes[I].Volume(); ++E)
			{
				Values[E] = Given.IsEmpty() ? 0.01f * static_cast<float>(E % 100) : Given[E % Given.Num()];
			}
		}
	}
	const TConstArrayView<FTensorDesc> OutDescs = Instance.GetOutputTensorDescs();
	// A runtime that has not inferred the output shapes yet gets buffers sized by the symbolic shape, batch for each
	// variable dimension.
	const TConstArrayView<FTensorShape> OutShapes = Instance.GetOutputTensorShapes();
	for (int32 O = 0; O < OutDescs.Num(); ++O)
	{
		uint64 Volume = 1;
		for (const int32 Dim : OutDescs[O].GetShape().GetData())
		{
			Volume *= Dim < 0 ? Batch : static_cast<uint32>(Dim);
		}
		Volume = OutShapes.IsValidIndex(O) ? OutShapes[O].Volume() : Volume;
		OutBuffers.AddZeroed_GetRef().SetNumZeroed(Volume * OutDescs[O].GetElementByteSize());
		const TSharedPtr<FJsonObject> Output = MakeShared<FJsonObject>();
		Output->SetStringField(TEXT("name"), OutDescs[O].GetName());
		Output->SetArrayField(TEXT("shape"), OutShapes.IsValidIndex(O) ? Dims<uint32>(OutShapes[O].GetData()) : Dims<int32>(OutDescs[O].GetShape().GetData()));
		Outputs.Add(MakeShared<FJsonValueObject>(Output));
	}
	for (FTensorBuffer& Buffer : InBuffers)
	{
		InBindings.Add({Buffer.GetData(), static_cast<uint64>(Buffer.Num())});
	}
	for (FTensorBuffer& Buffer : OutBuffers)
	{
		OutBindings.Add({Buffer.GetData(), static_cast<uint64>(Buffer.Num())});
	}
	const double Start = FPlatformTime::Seconds();
	for (int32 R = 0; R < Runs; ++R)
	{
		if (Instance.RunSync(InBindings, OutBindings) != EResultStatus::Ok)
		{
			Try.Error = TEXT("RunSync failed");
			return;
		}
	}
	Try.Ms = (FPlatformTime::Seconds() - Start) * 1000.0 / Runs;
	Try.bRan = true;
	for (int32 O = 0; O < OutDescs.Num(); ++O)
	{
		TArray<float>& Values = Try.Outputs.AddDefaulted_GetRef();
		if (OutDescs[O].GetDataType() == ENNETensorDataType::Float)
		{
			Values.Append(reinterpret_cast<const float*>(OutBuffers[O].GetData()), OutBuffers[O].Num() / sizeof(float));
		}
		// JSON has no NaN or infinity: such values show as null, counted in nonFinite, and stay out of min and max.
		double Low = TNumericLimits<double>::Max(), High = TNumericLimits<double>::Lowest();
		int32 NonFinite = 0;
		TArray<TSharedPtr<FJsonValue>> First;
		for (int32 E = 0; E < Values.Num(); ++E)
		{
			const bool bFinite = FMath::IsFinite(Values[E]);
			NonFinite += !bFinite;
			Low = bFinite ? FMath::Min(Low, static_cast<double>(Values[E])) : Low;
			High = bFinite ? FMath::Max(High, static_cast<double>(Values[E])) : High;
			if (E < 8)
			{
				First.Add(bFinite ? MakeShared<FJsonValueNumber>(Values[E]) : StaticCastSharedRef<FJsonValue>(MakeShared<FJsonValueNull>()));
			}
		}
		Try.bFinite &= NonFinite == 0;
		const TSharedPtr<FJsonObject> Output = Outputs[O]->AsObject();
		Output->SetArrayField(TEXT("first"), First);
		Output->SetNumberField(TEXT("nonFinite"), NonFinite);
		if (Low <= High)
		{
			Output->SetNumberField(TEXT("min"), Low);
			Output->SetNumberField(TEXT("max"), High);
		}
	}
	Try.Row->SetArrayField(TEXT("outputs"), Outputs);
}
} // namespace McpPlaytest

#endif // MCP_HAS_NNE
