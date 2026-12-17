// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"
#include "Fire/McpFireModel.h"

// The fire model's number type for the director Blueprint (McpFireRecipe.cpp): a value is a literal or a pure node's
// output pin, and arithmetic on it writes Kismet math nodes, so McpFireModel.h's formulas, written once, become the
// graph the running game evaluates. Literals fold into literals; x * 1, x + 0 and the like write nothing.
namespace McpFire
{
struct FExpr
{
    McpRecipeSteps::FWriter* W = nullptr;
    FString Pin;
    double Value = 0.0;

    FExpr() = default;
    FExpr(double V) : Value(V) {}
    FExpr(McpRecipeSteps::FWriter& InW, const FString& InPin) : W(&InW), Pin(InPin) {}
    bool IsConst() const { return W == nullptr; }
    bool Is(double V) const { return IsConst() && Value == V; }
    FString Ref() const { return W ? Pin : McpRecipeSteps::Num(Value); }
};

inline FExpr Node1(const TCHAR* Fn, const TCHAR* In, const FExpr& A, double (*Fold)(double))
{
    return A.IsConst() ? FExpr(Fold(A.Value)) : FExpr(*A.W, A.W->Pure(Fn, McpRecipeSteps::MathLib, {{In, A.Ref()}}));
}
inline FExpr Node2(const TCHAR* Fn, const TCHAR* InA, const TCHAR* InB, const FExpr& A, const FExpr& B, double (*Fold)(double, double))
{
    if (A.IsConst() && B.IsConst())
    {
        return FExpr(Fold(A.Value, B.Value));
    }
    McpRecipeSteps::FWriter& W = A.W ? *A.W : *B.W;
    return FExpr(W, W.Pure(Fn, McpRecipeSteps::MathLib, {{InA, A.Ref()}, {InB, B.Ref()}}));
}

inline FExpr operator+(const FExpr& A, const FExpr& B)
{
    return A.Is(0.0) ? B : B.Is(0.0) ? A : Node2(TEXT("Add_DoubleDouble"), TEXT("A"), TEXT("B"), A, B, [](double X, double Y) { return X + Y; });
}
inline FExpr operator-(const FExpr& A, const FExpr& B)
{
    return B.Is(0.0) ? A : Node2(TEXT("Subtract_DoubleDouble"), TEXT("A"), TEXT("B"), A, B, [](double X, double Y) { return X - Y; });
}
inline FExpr operator*(const FExpr& A, const FExpr& B)
{
    if (A.Is(0.0) || B.Is(0.0))
    {
        return FExpr(0.0);
    }
    return A.Is(1.0) ? B : B.Is(1.0) ? A : Node2(TEXT("Multiply_DoubleDouble"), TEXT("A"), TEXT("B"), A, B, [](double X, double Y) { return X * Y; });
}
inline FExpr operator/(const FExpr& A, const FExpr& B)
{
    return B.Is(1.0) ? A : Node2(TEXT("Divide_DoubleDouble"), TEXT("A"), TEXT("B"), A, B, [](double X, double Y) { return X / Y; });
}

inline FExpr FireExp(const FExpr& A) { return Node1(TEXT("Exp"), TEXT("A"), A, [](double X) { return std::exp(X); }); }
inline FExpr FireSqrt(const FExpr& A) { return Node1(TEXT("Sqrt"), TEXT("A"), A, [](double X) { return std::sqrt(FMath::Max(0.0, X)); }); }
/** Base^Exp for Base >= 0, Exp > 0, as the model uses it. */
inline FExpr FirePow(const FExpr& A, const FExpr& P)
{
    return P.Is(1.0) ? A : Node2(TEXT("MultiplyMultiply_FloatFloat"), TEXT("Base"), TEXT("Exp"), A, P, [](double X, double Y) { return X > 0.0 ? std::pow(X, Y) : 0.0; });
}
inline FExpr Min(const FExpr& A, const FExpr& B) { return Node2(TEXT("FMin"), TEXT("A"), TEXT("B"), A, B, [](double X, double Y) { return FMath::Min(X, Y); }); }
inline FExpr Max(const FExpr& A, const FExpr& B) { return Node2(TEXT("FMax"), TEXT("A"), TEXT("B"), A, B, [](double X, double Y) { return FMath::Max(X, Y); }); }
inline FExpr Clamp(const FExpr& X, const FExpr& Lo, const FExpr& Hi)
{
    if (X.IsConst() && Lo.IsConst() && Hi.IsConst())
    {
        return FExpr(FMath::Clamp(X.Value, Lo.Value, Hi.Value));
    }
    McpRecipeSteps::FWriter& W = X.W ? *X.W : Lo.W ? *Lo.W : *Hi.W;
    return FExpr(W, W.Pure(TEXT("FClamp"), McpRecipeSteps::MathLib, {{TEXT("Value"), X.Ref()}, {TEXT("Min"), Lo.Ref()}, {TEXT("Max"), Hi.Ref()}}));
}

inline FExpr MoistureDamping(const FExpr& R) { return MoistureDampingOf(Clamp(R, FExpr(0.0), FExpr(1.0))); }
inline FExpr LengthToWidth(const FExpr& Mph) { return LengthToWidthOf(Max(FExpr(0.0), Mph)); }
inline FExpr EllipseFactor(const FExpr& E, const FExpr& C) { return EllipseFactorOf(E, C); }
} // namespace McpFire
