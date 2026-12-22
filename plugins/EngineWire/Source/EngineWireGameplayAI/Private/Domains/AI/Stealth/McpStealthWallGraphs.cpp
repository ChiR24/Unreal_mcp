// Copyright (c) 2025 EngineWire Contributors
// StealthCrossings(Of, Ears, Source): the walls of one actor a sound crosses, into StealthCrossed, operation for
// operation as Crossings in McpStealthSenses.cpp: each of its parts that blocks Visibility to queries is traced along
// the line on its complex collision, which meets front faces only, one entry on from the last (CrossStep past it),
// until none is left or a trace starts inside it; every entry is a wall.
#include "Domains/AI/Stealth/McpStealthGraphs.h"

#include "Components/PrimitiveComponent.h"

namespace McpStealth::Graph {
namespace {
const TCHAR *const WallPart = TEXT("/Script/Engine.PrimitiveComponent");
} // namespace

FSteps CrossingsFunction() {
  FWriter W(TEXT("sx"), TEXT("$fsx.then"));
  const FString Of = TEXT("$fsx.Of"), Ears = TEXT("$fsx.Ears"), Source = TEXT("$fsx.Source");
  W.Set(Vars::Crossed, TEXT("0"));
  const FString Dir = W.Pure(TEXT("GetDirectionUnitVector"), MathLib, {{TEXT("From"), Ears}, {TEXT("To"), Source}});
  const FString Parts = W.Pure(TEXT("K2_GetComponentsByClass"), ActorClass, {{TEXT("self"), Of}, {TEXT("ComponentClass"), WallPart}});
  W.ForEach(Parts, [&](const FString &Each) {
    const FString Part = CastTo(W, *UPrimitiveComponent::StaticClass(), Each);
    const FString Blocks = W.Op(TEXT("EqualEqual_ByteByte"), W.Pure(TEXT("GetCollisionResponseToChannel"), WallPart, {{TEXT("self"), Part}, {TEXT("Channel"), TEXT("ECC_Visibility")}}),
                                FString::FromInt(int32(ECR_Block))); // a byte pin takes the value, not the name
    W.If(And(W, IsValid(W, Part), And(W, W.Pure(TEXT("K2_IsQueryCollisionEnabled"), WallPart, {{TEXT("self"), Part}}), Blocks)));
    W.Set(Vars::CrossFrom, Ears);
    W.Set(Vars::Crossing, TEXT("true"));
    const FString Loop = W.Id();
    W.Feed(Loop, W.S.Node(Loop, TEXT("ForLoop")), {{TEXT("FirstIndex"), TEXT("1")}, {TEXT("LastIndex"), FString::FromInt(MaxWalls)}});
    W.Join(Loop);
    W.Open = {FWriter::PinOf(Loop, TEXT("LoopBody"))};
    W.If(W.Get(Vars::Crossing));
    const FString Ray = W.Call(TEXT("K2_LineTraceComponent"), WallPart, {{TEXT("self"), Part}, {TEXT("TraceStart"), W.Get(Vars::CrossFrom)}, {TEXT("TraceEnd"), Source},
                                                                         {TEXT("bTraceComplex"), TEXT("true")}, {TEXT("bShowTrace"), TEXT("false")}, {TEXT("bPersistentShowTrace"), TEXT("false")}});
    const FString Inside = W.Pure(TEXT("BreakHitResult"), StaticsLib, {{TEXT("Hit"), FWriter::PinOf(Ray, TEXT("OutHit"))}}, TEXT("bInitialOverlap"));
    const FString Done = W.If(And(W, FWriter::PinOf(Ray, TEXT("ReturnValue")), Not(W, Inside)));
    W.Add(Vars::Crossed, TEXT("1"));
    W.Set(Vars::CrossFrom, VAdd(W, FWriter::PinOf(Ray, TEXT("HitLocation")), W.Pure(TEXT("Multiply_VectorFloat"), MathLib, {{TEXT("A"), Dir}, {TEXT("B"), Num(CrossStep)}})));
    W.Open = {Done};
    W.Set(Vars::Crossing, TEXT("false"));
    W.Open = {FWriter::PinOf(Loop, TEXT("Completed"))};
  });
  return W.S;
}
} // namespace McpStealth::Graph
