// Copyright (c) 2025 EngineWire Contributors
//
// How the owning client's inputs reach the server, read as the engine scales them (UE 5.8 NetworkPhysicsComponent.cpp):
// - Inputs per packet: a game starts with RedundantInputs + 1. With dynamic input replication scaling the server adds
//   one after an input went missing while later ones had arrived (at most once per IncreaseTimeInterval, capped at
//   MaxInputsPercent of a second of physics ticks and at 16), and drops one after DecreaseTimeInterval without a missing
//   input, down to MinInputs (or the running average of its past counts, once that is higher).
// - The client's buffer (how far ahead of the server it runs besides the delay): np2.TickOffsetBufferTime, unless the
//   server's dynamic input buffer scaling is on, which raises it each tick the buffer runs empty and lowers it while
//   the buffer stays full, between MinBufferTime (at least one tick) and MaxBufferTime (at least two ticks above), and
//   sets it on the client's player controller in place of the console variable.
// An actor's UNetworkPhysicsSettingsComponent can override RedundantInputs and DynamicInputBufferScalingEnabled (from
// 5.7 through its settings data asset, before that on the component itself); both are read by reflection.

#include "LagComp/McpLagComp.h"

#include "Components/ActorComponent.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "UObject/UnrealType.h"

namespace McpLagComp
{
namespace
{
const IConsoleVariable* Cvar(const TCHAR* Name) { return IConsoleManager::Get().FindConsoleVariable(Name); }

double CvarNumber(const TCHAR* Name, double Default)
{
	const IConsoleVariable* Found = Cvar(Name);
	return Found ? Found->GetFloat() : Default;
}

int32 Ticks(double Ms, double StepMs) { return StepMs > 0.0 ? FMath::CeilToInt(Ms / StepMs) : 0; }

// The scaling's range for a starting input count and whether the buffer scales (the console variables give the rest).
void Scale(int32 Start, bool bDynamicBuffer, double StepMs, FDelivery& Out)
{
	Out.InputsStart = FMath::Clamp(Start, 1, 16);
	const IConsoleVariable* Dynamic = Cvar(TEXT("np2.Resim.DynamicInputReplicationScaling.Enabled"));
	Out.bDynamicInputs = Dynamic && Dynamic->GetBool() && Cvar(TEXT("np2.Resim.DynamicInputReplicationScaling.MinInputs"));
	if (Out.bDynamicInputs)
	{
		Out.Inputs = FMath::Clamp(static_cast<int32>(CvarNumber(TEXT("np2.Resim.DynamicInputReplicationScaling.MinInputs"), 2.0)), 1, 16);
		const double Percent = CvarNumber(TEXT("np2.Resim.DynamicInputReplicationScaling.MaxInputsPercent"), 0.1);
		// In float, as the engine divides (in double 0.1 / 0.02 is a hair over 5, which would round up to 6).
		const int32 Max = StepMs > 0.0 ? FMath::CeilToInt32(static_cast<float>(Percent) / static_cast<float>(StepMs / 1000.0)) : Out.InputsStart;
		Out.InputsMax = FMath::Max(Out.Inputs, FMath::Min(16, Max));
	}
	else
	{
		Out.Inputs = Out.InputsMax = Out.InputsStart;
	}
	Out.bDynamicBuffer = bDynamicBuffer;
	if (bDynamicBuffer)
	{
		Out.BufferMs = FMath::Max(CvarNumber(TEXT("np2.Resim.DynamicInputBufferScaling.MinBufferTime"), 30.0), StepMs);
		Out.BufferMaxMs = FMath::Max(CvarNumber(TEXT("np2.Resim.DynamicInputBufferScaling.MaxBufferTime"), 90.0), Out.BufferMs + 2.0 * StepMs);
	}
	else
	{
		Out.BufferMs = Out.BufferMaxMs = CvarNumber(TEXT("np2.TickOffsetBufferTime"), 0.0);
	}
}

const void* StructIn(const UStruct* Owner, const void* Value, const TCHAR* Name, const UStruct*& OutStruct)
{
	const FStructProperty* Field = Owner ? CastField<FStructProperty>(Owner->FindPropertyByName(Name)) : nullptr;
	OutStruct = Field ? Field->Struct : nullptr;
	return Field ? Field->ContainerPtrToValuePtr<void>(Value) : nullptr;
}

bool BoolIn(const UStruct* Owner, const void* Value, const TCHAR* Name, bool& Out)
{
	const FBoolProperty* Field = CastField<FBoolProperty>(Owner->FindPropertyByName(Name));
	if (Field)
	{
		Out = Field->GetPropertyValue_InContainer(Value);
	}
	return Field != nullptr;
}

bool IntIn(const UStruct* Owner, const void* Value, const TCHAR* Name, int32& Out)
{
	const FNumericProperty* Field = CastField<FNumericProperty>(Owner->FindPropertyByName(Name));
	if (Field && Field->IsInteger())
	{
		Out = static_cast<int32>(Field->GetSignedIntPropertyValue(Field->ContainerPtrToValuePtr<void>(Value)));
	}
	return Field && Field->IsInteger();
}

// The FNetworkPhysicsSettingsNetworkPhysicsComponent an actor's settings component uses. From 5.7 that is its data
// asset's (no asset: the defaults, so nothing is overridden; the old fields on the component are deprecated and
// unread), before that the component's own.
const void* ComponentSettings(const UActorComponent& Component, const UStruct*& OutStruct)
{
	const UClass* Class = Component.GetClass();
	if (const FObjectPropertyBase* Asset = CastField<FObjectPropertyBase>(Class->FindPropertyByName(TEXT("SettingsDataAsset"))))
	{
		const UObject* Data = Asset->GetObjectPropertyValue_InContainer(&Component);
		const UStruct* SettingsStruct = nullptr;
		const void* Settings = Data ? StructIn(Data->GetClass(), Data, TEXT("Settings"), SettingsStruct) : nullptr;
		return Settings ? StructIn(SettingsStruct, Settings, TEXT("NetworkPhysicsComponentSettings"), OutStruct) : nullptr;
	}
	return StructIn(Class, &Component, TEXT("NetworkPhysicsComponentSettings"), OutStruct);
}
} // namespace

bool ReadDelivery(double StepMs, FDelivery& Out)
{
	const IConsoleVariable* Redundant = Cvar(TEXT("np2.Resim.RedundantInputs"));
	if (!Redundant || !Cvar(TEXT("np2.TickOffsetBufferTime")))
	{
		return false;
	}
	const IConsoleVariable* Buffer = Cvar(TEXT("np2.Resim.DynamicInputBufferScaling.Enabled"));
	Scale(Redundant->GetInt() + 1, Buffer && Buffer->GetBool(), StepMs, Out);
	return true;
}

bool ReadActorDelivery(const AActor& Actor, const FString& Name, const FDelivery& Project, double StepMs, FDelivery& Out)
{
	for (const UActorComponent* Component : Actor.GetComponents())
	{
		if (!Component || Component->GetClass()->GetName() != TEXT("NetworkPhysicsSettingsComponent"))
		{
			continue;
		}
		const UStruct* Struct = nullptr;
		const void* Settings = ComponentSettings(*Component, Struct);
		if (!Settings)
		{
			return false;
		}
		Out = FDelivery();
		Out.Actor = Name;
		int32 Start = Project.InputsStart;
		bool bOverride = false, bBuffer = Project.bDynamicBuffer;
		int32 Redundant = 0;
		if (BoolIn(Struct, Settings, TEXT("bOverrideRedundantInputs"), bOverride) && bOverride && IntIn(Struct, Settings, TEXT("RedundantInputs"), Redundant))
		{
			Start = Redundant + 1;
			Out.Overrides.Add(FString::Printf(TEXT("RedundantInputs %d"), Redundant));
		}
		bool bBufferOverride = false;
		if (BoolIn(Struct, Settings, TEXT("bOverrideDynamicInputBufferScalingEnabled"), bBufferOverride) && bBufferOverride
			&& BoolIn(Struct, Settings, TEXT("bDynamicInputBufferScalingEnabled"), bBuffer))
		{
			Out.Overrides.Add(FString::Printf(TEXT("DynamicInputBufferScalingEnabled %s"), bBuffer ? TEXT("true") : TEXT("false")));
		}
		Scale(Start, bBuffer, StepMs, Out);
		// Only what changes the model checked: the floor, the ceiling and the buffer's range.
		const bool bDiffers = Out.Inputs != Project.Inputs || Out.InputsMax != Project.InputsMax || Out.InputsStart != Project.InputsStart
			|| Ticks(Out.BufferMs, StepMs) != Ticks(Project.BufferMs, StepMs) || Ticks(Out.BufferMaxMs, StepMs) != Ticks(Project.BufferMaxMs, StepMs);
		return !Out.Overrides.IsEmpty() && bDiffers;
	}
	return false;
}
} // namespace McpLagComp
