// Copyright (c) 2025 EngineWire Contributors
//
// The weather probe as a behaviour recipe (McpWeatherProbe.h), with plain engine nodes only, so it runs in a packaged
// game with no plugin code: random fall directions uniform over the flutter cone, random points on the patch, and the game's own
// line traces from the sky plane down and back up.

#include "Weather/McpWeatherProbe.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"

namespace McpWeather
{
namespace
{
using namespace McpRecipeSteps;
const FString ProbeCategory = TEXT("Weather Probe");
const TCHAR* const ProbeActorLib = TEXT("/Script/Engine.Actor");

FString VAdd(FWriter& W, const FString& A, const FString& B) { return W.Pure(TEXT("Add_VectorVector"), MathLib, {{TEXT("A"), A}, {TEXT("B"), B}}); }
FString VScale(FWriter& W, const FString& V, const FString& K) { return W.Pure(TEXT("Multiply_VectorFloat"), MathLib, {{TEXT("A"), V}, {TEXT("B"), K}}); }
FString Jitter(FWriter& W, const FString& Half)
{
    return W.Pure(TEXT("RandomFloatInRange"), MathLib, {{TEXT("Min"), W.Op(TEXT("Multiply_DoubleDouble"), Half, TEXT("-1.0"))}, {TEXT("Max"), Half}});
}

FSteps ProbeTick()
{
    FWriter W(TEXT("pt"), TEXT("$probe_tick.then"));
    W.ForRange(TEXT("1"), W.Get(ProbeVars::Flakes), [&W](const FString&) {
        // a point on the patch and a direction in the cone, each drawn once and kept for the flake's flight
        const FString Self = W.Self();
        const FString Half = W.Get(ProbeVars::HalfCm);
        const FString Fwd = W.Pure(TEXT("GetActorForwardVector"), ProbeActorLib, {{TEXT("self"), Self}});
        const FString Right = W.Pure(TEXT("GetActorRightVector"), ProbeActorLib, {{TEXT("self"), Self}});
        const FString At = W.Pure(TEXT("K2_GetActorLocation"), ProbeActorLib, {{TEXT("self"), Self}});
        W.Set(ProbeVars::Point, VAdd(W, At, VAdd(W, VScale(W, Fwd, Jitter(W, Half)), VScale(W, Right, Jitter(W, Half)))));
        // uniform in solid angle over the cone, as the compile's model draws them: cos(theta) uniform in [cos(cone), 1]
        // and the turn uniform about the axis (the engine's RandomUnitVectorInCone folds the polar angle, so it does not)
        const FString OneMinusCos = W.Op(TEXT("Subtract_DoubleDouble"), TEXT("1.0"), W.Get(ProbeVars::CosCone));
        W.Set(ProbeVars::CosT, W.Op(TEXT("Subtract_DoubleDouble"), TEXT("1.0"), W.Op(TEXT("Multiply_DoubleDouble"), W.Pure(TEXT("RandomFloat"), MathLib, {}), OneMinusCos)));
        W.Set(ProbeVars::Turn, W.Pure(TEXT("RandomFloatInRange"), MathLib, {{TEXT("Min"), TEXT("0.0")}, {TEXT("Max"), Num(2.0 * UE_DOUBLE_PI)}}));
        const FString CosT = W.Get(ProbeVars::CosT), Turn = W.Get(ProbeVars::Turn);
        const FString SinT = W.Pure(TEXT("Sqrt"), MathLib, {{TEXT("A"), W.Op(TEXT("Subtract_DoubleDouble"), TEXT("1.0"), W.Op(TEXT("Multiply_DoubleDouble"), CosT, CosT))}});
        const FString Across = VAdd(W, VScale(W, W.Get(ProbeVars::SkyX), W.Op(TEXT("Multiply_DoubleDouble"), SinT, W.Pure(TEXT("Cos"), MathLib, {{TEXT("A"), Turn}}))),
                                    VScale(W, W.Get(ProbeVars::SkyY), W.Op(TEXT("Multiply_DoubleDouble"), SinT, W.Pure(TEXT("Sin"), MathLib, {{TEXT("A"), Turn}}))));
        W.Set(ProbeVars::Dir, VAdd(W, VScale(W, W.Get(ProbeVars::Sky), CosT), Across));
        // from the sky plane along the direction, down to just past the point
        const FString Point = W.Get(ProbeVars::Point), Dir = W.Get(ProbeVars::Dir);
        const FString Rise = W.Op(TEXT("Subtract_DoubleDouble"), W.Get(ProbeVars::SkyZ), W.Pure(TEXT("BreakVector"), MathLib, {{TEXT("InVec"), Point}}, TEXT("Z")));
        const FString Up = W.Pure(TEXT("BreakVector"), MathLib, {{TEXT("InVec"), Dir}}, TEXT("Z"));
        const FString Start = VAdd(W, Point, VScale(W, Dir, W.Op(TEXT("Divide_DoubleDouble"), Rise, W.Pure(TEXT("FMax"), MathLib, {{TEXT("A"), Up}, {TEXT("B"), TEXT("0.001")}}))));
        const FString End = VAdd(W, Point, VScale(W, Dir, TEXT("-5.0")));
        const FString Trace = W.Call(TEXT("LineTraceSingle"), SystemLib,
                                     {{TEXT("Start"), Start}, {TEXT("End"), End}, {TEXT("TraceChannel"), TEXT("TraceTypeQuery1")}, {TEXT("bTraceComplex"), TEXT("true")},
                                      {TEXT("DrawDebugType"), TEXT("None")}, {TEXT("bIgnoreSelf"), TEXT("true")}});
        W.Set(ProbeVars::Launched, W.Op(TEXT("Add_DoubleDouble"), W.Get(ProbeVars::Launched), TEXT("1.0")));
        const FString Landing = W.Pure(TEXT("BreakHitResult"), TEXT("/Script/Engine.GameplayStatics"), {{TEXT("Hit"), FWriter::PinOf(Trace, TEXT("OutHit"))}}, TEXT("Location"));
        const FString Near = W.Op(TEXT("Less_DoubleDouble"), W.Pure(TEXT("Vector_Distance"), MathLib, {{TEXT("V1"), Landing}, {TEXT("V2"), W.Get(ProbeVars::Point)}}), Num(LandCm));
        W.If(W.Op(TEXT("BooleanAND"), FWriter::PinOf(Trace, TEXT("ReturnValue")), Near));
        // and back up from where it landed to where it started, as the compile traces it: a ceiling facing down, passed
        // on its back on the way down, stops it on the way up
        const FString Normal = W.Pure(TEXT("BreakHitResult"), TEXT("/Script/Engine.GameplayStatics"), {{TEXT("Hit"), FWriter::PinOf(Trace, TEXT("OutHit"))}}, TEXT("ImpactNormal"));
        const FString Back = W.Call(TEXT("LineTraceSingle"), SystemLib,
                                    {{TEXT("Start"), VAdd(W, Landing, VScale(W, Normal, Num(SiteLiftCm)))}, {TEXT("End"), Start}, {TEXT("TraceChannel"), TEXT("TraceTypeQuery1")},
                                     {TEXT("bTraceComplex"), TEXT("true")}, {TEXT("DrawDebugType"), TEXT("None")}, {TEXT("bIgnoreSelf"), TEXT("true")}});
        W.If(W.Pure(TEXT("Not_PreBool"), MathLib, {{TEXT("A"), FWriter::PinOf(Back, TEXT("ReturnValue"))}}));
        W.Set(ProbeVars::Landed, W.Op(TEXT("Add_DoubleDouble"), W.Get(ProbeVars::Landed), TEXT("1.0")));
    });
    W.Set(ProbeVars::Fraction, W.Op(TEXT("Divide_DoubleDouble"), W.Get(ProbeVars::Landed), W.Pure(TEXT("FMax"), MathLib, {{TEXT("A"), W.Get(ProbeVars::Launched)}, {TEXT("B"), TEXT("1.0")}})));
    return W.S;
}
} // namespace

TSharedPtr<FJsonObject> ProbeRecipe(int32 Flakes)
{
    const TSharedPtr<FJsonObject> Hook = MakeShared<FJsonObject>();
    Hook->SetStringField(TEXT("id"), TEXT("probe_tick"));
    Hook->SetStringField(TEXT("event"), TEXT("ReceiveTick"));
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("description"), TEXT("Weather probe: drops random flakes from the sky plane through the precipitation's flutter cone onto its surface patch, counting those that reach it and trace back up to where they started."));
    Out->SetStringField(TEXT("tag"), ProbeTag);
    Out->SetArrayField(TEXT("variables"), {
        Variable(ProbeVars::Sky, TEXT("Vector"), TEXT("(X=0,Y=0,Z=1)"), true, ProbeCategory),
        Variable(ProbeVars::SkyX, TEXT("Vector"), TEXT("(X=1,Y=0,Z=0)"), true, ProbeCategory),
        Variable(ProbeVars::SkyY, TEXT("Vector"), TEXT("(X=0,Y=1,Z=0)"), true, ProbeCategory),
        Variable(ProbeVars::CosCone, TEXT("Double"), TEXT("0.9659258262890683"), true, ProbeCategory),
        Variable(ProbeVars::SkyZ, TEXT("Double"), TEXT("10000.0"), true, ProbeCategory),
        Variable(ProbeVars::HalfCm, TEXT("Double"), TEXT("10.0"), true, ProbeCategory),
        Variable(ProbeVars::Flakes, TEXT("Int"), FString::FromInt(Flakes), true, ProbeCategory),
        Variable(ProbeVars::Point, TEXT("Vector"), FString(), false, ProbeCategory),
        Variable(ProbeVars::Dir, TEXT("Vector"), FString(), false, ProbeCategory),
        Variable(ProbeVars::CosT, TEXT("Double"), TEXT("1.0"), false, ProbeCategory),
        Variable(ProbeVars::Turn, TEXT("Double"), TEXT("0.0"), false, ProbeCategory),
        Variable(ProbeVars::Launched, TEXT("Double"), TEXT("0.0"), false, ProbeCategory),
        Variable(ProbeVars::Landed, TEXT("Double"), TEXT("0.0"), false, ProbeCategory),
        Variable(ProbeVars::Fraction, TEXT("Double"), TEXT("0.0"), false, ProbeCategory)});
    Out->SetArrayField(TEXT("hooks"), {MakeShared<FJsonValueObject>(Hook)});
    Out->SetArrayField(TEXT("eventGraph"), ProbeTick().Out);
    return Out;
}
} // namespace McpWeather
