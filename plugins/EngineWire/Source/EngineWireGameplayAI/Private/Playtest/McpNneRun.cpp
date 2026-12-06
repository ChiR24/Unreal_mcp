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
	// The tensors are allocated in the editor's memory: a large batch of a large model is refused, not run out of memory.
	constexpr uint64 MaxTensorBytes = 512ull << 20;
	uint64 InBytes = 0;
	for (int32 I = 0; I < Shapes.Num(); ++I)
	{
		InBytes += Shapes[I].Volume() * InDescs[I].GetElementByteSize();
	}
	if (InBytes > MaxTensorBytes)
	{
		Try.Error = FString::Printf(TEXT("the inputs at batch %u take %llu MB, over the %llu MB a check allocates: lower batch"), Batch, InBytes >> 20, MaxTensorBytes >> 20);
		return;
	}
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
		InBytes += Volume * OutDescs[O].GetElementByteSize();
		if (InBytes > MaxTensorBytes)
		{
			Try.Error = FString::Printf(TEXT("the inputs and outputs at batch %u take over the %llu MB a check allocates: lower batch"), Batch, MaxTensorBytes >> 20);
			return;
		}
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
		// Every numeric output read as floats: only Float ones were, so an integer or half output compared as empty.
		TArray<float>& Values = Try.Outputs.AddDefaulted_GetRef();
		const uint8* Bytes = OutBuffers[O].GetData();
		const auto Read = [&Values, Bytes, &OutBuffers, O](auto Sample)
		{
			using T = decltype(Sample);
			const int32 Count = static_cast<int32>(OutBuffers[O].Num() / sizeof(T));
			for (int32 E = 0; E < Count; ++E)
			{
				T Value;
				FMemory::Memcpy(&Value, Bytes + static_cast<int64>(E) * sizeof(T), sizeof(T));
				Values.Add(static_cast<float>(Value));
			}
		};
		switch (OutDescs[O].GetDataType())
		{
		case ENNETensorDataType::Float: Read(float()); break;
		case ENNETensorDataType::Double: Read(double()); break;
		case ENNETensorDataType::Half:
			for (int32 E = 0; E < static_cast<int32>(OutBuffers[O].Num() / sizeof(FFloat16)); ++E)
			{
				FFloat16 Half;
				FMemory::Memcpy(&Half, Bytes + static_cast<int64>(E) * sizeof(FFloat16), sizeof(FFloat16));
				Values.Add(Half.GetFloat());
			}
			break;
		case ENNETensorDataType::Int8: Read(int8()); break;
		case ENNETensorDataType::Int16: Read(int16()); break;
		case ENNETensorDataType::Int32: Read(int32()); break;
		case ENNETensorDataType::Int64: Read(int64()); break;
		case ENNETensorDataType::UInt8: case ENNETensorDataType::Boolean: Read(uint8()); break;
		case ENNETensorDataType::UInt16: Read(uint16()); break;
		case ENNETensorDataType::UInt32: Read(uint32()); break;
		case ENNETensorDataType::UInt64: Read(uint64()); break;
		default: break;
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
