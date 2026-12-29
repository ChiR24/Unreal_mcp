// Copyright (c) 2025 EngineWire Contributors
//
// The value of a term in an assertion: a number, the Play clock t, a read (an actor's transform, or a reflected property
// under an actor, the player's pawn or a widget the game shows; the editor itself: editor.level), a bare name as its own
// text, and arithmetic over them.

#include "Domains/Debug/Contracts/McpContractsVerdict.h"

#include "Components/Widget.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/BridgeHelpers/Properties/McpNestedPropPath.h"
#include "Foundation/BridgeHelpers/Security/McpSecretMask.h"

namespace McpContracts
{
namespace
{
double GClock = -1.0; // the game time a Play test samples at (FPlayClock)

// A.location.z, A.rotation.yaw, A.scale.x of an actor; anything else a reflected property under the object
// (A.LightComponent.Intensity, WBP_Hud.Title.Font.Size). OutText is what was read, OutNumber too when it is a number.
bool ReadValue(UObject* Root, const TArray<FString>& Rest, FValue& Out, FString& OutError)
{
    AActor* Actor = Cast<AActor>(Root);
    const FString Head = Rest.Num() > 0 ? Rest[0].ToLower() : FString();
    if (Actor && (Head == TEXT("location") || Head == TEXT("rotation") || Head == TEXT("scale")) && Rest.Num() == 2)
    {
        const FRotator Rotation = Actor->GetActorRotation();
        const FVector Vector = Head == TEXT("location") ? Actor->GetActorLocation()
            : Head == TEXT("scale") ? Actor->GetActorScale3D() : FVector(Rotation.Roll, Rotation.Pitch, Rotation.Yaw);
        static const TCHAR* const Axes[][3] = {{TEXT("x"), TEXT("y"), TEXT("z")}, {TEXT("roll"), TEXT("pitch"), TEXT("yaw")}};
        for (int32 Axis = 0; Axis < 3; ++Axis)
        {
            if (Rest[1].Equals(Axes[Head == TEXT("rotation") ? 1 : 0][Axis], ESearchCase::IgnoreCase))
            {
                Out.Number = Vector[Axis];
                Out.bNumber = true;
                Out.Text = FString::Printf(TEXT("%g"), Out.Number);
                return true;
            }
        }
        OutError = Head == TEXT("rotation") ? TEXT("rotation takes pitch, yaw or roll") : TEXT("name an axis: x, y or z");
        return false;
    }
    void* Container = nullptr;
    FString Resolved;
    FProperty* Property = Rest.Num() > 0 ? McpResolvePropertyPath(Root, FString::Join(Rest, TEXT(".")), Container, Resolved, OutError) : nullptr;
    if (!Property || !Container)
    {
        OutError = Rest.Num() > 0 ? OutError : TEXT("name what to read: location.z, rotation.yaw, scale.x or a property path");
        return false;
    }
    const void* Value = Property->ContainerPtrToValuePtr<void>(Container);
    const FNumericProperty* Numeric = CastField<FNumericProperty>(Property);
    if (Numeric && !Numeric->IsEnum())
    {
        Out.Number = Numeric->IsFloatingPoint() ? Numeric->GetFloatingPointPropertyValue(Value) : double(Numeric->GetSignedIntPropertyValue(Value));
        Out.bNumber = true;
    }
    else if (const FBoolProperty* Bool = CastField<FBoolProperty>(Property))
    {
        Out.Number = Bool->GetPropertyValue(Value) ? 1.0 : 0.0;
        Out.bNumber = true;
    }
    MCP_PROPERTY_EXPORT_TEXT(Property, Out.Text, Value, nullptr, nullptr, PPF_None);
    return true;
}

// Value as a verdict says it: a credential is judged, not shown. No key or name is left beside it in the text for the
// reply's own mask to know it by. A flag (bHasToken) is no credential.
FString ShownValue(const McpPratt::FNode& Node, const FValue& Value)
{
    const bool bFlag = Value.bNumber && (Value.Text == TEXT("True") || Value.Text == TEXT("False"));
    return !bFlag && Node.Path.Num() > 1 && McpIsSecretKey(Node.Path.Last()) ? FString(TEXT("[REDACTED]")) : Value.Text;
}

double Apply(const FString& Op, const TArray<double>& Args)
{
    return Op == TEXT("+") ? Args[0] + Args[1] : Op == TEXT("-") ? Args[0] - Args[1] : Op == TEXT("*") ? Args[0] * Args[1]
        : Op == TEXT("/") ? Args[0] / Args[1] : Op == TEXT("abs") ? FMath::Abs(Args[0])
        : Op == TEXT("floor") ? FMath::FloorToDouble(Args[0]) : Op == TEXT("ceil") ? FMath::CeilToDouble(Args[0])
        : Op == TEXT("round") ? FMath::RoundToDouble(Args[0]) : Op == TEXT("min") ? FMath::Min(Args[0], Args[1]) : FMath::Max(Args[0], Args[1]);
}
} // namespace

FPlayClock::FPlayClock(double Seconds)
    : Previous(GClock)
{
    GClock = Seconds;
}

FPlayClock::~FPlayClock()
{
    GClock = Previous;
}

bool PlayClock(double& OutSeconds)
{
    OutSeconds = GClock;
    return GClock >= 0.0;
}

UObject* NamedObject(const McpPratt::FNode& Leaf, int32& OutConsumed, FVerdict& OutMissing)
{
    OutConsumed = 1;
    FVerdict Missing;
    if (AActor* Actor = NamedActor(Leaf, Missing))
    {
        return Actor;
    }
    FString Why;
    UObject* Widget = FindPlayWidget(McpHandlerUtils::GetPlayOrEditorWorld(), Leaf.Path, OutConsumed, Why);
    if (!Widget)
    {
        OutMissing = Missing;
    }
    return Widget;
}

bool EvalTerm(const McpPratt::FNode& Node, bool bSubject, FValue& Out, TArray<FString>& Shown, FVerdict& OutVerdict)
{
    if (!Node.Op.IsEmpty())
    {
        TArray<double> Args;
        for (const TSharedPtr<McpPratt::FNode>& Arg : Node.Args)
        {
            FValue Value;
            if (!EvalTerm(*Arg, true, Value, Shown, OutVerdict))
            {
                return false;
            }
            if (!Value.bNumber)
            {
                OutVerdict = Unknown(FString::Printf(TEXT("'%s' is %s, not a number, so %s cannot take it"), *McpPratt::Print(Arg), *ShownValue(*Arg, Value), *Node.Op));
                return false;
            }
            Args.Add(Value.Number);
        }
        // A division by zero has no value: the term cannot be judged, rather than passing or failing as 0.
        if (Node.Op == TEXT("/") && Args.Num() > 1 && Args[1] == 0.0)
        {
            OutVerdict = Unknown(FString::Printf(TEXT("'%s' divides by zero"), *McpPratt::Print(Node.Args[1])));
            return false;
        }
        Out.bNumber = true;
        Out.Number = Apply(Node.Op, Args);
        Out.Text = FString::Printf(TEXT("%g"), Out.Number);
        return true;
    }
    if (Node.bNumber)
    {
        Out = {true, Node.Number, FString::Printf(TEXT("%g"), Node.Number)};
        return true;
    }
    const bool bClock = Node.Path.Num() == 1 && Node.Path[0].Equals(TEXT("t"), ESearchCase::CaseSensitive) && !McpHandlerUtils::FindActorByName(TEXT("t"));
    if (bClock)
    {
        double Seconds = 0.0;
        if (!PlayClock(Seconds))
        {
            OutVerdict = Unknown(TEXT("t is the game time of a Play test: judge it in the running game (inPlay)"));
            return false;
        }
        Out = {true, Seconds, FString::Printf(TEXT("%g"), Seconds)};
        Shown.AddUnique(FString::Printf(TEXT("t is %.2f s"), Seconds));
        return true;
    }
    if (ReadsEditor(Node))
    {
        return ReadEditor(Node.Path[1], Out, Shown, OutVerdict);
    }
    // The side being read and the arguments of arithmetic read what they name; on the other side a bare name or a
    // quoted text is a text to compare with (Gold == Hoard), as is a dotted one that names nothing.
    int32 Consumed = 1;
    FVerdict Missing;
    UObject* Root = Node.Path.Num() > 1 || bSubject ? NamedObject(Node, Consumed, Missing) : nullptr;
    if (!Root && bSubject)
    {
        OutVerdict = Missing;
        return false;
    }
    if (!Root)
    {
        Out = {false, 0.0, Text(Node)};
        return true;
    }
    FString Error;
    const TArray<FString> Rest(Node.Path.GetData() + Consumed, Node.Path.Num() - Consumed);
    if (!ReadValue(Root, Rest, Out, Error))
    {
        OutVerdict = Unknown(FString::Printf(TEXT("'%s' cannot be read: %s"), *Text(Node), *Error));
        return false;
    }
    Shown.Add(FString::Printf(TEXT("%s is %s"), *Text(Node), *ShownValue(Node, Out)));
    return true;
}
} // namespace McpContracts
