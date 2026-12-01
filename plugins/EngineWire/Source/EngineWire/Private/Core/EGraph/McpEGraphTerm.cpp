// Copyright (c) 2025 EngineWire Contributors
//
// Terms of the e-graph core (Public/McpEGraph.h): construction, size, equality and printing.

#include "McpEGraph.h"

#include "Core/EGraph/McpEGraphDetail.h"
#include "Misc/StringBuilder.h"

FName FMcpTerm::NumOp()
{
	static const FName Name(TEXT("Num"));
	return Name;
}

FName FMcpTerm::SymOp()
{
	static const FName Name(TEXT("Sym"));
	return Name;
}

FMcpTerm FMcpTerm::Num(double InValue)
{
	FMcpTerm Out;
	Out.Op = NumOp();
	Out.Value = InValue; // -0 stays -0: whether it is the 0 leaf is the analysis's call (IMcpEGraphAnalysis::SignedZero)
	return Out;
}

FMcpTerm FMcpTerm::Sym(FName InAtom)
{
	FMcpTerm Out;
	Out.Op = SymOp();
	Out.Atom = InAtom;
	return Out;
}

FMcpTerm FMcpTerm::Make(FName InOp, TArray<FMcpTerm> InChildren)
{
	FMcpTerm Out;
	Out.Op = InOp;
	Out.Children = MoveTemp(InChildren);
	return Out;
}

int32 FMcpTerm::Size() const
{
	int32 Total = 1;
	for (const FMcpTerm& Child : Children)
	{
		Total += Child.Size();
	}
	return Total;
}

namespace McpEGraphDetail
{
FString NumberText(double Value)
{
	if (FMath::IsNaN(Value))
	{
		uint64 Bits = 0;
		FMemory::Memcpy(&Bits, &Value, sizeof(Bits));
		return (Bits >> 63) != 0 ? TEXT("-nan") : TEXT("nan");
	}
	if (!FMath::IsFinite(Value))
	{
		return Value < 0.0 ? TEXT("-inf") : TEXT("inf");
	}
	// The shortest of %.{6..17}g that reads back to the same double.
	for (int32 Digits = 6; Digits <= 17; ++Digits)
	{
		const FString Text = FString::Printf(TEXT("%.*g"), Digits, Value);
		if (FCString::Atod(*Text) == Value)
		{
			return Text;
		}
	}
	return FString::Printf(TEXT("%.17g"), Value);
}

bool NeedsQuotes(const FString& Text)
{
	if (Text.IsEmpty())
	{
		return true;
	}
	for (TCHAR Char : Text)
	{
		if (FChar::IsWhitespace(Char) || Char == TEXT('(') || Char == TEXT(')') || Char == TEXT('"'))
		{
			return true;
		}
	}
	// A symbol that would read back as a number keeps its quotes.
	return IsNumberText(Text);
}

void Write(const FMcpTerm& Term, FStringBuilderBase& Out)
{
	if (Term.IsNum())
	{
		Out << NumberText(Term.Value);
		return;
	}
	if (Term.IsSym())
	{
		const FString Text = Term.Atom.ToString();
		if (NeedsQuotes(Text))
		{
			Out << TEXT('"') << Text.Replace(TEXT("\\"), TEXT("\\\\")).Replace(TEXT("\""), TEXT("\\\"")) << TEXT('"');
		}
		else
		{
			Out << Text;
		}
		return;
	}
	if (Term.Children.Num() == 0)
	{
		Out << TEXT('(') << Term.Op.ToString() << TEXT(')');
		return;
	}
	Out << TEXT('(') << Term.Op.ToString();
	for (const FMcpTerm& Child : Term.Children)
	{
		Out << TEXT(' ');
		Write(Child, Out);
	}
	Out << TEXT(')');
}
} // namespace McpEGraphDetail

FString FMcpTerm::ToString() const
{
	TStringBuilder<256> Out;
	McpEGraphDetail::Write(*this, Out);
	return FString(Out.ToString());
}

bool FMcpTerm::operator==(const FMcpTerm& Other) const
{
	return Op == Other.Op && FMemory::Memcmp(&Value, &Other.Value, sizeof(double)) == 0 && Atom == Other.Atom && Children == Other.Children;
}
