// Copyright (c) 2025 EngineWire Contributors
// The cover query asset: one option, a grid around the soldier projected onto the nav mesh, and seven tests in the
// order the model runs them (filters: reach, range, claims, cover; scores: move, flank, peek). Read back for the audit,
// which judges the asset as it stands.
#include "Domains/AI/Tactics/McpTactics.h"
#include "Domains/AI/Tactics/McpTacticsProps.h"

#include "EnvironmentQuery/Contexts/EnvQueryContext_Item.h"
#include "EnvironmentQuery/Contexts/EnvQueryContext_Querier.h"
#include "EnvironmentQuery/EnvQuery.h"
#include "EnvironmentQuery/EnvQueryOption.h"
#include "EnvironmentQuery/EnvQueryTest.h"
#include "EnvironmentQuery/Generators/EnvQueryGenerator_SimpleGrid.h"
#include "EnvironmentQuery/Tests/EnvQueryTest_Dot.h"
#include "EnvironmentQuery/Tests/EnvQueryTest_Trace.h"

namespace McpTactics {
namespace {
FString Path(const UClass &Class) { return Class.GetPathName(); }
// The distance test by its path: not every 5.x engine exports the class, and the path is the same on all of them.
UClass *DistanceTest() { return LoadClass<UEnvQueryTest>(nullptr, TEXT("/Script/AIModule.EnvQueryTest_Distance")); }

UEnvQueryTest &Test(UEnvQuery &Query, UEnvQueryOption &Option, UClass *Class, const TCHAR *Purpose, const TCHAR *Filter) {
  using namespace Props;
  UEnvQueryTest *T = NewObject<UEnvQueryTest>(&Query, Class);
  Put(*T, TEXT("TestPurpose"), Purpose);
  Put(*T, TEXT("FilterType"), Filter);
  Put(*T, TEXT("TestOrder"), FString::FromInt(Option.Tests.Num()));
  Option.Tests.Add(T);
  return *T;
}
void Scoring(UEnvQueryTest &T, double Weight, const TCHAR *Equation) {
  using namespace Props;
  Put(T, TEXT("ScoringEquation"), Equation);
  PutNumber(T, TEXT("ScoringFactor"), Weight);
}
UEnvQueryTest &Distance(UEnvQuery &Q, UEnvQueryOption &O, const UClass &To, const TCHAR *Purpose, const TCHAR *Filter) {
  using namespace Props;
  UEnvQueryTest &T = Test(Q, O, DistanceTest(), Purpose, Filter);
  Put(T, TEXT("TestMode"), TEXT("Distance3D"));
  Put(T, TEXT("DistanceTo"), Path(To));
  return T;
}
UEnvQueryTest &Trace(UEnvQuery &Q, UEnvQueryOption &O, const UClass &From, const TCHAR *Purpose, bool bWantsHit, double ItemZ, double ContextZ) {
  using namespace Props;
  UEnvQueryTest &T = Test(Q, O, UEnvQueryTest_Trace::StaticClass(), Purpose, TEXT("Match"));
  Put(T, TEXT("Context"), Path(From));
  Put(T, TEXT("TraceData"), TEXT("(TraceMode=GeometryByChannel,TraceChannel=TraceTypeQuery1,TraceShape=Line,bTraceComplex=False,bOnlyBlockingHits=True)"));
  Put(T, TEXT("BoolValue"), bWantsHit ? TEXT("(DefaultValue=True)") : TEXT("(DefaultValue=False)"));
  Put(T, TEXT("TraceFromContext"), TEXT("(DefaultValue=True)"));
  PutNumber(T, TEXT("ItemHeightOffset"), ItemZ);
  PutNumber(T, TEXT("ContextHeightOffset"), ContextZ);
  return T;
}

} // namespace

void WriteQuery(UEnvQuery &Query, const FSpec &Spec, UClass &ThreatContext, UClass &ClaimsContext) {
  using namespace Props;
  Query.Modify();
  Query.GetOptionsMutable().Reset();
  UEnvQueryOption *Option = NewObject<UEnvQueryOption>(&Query);
  UEnvQueryGenerator_SimpleGrid *Grid = NewObject<UEnvQueryGenerator_SimpleGrid>(&Query);
  PutNumber(*Grid, TEXT("GridSize"), Spec.GridHalf);
  PutNumber(*Grid, TEXT("SpaceBetween"), Spec.Space);
  Option->Generator = Grid;
  const UClass &Querier = *UEnvQueryContext_Querier::StaticClass();
  PutNumber(Distance(Query, *Option, Querier, TEXT("Filter"), TEXT("Maximum")), TEXT("FloatValueMax"), Spec.MaxMove);
  UEnvQueryTest &Range = Distance(Query, *Option, ThreatContext, TEXT("Filter"), TEXT("Range"));
  PutNumber(Range, TEXT("FloatValueMin"), Spec.MinThreat);
  PutNumber(Range, TEXT("FloatValueMax"), Spec.MaxThreat);
  PutNumber(Distance(Query, *Option, ClaimsContext, TEXT("Filter"), TEXT("Minimum")), TEXT("FloatValueMin"), Spec.Spacing);
  Trace(Query, *Option, ThreatContext, TEXT("Filter"), true, Spec.CrouchHeight, Spec.ThreatEye);
  Scoring(Distance(Query, *Option, Querier, TEXT("Score"), TEXT("Range")), Spec.MoveWeight, TEXT("InverseLinear"));
  UEnvQueryTest &Flank = Test(Query, *Option, UEnvQueryTest_Dot::StaticClass(), TEXT("Score"), TEXT("Range"));
  Put(Flank, TEXT("LineA"), FString::Printf(TEXT("(Rotation=%s,DirMode=Rotation)"), *Path(ThreatContext)));
  Put(Flank, TEXT("LineB"), FString::Printf(TEXT("(LineFrom=%s,LineTo=%s,DirMode=TwoPoints)"), *Path(ThreatContext), *Path(*UEnvQueryContext_Item::StaticClass())));
  Put(Flank, TEXT("TestMode"), TEXT("Dot2D"));
  Scoring(Flank, Spec.FlankWeight, TEXT("InverseLinear"));
  Scoring(Trace(Query, *Option, ThreatContext, TEXT("Score"), false, Spec.PeekHeight, Spec.ThreatEye), Spec.PeekWeight, TEXT("Linear"));
  Query.GetOptionsMutable().Add(Option);
  Query.MarkPackageDirty();
}

bool ReadQuery(const UEnvQuery &Query, FSpec &Out, UClass *&OutThreat, UClass *&OutClaims, FString &OutWhy) {
  using namespace Props;
  const TArray<UEnvQueryOption *> &Options = Query.GetOptions();
  const UEnvQueryOption *Option = Options.Num() == 1 ? Options[0] : nullptr;
  const UClass *Want[] = {DistanceTest(), DistanceTest(), DistanceTest(),
                          UEnvQueryTest_Trace::StaticClass(),    DistanceTest(), UEnvQueryTest_Dot::StaticClass(),
                          UEnvQueryTest_Trace::StaticClass()};
  bool bShape = Option && Option->Generator && Option->Generator->IsA<UEnvQueryGenerator_SimpleGrid>() && Option->Tests.Num() == UE_ARRAY_COUNT(Want);
  for (int32 I = 0; bShape && I < Option->Tests.Num(); ++I) {
    bShape = Option->Tests[I] && Option->Tests[I]->GetClass() == Want[I];
  }
  if (!bShape) {
    OutWhy = FString::Printf(TEXT("%s is not the cover query this compile writes (one grid option, three distance filters, a cover trace, a move "
                                  "score, a flank score and a peek score)"), *Query.GetName());
    return false;
  }
  const TArray<UEnvQueryTest *> &T = Option->Tests;
  Out.GridHalf = Number(*Option->Generator, TEXT("GridSize"));
  Out.Space = Number(*Option->Generator, TEXT("SpaceBetween"));
  Out.MaxMove = Number(*T[0], TEXT("FloatValueMax"));
  Out.MinThreat = Number(*T[1], TEXT("FloatValueMin"));
  Out.MaxThreat = Number(*T[1], TEXT("FloatValueMax"));
  Out.Spacing = Number(*T[2], TEXT("FloatValueMin"));
  Out.CrouchHeight = Number(*T[3], TEXT("ItemHeightOffset"));
  Out.ThreatEye = Number(*T[3], TEXT("ContextHeightOffset"));
  Out.MoveWeight = Number(*T[4], TEXT("ScoringFactor"));
  Out.FlankWeight = Number(*T[5], TEXT("ScoringFactor"));
  Out.PeekHeight = Number(*T[6], TEXT("ItemHeightOffset"));
  Out.PeekWeight = Number(*T[6], TEXT("ScoringFactor"));
  OutThreat = Cast<UClass>(ObjectOf(*T[3], TEXT("Context")));
  OutClaims = Cast<UClass>(ObjectOf(*T[2], TEXT("DistanceTo")));
  return true;
}
} // namespace McpTactics
