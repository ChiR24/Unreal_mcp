// Copyright (c) 2025 EngineWire Contributors
//
// audit_materials' judge (McpPerception.h): each surface's cells grouped by look (the brightest and dimmest channel of
// its base colour, its metallic, roughness and the lit view's brightest channel), each distinct look once with how
// many cells show it, and rule set pbr (Resources/Rules/pbr.dl) judging every surface in one run.

#include "Domains/Perception/McpPerception.h"

#include "Foundation/Datalog/McpRuleSets.h"

namespace McpPerception
{
int32 FPbrJudge::Add(const TArray<FColor>& Base, const TArray<float>& Metal, const TArray<float>& Rough, const TArray<FLinearColor>* Shown,
                     double OthersBlackShare)
{
    using McpDatalog::FValue;
    const int32 Id = Out.AddDefaulted();
    const int32 ShownCells = Shown ? Shown->Num() : 0;
    TMap<TTuple<uint8, uint8, float, float, float>, int32> Looks;
    for (int32 Cell = 0; Cell < Base.Num(); ++Cell)
    {
        const FColor& C = Base[Cell];
        const float Lit = Cell < ShownCells ? FMath::Max3((*Shown)[Cell].R, (*Shown)[Cell].G, (*Shown)[Cell].B) : -1.f;
        ++Looks.FindOrAdd(MakeTuple(FMath::Max3(C.R, C.G, C.B), FMath::Min3(C.R, C.G, C.B), Metal[Cell], Rough[Cell], Lit));
    }
    Facts.Add(TEXT("subject"), {FValue::Number(Id), FValue::Number(Base.Num()), FValue::Number(ShownCells), FValue::Float(OthersBlackShare)});
    for (const TPair<TTuple<uint8, uint8, float, float, float>, int32>& Look : Looks)
    {
        Facts.Add(TEXT("cell"), {FValue::Number(Id), FValue::Number(Look.Key.Get<0>()), FValue::Number(Look.Key.Get<1>()), FValue::Float(Look.Key.Get<2>()),
                                 FValue::Float(Look.Key.Get<3>()), FValue::Float(Look.Key.Get<4>()), FValue::Number(Look.Value)});
    }
    return Id;
}

bool FPbrJudge::Run(FString& OutError)
{
    using McpDatalog::FValue;
    // The thresholds as the 32-bit floats the cells hold.
    Facts.Add(TEXT("setting"), {FValue::Symbol(TEXT("metal")), FValue::Float(0.9f)});
    Facts.Add(TEXT("setting"), {FValue::Symbol(TEXT("partial")), FValue::Float(0.1f)});
    Facts.Add(TEXT("setting"), {FValue::Symbol(TEXT("mirror")), FValue::Float(0.05f)});
    Facts.Add(TEXT("setting"), {FValue::Symbol(TEXT("black")), FValue::Float(0.02f)}); // a channel this dim is black on any display
    McpDatalog::FEngine Rules;
    if (!McpRuleSets::Run(TEXT("pbr"), Facts, Rules, OutError))
    {
        return false;
    }
    for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("finding")))
    {
        Out[int32(Row[0].Int)].Add(Row[2].Text);
    }
    return true;
}

TArray<FString> PbrFindings(const TArray<FColor>& Base, const TArray<float>& Metal, const TArray<float>& Rough)
{
    FPbrJudge Judge;
    const int32 Id = Judge.Add(Base, Metal, Rough);
    FString Error;
    return Judge.Run(Error) ? Judge.Findings(Id) : TArray<FString>();
}

bool RendersBlack(const TArray<FLinearColor>& Shown, const TArray<FColor>& Base, double OthersBlackShare)
{
    TArray<float> Metal, Rough;
    Metal.Init(0.f, Base.Num());
    Rough.Init(0.5f, Base.Num());
    FPbrJudge Judge;
    const int32 Id = Judge.Add(Base, Metal, Rough, &Shown, OthersBlackShare);
    FString Error;
    return Judge.Run(Error) && Judge.Findings(Id).Contains(TEXT("renders_black"));
}
} // namespace McpPerception
