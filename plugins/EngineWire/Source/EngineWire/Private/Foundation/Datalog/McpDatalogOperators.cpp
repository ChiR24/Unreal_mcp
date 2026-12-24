// Copyright (c) 2025 EngineWire Contributors
//
// The operators of evaluation (McpDatalogBuiltin.h): each operator's code, arithmetic and the built-in functors.

#include "Foundation/Datalog/McpDatalogBuiltin.h"

namespace McpDatalog::Builtin
{
EOp CodeOf(const FString& Op)
{
	static const TPair<const TCHAR*, EOp> Table[] = {{TEXT("+"), EOp::Add}, {TEXT("-"), EOp::Sub}, {TEXT("*"), EOp::Mul}, {TEXT("/"), EOp::Div},
		{TEXT("%"), EOp::Mod}, {TEXT("^"), EOp::Pow}, {TEXT("band"), EOp::BAnd}, {TEXT("bor"), EOp::BOr}, {TEXT("bxor"), EOp::BXor},
		{TEXT("land"), EOp::LAnd}, {TEXT("lor"), EOp::LOr}, {TEXT("cat"), EOp::Cat}, {TEXT("strlen"), EOp::Strlen}, {TEXT("substr"), EOp::Substr},
		{TEXT("lower"), EOp::Lower}, {TEXT("upper"), EOp::Upper}, {TEXT("ord"), EOp::Ord}, {TEXT("to_string"), EOp::ToString},
		{TEXT("to_number"), EOp::ToNumber}, {TEXT("to_unsigned"), EOp::ToNumber}, {TEXT("to_float"), EOp::ToFloat}, {TEXT("min"), EOp::Min},
		{TEXT("max"), EOp::Max}, {TEXT("="), EOp::Eq}, {TEXT("!="), EOp::Ne}, {TEXT("<"), EOp::Lt}, {TEXT("<="), EOp::Le}, {TEXT(">"), EOp::Gt},
		{TEXT(">="), EOp::Ge}, {TEXT("contains"), EOp::Contains}, {TEXT("!contains"), EOp::NotContains}, {TEXT("match"), EOp::Match},
		{TEXT("!match"), EOp::NotMatch}, {TEXT("count"), EOp::Count}, {TEXT("sum"), EOp::Sum}, {TEXT("mean"), EOp::Mean}};
	if (Op.StartsWith(TEXT("@"), ESearchCase::CaseSensitive))
	{
		return EOp::Functor;
	}
	for (const TPair<const TCHAR*, EOp>& Each : Table)
	{
		if (Op.Equals(Each.Key, ESearchCase::CaseSensitive))
		{
			return Each.Value;
		}
	}
	return EOp::None;
}

bool Arith(EOp Op, const FValue& A, const FValue& B, FValue& Out)
{
	if (!A.IsNumeric() || !B.IsNumeric())
	{
		return false;
	}
	if (Op == EOp::LAnd || Op == EOp::LOr)
	{
		Out = FValue::Bool(Op == EOp::LAnd ? Truth(A) && Truth(B) : Truth(A) || Truth(B));
		return true;
	}
	if (A.Type == EType::Number && B.Type == EType::Number)
	{
		const int64 X = A.Int, Y = B.Int;
		switch (Op)
		{
		case EOp::Add: Out = FValue::Number(X + Y); return true;
		case EOp::Sub: Out = FValue::Number(X - Y); return true;
		case EOp::Mul: Out = FValue::Number(X * Y); return true;
		// By -1 as a negation that wraps: the processor traps on the least number divided by it, which ends the editor.
		case EOp::Div: if (Y == 0) return false; Out = FValue::Number(Y == -1 ? static_cast<int64>(0 - static_cast<uint64>(X)) : X / Y); return true;
		case EOp::Mod: if (Y == 0) return false; Out = FValue::Number(Y == -1 ? 0 : X % Y); return true;
		case EOp::Pow:
		{
			if (Y < 0) return false;
			// By squaring, wrapping as a product does: cut off at 64 factors, -1 to the 65th was 1.
			uint64 R = 1, Base = static_cast<uint64>(X);
			for (uint64 E = static_cast<uint64>(Y); E > 0; E >>= 1, Base *= Base) if (E & 1) R *= Base;
			Out = FValue::Number(static_cast<int64>(R));
			return true;
		}
		case EOp::BAnd: Out = FValue::Number(X & Y); return true;
		case EOp::BOr: Out = FValue::Number(X | Y); return true;
		case EOp::BXor: Out = FValue::Number(X ^ Y); return true;
		default: return false;
		}
	}
	const double X = A.AsReal(), Y = B.AsReal();
	double R = 0.0;
	switch (Op)
	{
	case EOp::Add: R = X + Y; break;
	case EOp::Sub: R = X - Y; break;
	case EOp::Mul: R = X * Y; break;
	case EOp::Div: if (Y == 0.0) return false; R = X / Y; break;
	case EOp::Mod: if (Y == 0.0) return false; R = FMath::Fmod(X, Y); break;
	case EOp::Pow: R = FMath::Pow(X, Y); break;
	default: return false;
	}
	if (!FMath::IsFinite(R))
	{
		return false;
	}
	Out = FValue::Float(R);
	return true;
}

bool Intrinsic(EOp Name, TArrayView<const FValue> Args, FValue& Out)
{
	auto Sym = [&Args](int32 I) -> const FString& { return Args[I].Text; };
	if (Name == EOp::Cat)
	{
		FString Text;
		for (const FValue& Arg : Args)
		{
			if (Arg.Type != EType::Symbol) return false;
			Text += Arg.Text;
		}
		Out = FValue::Symbol(Text);
		return true;
	}
	if (Name == EOp::Strlen && Args.Num() == 1 && Args[0].Type == EType::Symbol)
	{
		Out = FValue::Number(Sym(0).Len());
		return true;
	}
	if (Name == EOp::Substr && Args.Num() == 3 && Args[0].Type == EType::Symbol && Args[1].Type == EType::Number && Args[2].Type == EType::Number)
	{
		const int64 From = Args[1].Int, Count = Args[2].Int;
		if (From < 0 || Count < 0 || From > Sym(0).Len())
		{
			return false;
		}
		Out = FValue::Symbol(Sym(0).Mid(int32(From), int32(FMath::Min<int64>(Count, Sym(0).Len() - From))));
		return true;
	}
	if ((Name == EOp::Lower || Name == EOp::Upper) && Args.Num() == 1 && Args[0].Type == EType::Symbol)
	{
		Out = FValue::Symbol(Name == EOp::Lower ? Sym(0).ToLower() : Sym(0).ToUpper());
		return true;
	}
	if (Name == EOp::Ord && Args.Num() == 1 && Args[0].Type == EType::Symbol)
	{
		Out = FValue::Number(Sym(0).IsEmpty() ? 0 : int64(Sym(0)[0]));
		return true;
	}
	if (Name == EOp::ToString && Args.Num() == 1)
	{
		Out = FValue::Symbol(Args[0].ToString());
		return true;
	}
	if (Name == EOp::ToNumber && Args.Num() == 1)
	{
		if (Args[0].Type == EType::Symbol)
		{
			if (!Sym(0).IsNumeric()) return false;
			Out = FValue::Number(FCString::Atoi64(*Sym(0)));
		}
		else
		{
			Out = FValue::Number(Args[0].Type == EType::Number ? Args[0].Int : int64(Args[0].Real));
		}
		return true;
	}
	if (Name == EOp::ToFloat && Args.Num() == 1)
	{
		if (Args[0].Type == EType::Symbol)
		{
			if (!Sym(0).IsNumeric()) return false;
			Out = FValue::Float(FCString::Atod(*Sym(0)));
		}
		else
		{
			Out = FValue::Float(Args[0].AsReal());
		}
		return true;
	}
	if ((Name == EOp::Min || Name == EOp::Max) && Args.Num() >= 1)
	{
		Out = Args[0];
		for (const FValue& Arg : Args)
		{
			if (!Arg.IsNumeric() && Arg.Type != Out.Type) return false;
			const int32 C = Compare(Arg, Out);
			if (Name == EOp::Min ? C < 0 : C > 0) Out = Arg;
		}
		// Mixed numbers and floats come out as floats.
		for (const FValue& Arg : Args)
		{
			if (Arg.Type == EType::Float && Out.Type == EType::Number) Out = FValue::Float(Out.AsReal());
		}
		return true;
	}
	return false;
}
} // namespace McpDatalog::Builtin
