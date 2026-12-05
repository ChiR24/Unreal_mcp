// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Solvers/Pratt/McpPratt.h"

#include "Algo/AllOf.h"
#include "Containers/ArrayView.h"
#include "Foundation/Solvers/Pratt/McpPrattParser.h"

namespace McpPratt
{
namespace Detail
{
namespace
{
const TCHAR* const Relations[] = {TEXT("on"), TEXT("inside"), TEXT("nextTo"), TEXT("against"), TEXT("facing"), TEXT("near"), TEXT("looksLike")};
const TCHAR* const Predicates[] = {TEXT("exists"), TEXT("hidden"), TEXT("visible"), TEXT("compiles")};
const TCHAR* const Comparisons[] = {TEXT("=="), TEXT("!="), TEXT("<="), TEXT(">="), TEXT("<"), TEXT(">")};
} // namespace

TSharedPtr<FNode> FParser::Expression(int32 MinPower)
{
    TSharedPtr<FNode> Left = Unary();
    for (int32 Power = Word(TEXT("or")) ? 1 : Word(TEXT("and")) ? 2 : 0; Left && Power >= FMath::Max(MinPower, 1);
         Power = Word(TEXT("or")) ? 1 : Word(TEXT("and")) ? 2 : 0)
    {
        const FString Op = Power == 1 ? TEXT("or") : TEXT("and");
        ++Pos;
        TSharedPtr<FNode> Right = Expression(Power + 1);
        Left = Right ? Node(Op, {Left, Right}) : nullptr;
    }
    return Left;
}

TSharedPtr<FNode> FParser::Fail(const FString& Expected)
{
    if (Error.IsEmpty())
    {
        const FToken& Token = Peek();
        Error = FString::Printf(TEXT("expected %s at character %d, found %s"), *Expected, Token.At + 1,
                                Token.Kind == EKind::End ? TEXT("the end") : *FString::Printf(TEXT("'%s'"), *Token.Value));
    }
    return nullptr;
}

TSharedPtr<FNode> FParser::Node(const FString& Op, const TArray<TSharedPtr<FNode>>& Args)
{
    TSharedPtr<FNode> Out = MakeShared<FNode>();
    Out->Op = Op;
    Out->Args = Args;
    return Out;
}

TSharedPtr<FNode> FParser::Unary()
{
    if ((Word(TEXT("at")) || Word(TEXT("during")) || Word(TEXT("eventually"))) && Peek(1).Kind == EKind::Number)
    {
        return Window();
    }
    if (Word(TEXT("not")) || Word(TEXT("inPlay")))
    {
        const TCHAR* Op = Word(TEXT("not")) ? TEXT("not") : TEXT("inPlay");
        ++Pos;
        TSharedPtr<FNode> Inner = Unary();
        return Inner ? Node(Op, {Inner}) : nullptr;
    }
    if (Symbol(TEXT("(")))
    {
        ++Pos;
        TSharedPtr<FNode> Inner = Expression(0);
        if (Inner && !Symbol(TEXT(")")))
        {
            return Fail(TEXT("')'"));
        }
        Pos += Inner ? 1 : 0;
        return Inner;
    }
    return Clause();
}

// A relation, comparison or predicate over operands, or noWarnings.
TSharedPtr<FNode> FParser::Clause()
{
    if (Word(TEXT("noWarnings")))
    {
        ++Pos;
        return Node(TEXT("noWarnings"), {});
    }
    // The canonical spelling of the keyword or symbol next, when it is one of Words.
    const auto Keyword = [this](TArrayView<const TCHAR* const> Words) -> const TCHAR* {
        for (const TCHAR* Candidate : Words)
        {
            if (Word(Candidate) || Symbol(Candidate))
            {
                return Candidate;
            }
        }
        return nullptr;
    };
    // logged "text": the log lines that hold the text, held as a count a comparison reads (logged "Ready" == 1).
    if (Word(TEXT("logged")))
    {
        ++Pos;
        TSharedPtr<FNode> What = Operand();
        TSharedPtr<FNode> Count = What ? Node(TEXT("logged"), {What}) : nullptr;
        if (!Count || !(Word(TEXT("in")) || Keyword(MakeArrayView(Comparisons))))
        {
            return Count;
        }
        return Compared(Count, Keyword(MakeArrayView(Comparisons)));
    }
    // A term (S.Ammo + 1, t) only compares; a plain operand also takes a relation or a predicate.
    TSharedPtr<FNode> Subject = Term();
    if (!Subject)
    {
        return nullptr;
    }
    if (Word(TEXT("in")) || Keyword(MakeArrayView(Comparisons)))
    {
        return Compared(Subject, Keyword(MakeArrayView(Comparisons)));
    }
    if (!Subject->Op.IsEmpty() || Subject->bNumber)
    {
        return Fail(TEXT("a comparison (== != < <= > >= in) after a value"));
    }
    if (const TCHAR* Relation = Keyword(MakeArrayView(Relations)))
    {
        ++Pos;
        TSharedPtr<FNode> Object = Operand();
        TSharedPtr<FNode> Out = Object ? Node(Relation, {Subject, Object}) : nullptr;
        if (Out && Word(TEXT("within")))
        {
            ++Pos;
            TSharedPtr<FNode> Distance = Number();
            Out = Distance ? Node(Relation, {Subject, Object, Distance}) : nullptr;
        }
        return Out;
    }
    if (const TCHAR* Predicate = Keyword(MakeArrayView(Predicates)))
    {
        ++Pos;
        return Node(Predicate, {Subject});
    }
    return Fail(TEXT("a relation (on, inside, nextTo, facing, near, looksLike), a comparison (== != < <= > >= in) or a predicate (exists, "
                     "hidden, visible, compiles)"));
}

// Subject in Low..High, or Subject Comparison Value (Comparison null: in); each end and the value a term.
TSharedPtr<FNode> FParser::Compared(const TSharedPtr<FNode>& Subject, const TCHAR* Comparison)
{
    ++Pos;
    if (!Comparison)
    {
        TSharedPtr<FNode> Low = Term();
        if (Low && !Symbol(TEXT("..")))
        {
            return Fail(TEXT("'..' between the two ends of the range"));
        }
        Pos += Low ? 1 : 0;
        TSharedPtr<FNode> High = Low ? Term() : nullptr;
        return High ? Node(TEXT("in"), {Subject, Low, High}) : nullptr;
    }
    TSharedPtr<FNode> Value = Term();
    return Value ? Node(Comparison, {Subject, Value}) : nullptr;
}

TSharedPtr<FNode> FParser::Number()
{
    if (Peek().Kind != EKind::Number)
    {
        return Fail(TEXT("a number"));
    }
    TSharedPtr<FNode> Out = MakeShared<FNode>();
    Out->bNumber = true;
    Out->Number = Tokens[Pos++].Number;
    return Out;
}

TSharedPtr<FNode> FParser::Operand()
{
    if (Peek().Kind == EKind::Number)
    {
        return Number();
    }
    TSharedPtr<FNode> Out = MakeShared<FNode>();
    do
    {
        Pos += Out->Path.Num() > 0 ? 1 : 0; // the dot
        if (Peek().Kind != EKind::Name && Peek().Kind != EKind::Quoted)
        {
            return Fail(Out->Path.Num() > 0 ? TEXT("a name after '.'") : TEXT("a name"));
        }
        Out->Path.Add(Tokens[Pos++].Value);
    } while (Symbol(TEXT(".")));
    return Out;
}
} // namespace Detail

namespace
{
FString Segment(const FString& Text)
{
    const bool bPlain = Text.Len() > 0 && Detail::IsNameChar(Text[0], true) &&
        Algo::AllOf(Text, [](TCHAR Ch) { return Detail::IsNameChar(Ch, false); });
    return bPlain ? Text : FString::Printf(TEXT("\"%s\""), *Text.Replace(TEXT("\""), TEXT("\\\"")));
}
} // namespace

bool Parse(const FString& Source, TSharedPtr<FNode>& OutRoot, FString& OutError)
{
    Detail::FParser Parser;
    if (!Detail::Lex(Source, Parser.Tokens, OutError))
    {
        return false;
    }
    OutRoot = Parser.Expression(0);
    if (OutRoot && Parser.Peek().Kind != Detail::EKind::End)
    {
        OutRoot = Parser.Fail(TEXT("and, or or the end"));
    }
    OutError = Parser.Error;
    return OutRoot.IsValid();
}

FString Print(const TSharedPtr<FNode>& Node)
{
    if (!Node.IsValid())
    {
        return FString();
    }
    if (Node->Op.IsEmpty())
    {
        if (Node->bNumber)
        {
            return FString::Printf(TEXT("%g"), Node->Number);
        }
        TArray<FString> Parts;
        for (const FString& Part : Node->Path)
        {
            Parts.Add(Segment(Part));
        }
        return FString::Join(Parts, TEXT("."));
    }
    TArray<FString> Parts = {Node->Op};
    for (const TSharedPtr<FNode>& Arg : Node->Args)
    {
        Parts.Add(Print(Arg));
    }
    return FString::Printf(TEXT("(%s)"), *FString::Join(Parts, TEXT(" ")));
}
} // namespace McpPratt
