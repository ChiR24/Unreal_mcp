// Copyright (c) 2025 EngineWire Contributors
//
// Play tests (McpPlayTests.h): what the player presses while a test runs, on a schedule of game time. A key goes down
// through the player controller as a real key does (control_editor simulate_input's own routing, the game only: a key
// no play session takes goes nowhere), and comes up when its hold runs out; an Enhanced Input action is injected every
// frame it is held, since one inject lasts a single frame. A test can so judge what its logic does with the input, not
// only what it does idle.

#include "Domains/Play/Tests/McpPlayTests.h"

#include "Domains/ControlEditor/McpEditorSupport.h"
#include "Editor.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "GameFramework/PlayerController.h"
#include "InputAction.h"
#include "InputCoreTypes.h"

namespace McpPlayTests
{
namespace
{
constexpr int32 MaxPresses = 64;

bool Key(const FString& Name, bool bDown)
{
    bool bOk = false, bRouted = false, bPIE = false, bSlate = false;
    FString Message;
    SimulateEditorInputForMcp(bDown ? TEXT("key_down") : TEXT("key_up"), Name, MakeShared<FJsonObject>(), bOk, bRouted, bPIE, bSlate, Message,
                              EMcpKeyTarget::Game);
    return bOk && bRouted;
}

bool Inject(const FPress& Press)
{
    UWorld* Play = GEditor ? GEditor->PlayWorld.Get() : nullptr;
    APlayerController* Controller = Play ? Play->GetFirstPlayerController() : nullptr;
    ULocalPlayer* Player = Controller ? Controller->GetLocalPlayer() : nullptr;
    UEnhancedInputLocalPlayerSubsystem* Input = Player ? Player->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>() : nullptr;
    const UInputAction* Action = LoadObject<UInputAction>(nullptr, *Press.Action);
    if (!Input || !Action)
    {
        return false;
    }
    FInputActionValue Value(static_cast<float>(Press.Value));
    if (Action->ValueType == EInputActionValueType::Boolean)
    {
        Value = FInputActionValue(!FMath::IsNearlyZero(Press.Value));
    }
    else if (Action->ValueType == EInputActionValueType::Axis2D)
    {
        Value = FInputActionValue(FVector2D(Press.Value, Press.Y));
    }
    else if (Action->ValueType == EInputActionValueType::Axis3D)
    {
        Value = FInputActionValue(FVector(Press.Value, Press.Y, 0.0));
    }
    Input->InjectInputForAction(Action, Value, {}, {});
    return true;
}
} // namespace

bool ReadInputs(const TArray<TSharedPtr<FJsonValue>>* Rows, TArray<FPress>& Out, FString& OutError)
{
    Out.Reset();
    if (!Rows)
    {
        return true;
    }
    if (Rows->Num() > MaxPresses)
    {
        OutError = FString::Printf(TEXT("input lists at most %d presses."), MaxPresses);
        return false;
    }
    for (int32 Index = 0; Index < Rows->Num(); ++Index)
    {
        const TSharedPtr<FJsonObject> Row = (*Rows)[Index].IsValid() && (*Rows)[Index]->Type == EJson::Object ? (*Rows)[Index]->AsObject() : nullptr;
        FPress Press;
        Press.Key = GetJsonStringField(Row, TEXT("key"));
        Press.Action = GetJsonStringField(Row, TEXT("action"));
        Press.At = FMath::Clamp(GetJsonNumberField(Row, TEXT("at"), 0.0), 0.0, 60.0);
        Press.HoldSeconds = FMath::Clamp(GetJsonNumberField(Row, TEXT("holdSeconds"), 0.1), 0.0, 60.0);
        Press.Value = GetJsonNumberField(Row, TEXT("value"), 1.0);
        Press.Y = GetJsonNumberField(Row, TEXT("y"), 0.0);
        if (Press.Key.IsEmpty() == Press.Action.IsEmpty())
        {
            OutError = FString::Printf(TEXT("input[%d] names a key or an action, one of them: {key | action, at, holdSeconds, value, y}."), Index);
            return false;
        }
        if (!Press.Key.IsEmpty() && !FKey(*Press.Key).IsValid())
        {
            OutError = FString::Printf(TEXT("input[%d] key '%s' is no key the engine knows (W, SpaceBar, LeftMouseButton, Gamepad_LeftX, ...)."), Index, *Press.Key);
            return false;
        }
        if (!Press.Action.IsEmpty() && !LoadObject<UInputAction>(nullptr, *Press.Action))
        {
            OutError = FString::Printf(TEXT("input[%d] action '%s' does not load as an InputAction."), Index, *Press.Action);
            return false;
        }
        Out.Add(MoveTemp(Press));
    }
    return true;
}

TArray<TSharedPtr<FJsonValue>> InputsToJson(const TArray<FPress>& Inputs)
{
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (const FPress& Press : Inputs)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(Press.Key.IsEmpty() ? TEXT("action") : TEXT("key"), Press.Key.IsEmpty() ? Press.Action : Press.Key);
        Row->SetNumberField(TEXT("at"), Press.At);
        Row->SetNumberField(TEXT("holdSeconds"), Press.HoldSeconds);
        if (Press.Value != 1.0 || Press.Y != 0.0)
        {
            Row->SetNumberField(TEXT("value"), Press.Value);
            Row->SetNumberField(TEXT("y"), Press.Y);
        }
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    return Rows;
}

FString DriveInputs(const TArray<FPress>& Inputs, TArray<uint8>& Phase, double Now)
{
    Phase.SetNumZeroed(Inputs.Num());
    for (int32 Index = 0; Index < Inputs.Num(); ++Index)
    {
        const FPress& Press = Inputs[Index];
        const FString Name = Press.Key.IsEmpty() ? Press.Action : Press.Key;
        if (Phase[Index] == 0 && Now + 1e-6 >= Press.At)
        {
            if (!Press.Key.IsEmpty() && !Key(Press.Key, true))
            {
                return FString::Printf(TEXT("Error: the press of %s at %g s reached no player (the game has no player controller to take it)."), *Name, Press.At);
            }
            Phase[Index] = 1;
        }
        else if (Phase[Index] != 1)
        {
            continue;
        }
        else if (Now + 1e-6 >= Press.At + Press.HoldSeconds)
        {
            if (!Press.Key.IsEmpty())
            {
                Key(Press.Key, false);
            }
            Phase[Index] = 2;
            continue;
        }
        // Down at least one frame, the press's own included: a hold of 0 is a tap the game still sees.
        if (!Press.Action.IsEmpty() && !Inject(Press))
        {
            return FString::Printf(TEXT("Error: %s at %g s could not be injected: the player has no Enhanced Input subsystem."), *Name, Press.At);
        }
    }
    return FString();
}

void ReleaseInputs(const TArray<FPress>& Inputs, TArray<uint8>& Phase)
{
    for (int32 Index = 0; Index < Inputs.Num() && Index < Phase.Num(); ++Index)
    {
        if (Phase[Index] == 1 && !Inputs[Index].Key.IsEmpty())
        {
            Key(Inputs[Index].Key, false);
        }
        Phase[Index] = 2;
    }
}
} // namespace McpPlayTests
