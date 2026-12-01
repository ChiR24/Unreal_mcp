// Copyright (c) 2025 EngineWire Contributors
//
// The Blueprint e-graph's rewrite rules (McpBlueprintEGraph.h). Exact ones hold for every double, int32 and bool Kismet
// computes (x * 1 = x keeps -0 and NaN; integer identities hold under wrapping); fast-math ones hold in real arithmetic
// only, and are used where the function can be run before and after to check them.

#include "Domains/AssetWorkflow/EGraph/Blueprint/McpBlueprintEGraph.h"

namespace McpBlueprintEGraph
{
TArray<FMcpRewrite> Rules(const FRuleOptions& Options)
{
	TArray<FMcpRewrite> R;
	auto Rule = [&R](const TCHAR* Name, const TCHAR* Lhs, const TCHAR* Rhs) { R.Add(FMcpRewrite::Pattern(Name, Lhs, Rhs)); };

	// Commutativity: exact for IEEE addition and multiplication, min and max of non-NaN values, and every bool and int
	// operator listed (FMath::Min(a, b) is a < b ? a : b, which for a NaN is not symmetric, so DMin and DMax are left).
	for (const TCHAR* Op : {TEXT("DAdd"), TEXT("DMul"), TEXT("IAdd"), TEXT("IMul"), TEXT("IMin"), TEXT("IMax"), TEXT("And"), TEXT("Or"), TEXT("Xor"),
			 TEXT("DEq"), TEXT("DNe"), TEXT("IEq"), TEXT("INe")})
	{
		Rule(*FString::Printf(TEXT("commute-%s"), Op), *FString::Printf(TEXT("(%s ?a ?b)"), Op), *FString::Printf(TEXT("(%s ?b ?a)"), Op));
	}
	// Integer arithmetic is a ring modulo 2^32: associativity and distribution are exact.
	R.Append(FMcpRewrite::Both(TEXT("assoc-iadd"), TEXT("(IAdd ?a (IAdd ?b ?c))"), TEXT("(IAdd (IAdd ?a ?b) ?c)")));
	R.Append(FMcpRewrite::Both(TEXT("assoc-imul"), TEXT("(IMul ?a (IMul ?b ?c))"), TEXT("(IMul (IMul ?a ?b) ?c)")));
	R.Append(FMcpRewrite::Both(TEXT("distribute-imul"), TEXT("(IMul ?a (IAdd ?b ?c))"), TEXT("(IAdd (IMul ?a ?b) (IMul ?a ?c))")));
	Rule(TEXT("iadd-0"), TEXT("(IAdd ?a 0)"), TEXT("?a"));
	Rule(TEXT("isub-0"), TEXT("(ISub ?a 0)"), TEXT("?a"));
	Rule(TEXT("isub-self"), TEXT("(ISub ?a ?a)"), TEXT("0"));
	Rule(TEXT("imul-1"), TEXT("(IMul ?a 1)"), TEXT("?a"));
	Rule(TEXT("imul-0"), TEXT("(IMul ?a 0)"), TEXT("0"));
	Rule(TEXT("idiv-1"), TEXT("(IDiv ?a 1)"), TEXT("?a"));
	Rule(TEXT("imin-self"), TEXT("(IMin ?a ?a)"), TEXT("?a"));
	Rule(TEXT("imax-self"), TEXT("(IMax ?a ?a)"), TEXT("?a"));
	Rule(TEXT("iabs-twice"), TEXT("(IAbs (IAbs ?a))"), TEXT("(IAbs ?a)"));

	// Doubles, exact: the identities IEEE arithmetic keeps for every value.
	Rule(TEXT("dmul-1"), TEXT("(DMul ?a 1)"), TEXT("?a"));
	Rule(TEXT("ddiv-1"), TEXT("(DDiv ?a 1)"), TEXT("?a"));
	Rule(TEXT("dsub-0"), TEXT("(DSub ?a 0)"), TEXT("?a"));
	Rule(TEXT("dmin-self"), TEXT("(DMin ?a ?a)"), TEXT("?a"));
	Rule(TEXT("dmax-self"), TEXT("(DMax ?a ?a)"), TEXT("?a"));
	Rule(TEXT("dabs-twice"), TEXT("(DAbs (DAbs ?a))"), TEXT("(DAbs ?a)"));
	Rule(TEXT("dsquare-is-mul"), TEXT("(DSquare ?a)"), TEXT("(DMul ?a ?a)"));
	Rule(TEXT("dmul-self-is-square"), TEXT("(DMul ?a ?a)"), TEXT("(DSquare ?a)"));
	Rule(TEXT("dabs-square"), TEXT("(DSquare (DAbs ?a))"), TEXT("(DSquare ?a)"));
	// Kismet's Lerp is A + Alpha * (B - A), so this is the same arithmetic in the same order.
	Rule(TEXT("dlerp-expand"), TEXT("(DLerp ?a ?b ?t)"), TEXT("(DAdd ?a (DMul ?t (DSub ?b ?a)))"));

	// Selects and booleans.
	Rule(TEXT("dselect-same"), TEXT("(DSelect ?a ?a ?p)"), TEXT("?a"));
	Rule(TEXT("iselect-same"), TEXT("(ISelect ?a ?a ?p)"), TEXT("?a"));
	Rule(TEXT("dselect-true"), TEXT("(DSelect ?a ?b 1)"), TEXT("?a"));
	Rule(TEXT("dselect-false"), TEXT("(DSelect ?a ?b 0)"), TEXT("?b"));
	Rule(TEXT("iselect-true"), TEXT("(ISelect ?a ?b 1)"), TEXT("?a"));
	Rule(TEXT("iselect-false"), TEXT("(ISelect ?a ?b 0)"), TEXT("?b"));
	Rule(TEXT("dselect-not"), TEXT("(DSelect ?a ?b (Not ?p))"), TEXT("(DSelect ?b ?a ?p)"));
	Rule(TEXT("not-twice"), TEXT("(Not (Not ?a))"), TEXT("?a"));
	Rule(TEXT("and-true"), TEXT("(And ?a 1)"), TEXT("?a"));
	Rule(TEXT("and-false"), TEXT("(And ?a 0)"), TEXT("0"));
	Rule(TEXT("or-false"), TEXT("(Or ?a 0)"), TEXT("?a"));
	Rule(TEXT("or-true"), TEXT("(Or ?a 1)"), TEXT("1"));
	Rule(TEXT("and-self"), TEXT("(And ?a ?a)"), TEXT("?a"));
	Rule(TEXT("or-self"), TEXT("(Or ?a ?a)"), TEXT("?a"));
	Rule(TEXT("xor-self"), TEXT("(Xor ?a ?a)"), TEXT("0"));
	Rule(TEXT("xor-false"), TEXT("(Xor ?a 0)"), TEXT("?a"));
	Rule(TEXT("xor-true"), TEXT("(Xor ?a 1)"), TEXT("(Not ?a)"));
	R.Append(FMcpRewrite::Both(TEXT("de-morgan-and"), TEXT("(Not (And ?a ?b))"), TEXT("(Or (Not ?a) (Not ?b))")));
	R.Append(FMcpRewrite::Both(TEXT("de-morgan-or"), TEXT("(Not (Or ?a ?b))"), TEXT("(And (Not ?a) (Not ?b))")));
	// Integer comparisons are total orders: their negations are exact.
	Rule(TEXT("not-ilt"), TEXT("(Not (ILt ?a ?b))"), TEXT("(IGe ?a ?b)"));
	Rule(TEXT("not-ile"), TEXT("(Not (ILe ?a ?b))"), TEXT("(IGt ?a ?b)"));
	Rule(TEXT("not-igt"), TEXT("(Not (IGt ?a ?b))"), TEXT("(ILe ?a ?b)"));
	Rule(TEXT("not-ige"), TEXT("(Not (IGe ?a ?b))"), TEXT("(ILt ?a ?b)"));
	Rule(TEXT("not-ieq"), TEXT("(Not (IEq ?a ?b))"), TEXT("(INe ?a ?b)"));
	Rule(TEXT("not-ine"), TEXT("(Not (INe ?a ?b))"), TEXT("(IEq ?a ?b)"));
	Rule(TEXT("not-dne"), TEXT("(Not (DNe ?a ?b))"), TEXT("(DEq ?a ?b)"));
	Rule(TEXT("not-deq"), TEXT("(Not (DEq ?a ?b))"), TEXT("(DNe ?a ?b)"));
	Rule(TEXT("ilt-swap"), TEXT("(ILt ?a ?b)"), TEXT("(IGt ?b ?a)"));
	Rule(TEXT("igt-swap"), TEXT("(IGt ?a ?b)"), TEXT("(ILt ?b ?a)"));
	Rule(TEXT("dlt-swap"), TEXT("(DLt ?a ?b)"), TEXT("(DGt ?b ?a)"));
	Rule(TEXT("dgt-swap"), TEXT("(DGt ?a ?b)"), TEXT("(DLt ?b ?a)"));

	if (Options.bFastMath)
	{
		// Real-arithmetic identities: equal except for infinities, NaNs, signed zeros and rounding.
		R.Append(FMcpRewrite::Both(TEXT("assoc-dadd"), TEXT("(DAdd ?a (DAdd ?b ?c))"), TEXT("(DAdd (DAdd ?a ?b) ?c)")));
		R.Append(FMcpRewrite::Both(TEXT("assoc-dmul"), TEXT("(DMul ?a (DMul ?b ?c))"), TEXT("(DMul (DMul ?a ?b) ?c)")));
		R.Append(FMcpRewrite::Both(TEXT("distribute-dmul"), TEXT("(DMul ?a (DAdd ?b ?c))"), TEXT("(DAdd (DMul ?a ?b) (DMul ?a ?c))")));
		Rule(TEXT("dadd-0"), TEXT("(DAdd ?a 0)"), TEXT("?a"));
		Rule(TEXT("dmul-0"), TEXT("(DMul ?a 0)"), TEXT("0"));
		Rule(TEXT("dsub-self"), TEXT("(DSub ?a ?a)"), TEXT("0"));
		Rule(TEXT("dsub-is-add-neg"), TEXT("(DSub ?a ?b)"), TEXT("(DAdd ?a (DMul ?b -1))"));
		Rule(TEXT("dlerp-same"), TEXT("(DLerp ?a ?a ?t)"), TEXT("?a"));
		Rule(TEXT("dlerp-0"), TEXT("(DLerp ?a ?b 0)"), TEXT("?a"));
		Rule(TEXT("dlerp-1"), TEXT("(DLerp ?a ?b 1)"), TEXT("?b"));
		Rule(TEXT("dmul-neg1"), TEXT("(DMul ?a -1)"), TEXT("(DSub 0 ?a)"));
		Rule(TEXT("dsqrt-square"), TEXT("(DSqrt (DSquare ?a))"), TEXT("(DAbs ?a)"));
		Rule(TEXT("dmin-commute"), TEXT("(DMin ?a ?b)"), TEXT("(DMin ?b ?a)"));
		Rule(TEXT("dmax-commute"), TEXT("(DMax ?a ?b)"), TEXT("(DMax ?b ?a)"));
		Rule(TEXT("not-dlt"), TEXT("(Not (DLt ?a ?b))"), TEXT("(DGe ?a ?b)"));
		Rule(TEXT("not-dle"), TEXT("(Not (DLe ?a ?b))"), TEXT("(DGt ?a ?b)"));
		// x / c is x * (1 / c) when 1 / c is exact, which it is for a power of two.
		R.Add(FMcpRewrite::Dynamic(TEXT("ddiv-by-constant"), TEXT("(DDiv ?a ?c)"), [](FMcpEGraph& Graph, FMcpEClassId, const FMcpSubst& S) -> FMcpEClassId
		{
			const FMcpEClassData& C = Graph.Data(S[TEXT("?c")]);
			if (!C.bConst || C.Const.Num() != 1 || C.Const[0] == 0.0 || !FMath::IsFinite(1.0 / C.Const[0]))
			{
				return INDEX_NONE;
			}
			return Graph.AddOp(TEXT("DMul"), {S[TEXT("?a")], Graph.AddNum(1.0 / C.Const[0])});
		}));
	}
	else
	{
		// x / c = x * (1 / c) exactly when c is a power of two (the reciprocal is exact and so is the product).
		R.Add(FMcpRewrite::Dynamic(TEXT("ddiv-by-power-of-two"), TEXT("(DDiv ?a ?c)"), [](FMcpEGraph& Graph, FMcpEClassId, const FMcpSubst& S) -> FMcpEClassId
		{
			const FMcpEClassData& C = Graph.Data(S[TEXT("?c")]);
			if (!C.bConst || C.Const.Num() != 1 || C.Const[0] == 0.0)
			{
				return INDEX_NONE;
			}
			// A power of two has no mantissa bits; its reciprocal is a normal double when the biased exponent is 1..2045.
			uint64 Bits = 0;
			FMemory::Memcpy(&Bits, &C.Const[0], sizeof(Bits));
			const uint64 Biased = (Bits >> 52) & 0x7FF;
			if ((Bits & 0xFFFFFFFFFFFFFull) != 0 || Biased < 1 || Biased > 2045)
			{
				return INDEX_NONE;
			}
			return Graph.AddOp(TEXT("DMul"), {S[TEXT("?a")], Graph.AddNum(1.0 / C.Const[0])});
		}));
	}
	return R;
}
} // namespace McpBlueprintEGraph
