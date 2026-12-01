// Copyright (c) 2025 EngineWire Contributors
//
// The Blueprint e-graph's alphabet (McpBlueprintEGraph.h): the KismetMathLibrary functions it models, the analysis that
// folds them as Kismet computes them (doubles, 32-bit wrapping integers, booleans), and the cost of a node.

#include "Domains/AssetWorkflow/EGraph/Blueprint/McpBlueprintEGraph.h"

#include "Algo/Find.h"

namespace McpBlueprintEGraph
{
namespace
{
const TCHAR* const MathLibrary = TEXT("/Script/Engine.KismetMathLibrary");
const TCHAR* const OpaquePrefix = TEXT("X:");

const TArray<FMathFunction>& Table()
{
	static const TArray<FMathFunction> Functions = {
		{TEXT("DAdd"), TEXT("Add_DoubleDouble"), {TEXT("A"), TEXT("B")}, TypeDouble},
		{TEXT("DSub"), TEXT("Subtract_DoubleDouble"), {TEXT("A"), TEXT("B")}, TypeDouble},
		{TEXT("DMul"), TEXT("Multiply_DoubleDouble"), {TEXT("A"), TEXT("B")}, TypeDouble},
		{TEXT("DDiv"), TEXT("Divide_DoubleDouble"), {TEXT("A"), TEXT("B")}, TypeDouble},
		{TEXT("DMin"), TEXT("FMin"), {TEXT("A"), TEXT("B")}, TypeDouble},
		{TEXT("DMax"), TEXT("FMax"), {TEXT("A"), TEXT("B")}, TypeDouble},
		{TEXT("DClamp"), TEXT("FClamp"), {TEXT("Value"), TEXT("Min"), TEXT("Max")}, TypeDouble},
		{TEXT("DLerp"), TEXT("Lerp"), {TEXT("A"), TEXT("B"), TEXT("Alpha")}, TypeDouble},
		{TEXT("DAbs"), TEXT("Abs"), {TEXT("A")}, TypeDouble},
		{TEXT("DSqrt"), TEXT("Sqrt"), {TEXT("A")}, TypeDouble},
		{TEXT("DSquare"), TEXT("Square"), {TEXT("A")}, TypeDouble},
		{TEXT("DSelect"), TEXT("SelectFloat"), {TEXT("A"), TEXT("B"), TEXT("bPickA")}, TypeDouble},
		{TEXT("IAdd"), TEXT("Add_IntInt"), {TEXT("A"), TEXT("B")}, TypeInt},
		{TEXT("ISub"), TEXT("Subtract_IntInt"), {TEXT("A"), TEXT("B")}, TypeInt},
		{TEXT("IMul"), TEXT("Multiply_IntInt"), {TEXT("A"), TEXT("B")}, TypeInt},
		{TEXT("IDiv"), TEXT("Divide_IntInt"), {TEXT("A"), TEXT("B")}, TypeInt},
		{TEXT("IMin"), TEXT("Min"), {TEXT("A"), TEXT("B")}, TypeInt},
		{TEXT("IMax"), TEXT("Max"), {TEXT("A"), TEXT("B")}, TypeInt},
		{TEXT("IClamp"), TEXT("Clamp"), {TEXT("Value"), TEXT("Min"), TEXT("Max")}, TypeInt},
		{TEXT("IAbs"), TEXT("Abs_Int"), {TEXT("A")}, TypeInt},
		{TEXT("ISelect"), TEXT("SelectInt"), {TEXT("A"), TEXT("B"), TEXT("bPickA")}, TypeInt},
		{TEXT("Not"), TEXT("Not_PreBool"), {TEXT("A")}, TypeBool},
		{TEXT("And"), TEXT("BooleanAND"), {TEXT("A"), TEXT("B")}, TypeBool},
		{TEXT("Or"), TEXT("BooleanOR"), {TEXT("A"), TEXT("B")}, TypeBool},
		{TEXT("Xor"), TEXT("BooleanXOR"), {TEXT("A"), TEXT("B")}, TypeBool},
		{TEXT("DLt"), TEXT("Less_DoubleDouble"), {TEXT("A"), TEXT("B")}, TypeBool},
		{TEXT("DGt"), TEXT("Greater_DoubleDouble"), {TEXT("A"), TEXT("B")}, TypeBool},
		{TEXT("DLe"), TEXT("LessEqual_DoubleDouble"), {TEXT("A"), TEXT("B")}, TypeBool},
		{TEXT("DGe"), TEXT("GreaterEqual_DoubleDouble"), {TEXT("A"), TEXT("B")}, TypeBool},
		{TEXT("DEq"), TEXT("EqualEqual_DoubleDouble"), {TEXT("A"), TEXT("B")}, TypeBool},
		{TEXT("DNe"), TEXT("NotEqual_DoubleDouble"), {TEXT("A"), TEXT("B")}, TypeBool},
		{TEXT("ILt"), TEXT("Less_IntInt"), {TEXT("A"), TEXT("B")}, TypeBool},
		{TEXT("IGt"), TEXT("Greater_IntInt"), {TEXT("A"), TEXT("B")}, TypeBool},
		{TEXT("ILe"), TEXT("LessEqual_IntInt"), {TEXT("A"), TEXT("B")}, TypeBool},
		{TEXT("IGe"), TEXT("GreaterEqual_IntInt"), {TEXT("A"), TEXT("B")}, TypeBool},
		{TEXT("IEq"), TEXT("EqualEqual_IntInt"), {TEXT("A"), TEXT("B")}, TypeBool},
		{TEXT("INe"), TEXT("NotEqual_IntInt"), {TEXT("A"), TEXT("B")}, TypeBool},
	};
	return Functions;
}

// Kismet's int32 arithmetic as the compiled code does it: two's complement, wrapping.
double Wrap32(int64 Value)
{
	return static_cast<double>(static_cast<int32>(static_cast<uint32>(static_cast<uint64>(Value))));
}

// The value of a modelled operator over constants, as KismetMathLibrary computes it; false when it does not fold.
bool Fold(FName Op, TConstArrayView<double> V, double& Out)
{
	const FString Name = Op.ToString();
	const auto I = [&V](int32 Index) { return static_cast<int64>(V[Index]); };
	if (Name == TEXT("DAdd")) { Out = V[0] + V[1]; }
	else if (Name == TEXT("DSub")) { Out = V[0] - V[1]; }
	else if (Name == TEXT("DMul")) { Out = V[0] * V[1]; }
	else if (Name == TEXT("DDiv")) { Out = V[1] == 0.0 ? 0.0 : V[0] / V[1]; }
	else if (Name == TEXT("DMin")) { Out = FMath::Min(V[0], V[1]); }
	else if (Name == TEXT("DMax")) { Out = FMath::Max(V[0], V[1]); }
	else if (Name == TEXT("DClamp")) { Out = FMath::Clamp(V[0], V[1], V[2]); }
	else if (Name == TEXT("DLerp")) { Out = V[0] + V[2] * (V[1] - V[0]); }
	else if (Name == TEXT("DAbs")) { Out = FMath::Abs(V[0]); }
	else if (Name == TEXT("DSqrt")) { Out = V[0] >= 0.0 ? FMath::Sqrt(V[0]) : 0.0; }
	else if (Name == TEXT("DSquare")) { Out = V[0] * V[0]; }
	else if (Name == TEXT("DSelect") || Name == TEXT("ISelect")) { Out = V[2] != 0.0 ? V[0] : V[1]; }
	else if (Name == TEXT("IAdd")) { Out = Wrap32(I(0) + I(1)); }
	else if (Name == TEXT("ISub")) { Out = Wrap32(I(0) - I(1)); }
	else if (Name == TEXT("IMul")) { Out = Wrap32(I(0) * I(1)); }
	else if (Name == TEXT("IDiv"))
	{
		if (I(1) == -1 && I(0) == MIN_int32)
		{
			return false; // the one quotient int32 cannot hold: left to run as it runs
		}
		Out = I(1) == 0 ? 0.0 : static_cast<double>(static_cast<int32>(I(0)) / static_cast<int32>(I(1)));
	}
	else if (Name == TEXT("IMin")) { Out = FMath::Min(V[0], V[1]); }
	else if (Name == TEXT("IMax")) { Out = FMath::Max(V[0], V[1]); }
	else if (Name == TEXT("IClamp")) { Out = FMath::Clamp(V[0], V[1], V[2]); }
	else if (Name == TEXT("IAbs")) { Out = Wrap32(FMath::Abs(I(0))); }
	else if (Name == TEXT("Not")) { Out = V[0] == 0.0 ? 1.0 : 0.0; }
	else if (Name == TEXT("And")) { Out = V[0] != 0.0 && V[1] != 0.0 ? 1.0 : 0.0; }
	else if (Name == TEXT("Or")) { Out = V[0] != 0.0 || V[1] != 0.0 ? 1.0 : 0.0; }
	else if (Name == TEXT("Xor")) { Out = (V[0] != 0.0) != (V[1] != 0.0) ? 1.0 : 0.0; }
	else if (Name == TEXT("DLt") || Name == TEXT("ILt")) { Out = V[0] < V[1] ? 1.0 : 0.0; }
	else if (Name == TEXT("DGt") || Name == TEXT("IGt")) { Out = V[0] > V[1] ? 1.0 : 0.0; }
	else if (Name == TEXT("DLe") || Name == TEXT("ILe")) { Out = V[0] <= V[1] ? 1.0 : 0.0; }
	else if (Name == TEXT("DGe") || Name == TEXT("IGe")) { Out = V[0] >= V[1] ? 1.0 : 0.0; }
	else if (Name == TEXT("DEq") || Name == TEXT("IEq")) { Out = V[0] == V[1] ? 1.0 : 0.0; }
	else if (Name == TEXT("DNe") || Name == TEXT("INe")) { Out = V[0] != V[1] ? 1.0 : 0.0; }
	else
	{
		return false;
	}
	return true;
}
} // namespace

const FMathFunction* FunctionForKind(const FString& Kind)
{
	// "K2Node_CallFunction:/Script/Engine.KismetMathLibrary:Add_DoubleDouble", or the promotable operator's class.
	FString Class, Rest, Owner, Function;
	if (!Kind.Split(TEXT(":"), &Class, &Rest) || !Rest.Split(TEXT(":"), &Owner, &Function, ESearchCase::CaseSensitive, ESearchDir::FromEnd)
		|| (Class != TEXT("K2Node_CallFunction") && Class != TEXT("K2Node_PromotableOperator")) || Owner != MathLibrary)
	{
		return nullptr;
	}
	return Table().FindByPredicate([&Function](const FMathFunction& Each) { return Function.Equals(Each.Function, ESearchCase::CaseSensitive); });
}

const FMathFunction* FunctionForOp(FName Op)
{
	return Table().FindByPredicate([Op](const FMathFunction& Each) { return Each.Op == Op; });
}

FString CallKind(const FMathFunction& Function)
{
	return FString::Printf(TEXT("K2Node_CallFunction:%s:%s"), MathLibrary, Function.Function);
}

FString LiteralText(double Value, uint32 Type)
{
	if (Type == TypeBool)
	{
		return Value != 0.0 ? TEXT("true") : TEXT("false");
	}
	if (Type == TypeInt)
	{
		return FString::Printf(TEXT("%d"), static_cast<int32>(Value));
	}
	return FString::Printf(TEXT("%.17g"), Value);
}

uint32 InputType(const FMathFunction& Function, int32 Index)
{
	const FString Op = Function.Op.ToString();
	if (FCString::Strcmp(Function.Inputs[Index], TEXT("bPickA")) == 0 || Op == TEXT("Not") || Op == TEXT("And") || Op == TEXT("Or") || Op == TEXT("Xor"))
	{
		return TypeBool;
	}
	return Op.StartsWith(TEXT("I")) ? TypeInt : TypeDouble;
}

// KismetSystemLibrary's MakeLiteralInt, Float, Double and Bool: the value of their Value input.
bool IsLiteralCall(const FString& Kind)
{
	static const TCHAR* const Names[] = {TEXT("MakeLiteralInt"), TEXT("MakeLiteralFloat"), TEXT("MakeLiteralDouble"), TEXT("MakeLiteralBool")};
	FString Function;
	return Kind.Contains(TEXT(":/Script/Engine.KismetSystemLibrary:")) && Kind.Split(TEXT(":"), nullptr, &Function, ESearchCase::CaseSensitive, ESearchDir::FromEnd)
		&& Algo::Find(Names, Function) != nullptr;
}

// Deterministic producers: two with the same key and inputs give the same value wherever they are read.
bool IsDeterministic(const FString& Kind)
{
	if (Kind.StartsWith(TEXT("K2Node_VariableGet:")) || Kind == TEXT("K2Node_Self"))
	{
		return true;
	}
	FString Function;
	return Kind.Contains(TEXT(":/Script/Engine.KismetMathLibrary:")) && Kind.Split(TEXT(":"), nullptr, &Function, ESearchCase::CaseSensitive, ESearchDir::FromEnd)
		&& !Function.StartsWith(TEXT("Random"));
}

FName OpaqueOp(const FString& Kind)
{
	return FName(*(FString(OpaquePrefix) + Kind));
}

bool IsOpaqueOp(FName Op)
{
	return Op.ToString().StartsWith(OpaquePrefix);
}

FName ProjOp()
{
	static const FName Out(TEXT("Out"));
	return Out;
}

const FAnalysis& Analysis()
{
	static const FAnalysis Instance;
	return Instance;
}

void FAnalysis::Make(const FMcpEGraph& Graph, const FMcpENode& Node, FMcpEClassData& Out) const
{
	Out = FMcpEClassData();
	if (Node.IsNum())
	{
		Out.bConst = true;
		Out.Const = {Node.Value};
		Out.Width = 1;
		Out.Lo = Out.Hi = Node.Value;
		return;
	}
	if (Node.IsSym())
	{
		return;
	}
	if (Node.Op == ProjOp())
	{
		// Value carries the output pin's type flag; the opaque call itself is a tuple with no type.
		Out.Flags = static_cast<uint32>(Node.Value);
		return;
	}
	if (IsOpaqueOp(Node.Op))
	{
		return;
	}
	const FMathFunction* Function = FunctionForOp(Node.Op);
	if (!Function)
	{
		return;
	}
	Out.Flags = Function->Type;
	Out.Width = 1;
	TArray<double, TInlineAllocator<3>> Values;
	for (FMcpEClassId Child : Node.Children)
	{
		const FMcpEClassData& Data = Graph.Data(Child);
		if (!Data.bConst || Data.Const.Num() != 1)
		{
			return;
		}
		Values.Add(Data.Const[0]);
	}
	double Folded = 0.0;
	// An infinite or NaN result stays a computation: a NaN constant is not equal to itself, so it would not hash-cons.
	if (Values.Num() == Function->Inputs.Num() && Fold(Node.Op, Values, Folded) && FMath::IsFinite(Folded))
	{
		Out.bConst = true;
		Out.Const = {Folded};
		Out.Lo = Out.Hi = Folded;
	}
}

FMcpNodeCost CostFunction()
{
	return [](const FMcpEGraph&, const FMcpENode& Node) -> double
	{
		// An output of a call is free (the call is paid once); an impure node's value (Value 1) is no pure call.
		if (Node.IsNum() || Node.IsSym() || Node.Op == ProjOp())
		{
			return 0.0;
		}
		return IsOpaqueOp(Node.Op) && Node.Value != 0.0 ? 0.0 : 1.0;
	};
}
} // namespace McpBlueprintEGraph
