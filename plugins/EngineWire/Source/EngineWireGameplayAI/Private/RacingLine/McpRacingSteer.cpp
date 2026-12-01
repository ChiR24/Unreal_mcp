// Copyright (c) 2025 EngineWire Contributors
//
// A Chaos vehicle shapes its steering input before the wheels see it (FVehicleInputRateConfig::CalcControlFunction on
// SteeringInputRate): linear, squared (the engine's default for steering) or a user curve of the input's size. A driver
// that asks for a share of lock must undo that shaping, and a measurement of what the steering does must be taken against
// the shaped input; read here by reflection, as the GameplayAI pack links no vehicle module.

#include "RacingLine/McpRacingTrack.h"

#include "Curves/CurveFloat.h"
#include "UObject/UnrealType.h"

namespace McpRacingSteer
{
FShape Read(const UObject* Movement)
{
	FShape Out;
	const FStructProperty* Rate = Movement ? FindFProperty<FStructProperty>(Movement->GetClass(), TEXT("SteeringInputRate")) : nullptr;
	if (!Rate)
	{
		return Out;
	}
	const void* Config = Rate->ContainerPtrToValuePtr<void>(Movement);
	if (const FEnumProperty* Function = FindFProperty<FEnumProperty>(Rate->Struct, TEXT("InputCurveFunction")))
	{
		Out.Function = static_cast<uint8>(Function->GetUnderlyingProperty()->GetSignedIntPropertyValue(Function->ContainerPtrToValuePtr<void>(Config)));
	}
	else if (const FByteProperty* Byte = FindFProperty<FByteProperty>(Rate->Struct, TEXT("InputCurveFunction")))
	{
		Out.Function = Byte->GetPropertyValue_InContainer(Config);
	}
	const FStructProperty* User = FindFProperty<FStructProperty>(Rate->Struct, TEXT("UserCurve"));
	if (User && User->Struct == FRuntimeFloatCurve::StaticStruct())
	{
		Out.Curve = User->ContainerPtrToValuePtr<FRuntimeFloatCurve>(Config)->GetRichCurveConst();
	}
	return Out;
}

double FShape::Apply(double Input) const
{
	const double Size = FMath::Abs(Input);
	double Shaped = Size;
	if (Function == 1)
	{
		Shaped = Size * Size;
	}
	else if (Function == 2 && Curve && !Curve->IsEmpty())
	{
		Shaped = FMath::Clamp(static_cast<double>(Curve->Eval(static_cast<float>(Size))), 0.0, 1.0);
	}
	return Input < 0.0 ? -Shaped : Shaped;
}

FString FShape::Name() const
{
	return Function == 1 ? TEXT("squared") : Function == 2 && Curve && !Curve->IsEmpty() ? TEXT("curve") : TEXT("linear");
}

TArray<double> Inverse(const FShape& Shape, int32 Steps)
{
	// The least input whose shaped value reaches each k / Steps, between the two inputs of a fine sweep that straddle it.
	constexpr int32 Fine = 2000;
	TArray<double> Out;
	int32 At = 0;
	for (int32 K = 0; K <= Steps; ++K)
	{
		const double Want = static_cast<double>(K) / Steps;
		while (At < Fine && Shape.Apply(static_cast<double>(At + 1) / Fine) < Want)
		{
			++At;
		}
		const double Low = static_cast<double>(At) / Fine, High = static_cast<double>(FMath::Min(At + 1, Fine)) / Fine;
		const double ShapedLow = Shape.Apply(Low), ShapedHigh = Shape.Apply(High);
		Out.Add(ShapedHigh > ShapedLow ? FMath::Lerp(Low, High, FMath::Clamp((Want - ShapedLow) / (ShapedHigh - ShapedLow), 0.0, 1.0)) : Low);
	}
	return Out;
}
} // namespace McpRacingSteer
