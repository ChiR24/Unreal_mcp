// Copyright (c) 2025 EngineWire Contributors
//
// build_environment plan_road_network: the shortest network of roads joining sites, every road under the grade limit,
// round obstacles and with no turn tighter than the radius (each one plan_road's road). McpRoadNetwork's lazy Kruskal
// names the next road it needs; one is searched each editor tick, so the editor keeps drawing, until the network is
// settled or 25 s have gone, and the reply is sent then. Its proof is the network as laid: every road's grade measured
// on its lifted points, and the sites it joins.

#include "Domains/Environment/Roads/McpRoadGround.h"
#include "Domains/Environment/Roads/McpRoadNetwork.h"

#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "HAL/PlatformTime.h"
#include "Landscape.h"
#include "LandscapeProxy.h"

namespace McpRoadNetwork
{
namespace
{
constexpr double NetworkSeconds = 25.0;      // the whole plan, under the client's 30
constexpr double NetworkRoadSeconds = 8.0;   // one road's search

struct FNetworkRun
{
    TArray<FVector2D> Sites;
    McpRoadPlanning::FRoadAsk Ask;
    TUniquePtr<FPlanner> Planner;
    TMap<uint64, McpRoadPlanning::FRoadRoute> Roads;
    TArray<TSharedPtr<FJsonValue>> Refusals;
    double Start = 0.0;
    bool bStopped = false;
};

uint64 PairId(const FPair& Pair) { return static_cast<uint64>(Pair.A) << 32 | static_cast<uint32>(Pair.B); }

TSharedPtr<FJsonObject> NetworkReply(FNetworkRun& Run, FString& OutMessage)
{
    TArray<TSharedPtr<FJsonValue>> Roads, Calls;
    double Total = 0.0, Steepest = 0.0;
    for (const FPair& Pair : Run.Planner->Chosen())
    {
        const McpRoadPlanning::FRoadRoute& Road = Run.Roads[PairId(Pair)];
        TArray<TSharedPtr<FJsonValue>> Points, SplinePoints;
        for (const FVector& Point : Road.Points)
        {
            const TSharedPtr<FJsonObject> At = McpHandlerUtils::VectorToJson(FVector(McpRoundTo(Point.X, 1.0), McpRoundTo(Point.Y, 1.0), McpRoundTo(Point.Z, 1.0)));
            Points.Add(MakeShared<FJsonValueObject>(At));
            const TSharedPtr<FJsonObject> Spline = MakeShared<FJsonObject>();
            Spline->SetObjectField(TEXT("position"), At);
            SplinePoints.Add(MakeShared<FJsonValueObject>(Spline));
        }
        const TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
        Entry->SetNumberField(TEXT("from"), Pair.A);
        Entry->SetNumberField(TEXT("to"), Pair.B);
        Entry->SetNumberField(TEXT("lengthM"), McpRoundTo(Road.Laid.LengthCm / 100.0, 10.0));
        Entry->SetNumberField(TEXT("climbM"), McpRoundTo(Road.Laid.ClimbCm / 100.0, 10.0));
        Entry->SetNumberField(TEXT("maxGradePercent"), McpRoundTo(Road.Grade * 100.0, 10.0));
        Entry->SetArrayField(TEXT("points"), Points);
        Roads.Add(MakeShared<FJsonValueObject>(Entry));
        const TSharedPtr<FJsonObject> Slab = MakeShared<FJsonObject>();
        Slab->SetStringField(TEXT("name"), FString::Printf(TEXT("Road_%d_%d"), Pair.A, Pair.B));
        Slab->SetArrayField(TEXT("points"), SplinePoints);
        Slab->SetNumberField(TEXT("width"), Run.Ask.Width);
        Calls.Add(MakeShared<FJsonValueObject>(McpHandlerUtils::MakeExecuteCall(TEXT("build_environment"), TEXT("create_road_spline"), Slab)));
        Total += Road.Laid.LengthCm;
        Steepest = FMath::Max(Steepest, Road.Grade);
    }
    TArray<TSharedPtr<FJsonValue>> Groups;
    const TArray<TArray<int32>> Apart = Run.Planner->Groups();
    for (const TArray<int32>& Group : Apart)
    {
        TArray<TSharedPtr<FJsonValue>> Members;
        for (int32 Site : Group)
        {
            Members.Add(MakeShared<FJsonValueNumber>(Site));
        }
        Groups.Add(MakeShared<FJsonValueArray>(Members));
    }
    // The proof: what was laid, judged as laid. Every road under the limit on its lifted points, and the sites joined.
    const bool bWithin = Steepest <= Run.Ask.MaxGrade + 1e-6;
    const bool bJoined = Apart.Num() == 1;
    const TSharedPtr<FJsonObject> Proof = MakeShared<FJsonObject>();
    Proof->SetBoolField(TEXT("withinGrade"), bWithin);
    Proof->SetBoolField(TEXT("connected"), bJoined);
    Proof->SetNumberField(TEXT("steepestPercent"), McpRoundTo(Steepest * 100.0, 10.0));
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("verdict"), !bWithin ? TEXT("fail") : bJoined ? TEXT("pass") : TEXT("inconclusive"));
    Result->SetObjectField(TEXT("proof"), Proof);
    Result->SetBoolField(TEXT("connected"), bJoined);
    Result->SetArrayField(TEXT("groups"), Groups);
    Result->SetArrayField(TEXT("roads"), Roads);
    Result->SetArrayField(TEXT("nextCalls"), Calls);
    Result->SetArrayField(TEXT("refused"), Run.Refusals);
    Result->SetNumberField(TEXT("totalLengthM"), McpRoundTo(Total / 100.0, 10.0));
    Result->SetNumberField(TEXT("roadsSearched"), Run.Planner->Searches());
    Result->SetBoolField(TEXT("stopped"), Run.bStopped);
    Result->SetNumberField(TEXT("seconds"), McpRoundTo(FPlatformTime::Seconds() - Run.Start, 100.0));
    OutMessage = FString::Printf(TEXT("%d road(s), %.0f m in all, joining %d site(s) in %d group(s)%s; steepest %.1f%%. nextCalls lays each as a road slab."),
                                 Run.Planner->Chosen().Num(), Total / 100.0, Run.Sites.Num(), Apart.Num(),
                                 Run.bStopped ? TEXT(" (stopped at the time limit: some roads were not searched)") : TEXT(""), Steepest * 100.0);
    return Result;
}
} // namespace

bool HandlePlanRoadNetwork(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const TSharedRef<FNetworkRun> Run = MakeShared<FNetworkRun>();
    Run->Start = FPlatformTime::Seconds();
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    const TArray<TSharedPtr<FJsonValue>>* Sites = nullptr;
    if (World && Payload->TryGetArrayField(TEXT("sites"), Sites))
    {
        for (const TSharedPtr<FJsonValue>& Value : *Sites)
        {
            const TSharedPtr<FJsonObject> Site = Value->AsObject();
            FVector2D At;
            if (!Site.IsValid() || !Site->TryGetNumberField(TEXT("x"), At.X) || !Site->TryGetNumberField(TEXT("y"), At.Y))
            {
                Run->Sites.Reset();
                break;
            }
            Run->Sites.Add(At);
        }
    }
    bool bApart = Run->Sites.Num() >= 2 && Run->Sites.Num() <= 32;
    for (int32 A = 0; bApart && A < Run->Sites.Num(); ++A)
    {
        for (int32 B = A + 1; B < Run->Sites.Num(); ++B)
        {
            bApart &= FVector2D::Distance(Run->Sites[A], Run->Sites[B]) >= 100.0;
        }
    }
    if (!bApart)
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("sites are 2 to 32 {x, y} in world cm, each at least 1 m from every other."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    Run->Ask.MaxGrade = FMath::Clamp(GetJsonNumberField(Payload, TEXT("maxGradePercent"), 10.0), 1.0, 60.0) / 100.0;
    Run->Ask.Width = FMath::Clamp(GetJsonNumberField(Payload, TEXT("width"), 600.0), 100.0, 5000.0);
    Run->Ask.Radius = FMath::Clamp(GetJsonNumberField(Payload, TEXT("turnRadius"), 1500.0), 200.0, 20000.0);
    for (const FString& Name : McpGetStringListField(Payload, TEXT("groundActors"), TEXT("")))
    {
        AActor* Actor = FindActorByNameInWorldForMcp(World, Name, true);
        if (!Actor)
        {
            Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No actor '%s' to drive on."), *Name), TEXT("ACTOR_NOT_FOUND"));
            return true;
        }
        Run->Ask.Ground.Add(Actor);
    }
    Run->Planner = MakeUnique<FPlanner>(Run->Sites, FMath::Clamp(GetJsonIntField(Payload, TEXT("candidates"), 3), 1, 8));
    TWeakObjectPtr<UEngineWireSubsystem> WeakBridge(&Bridge);
    TWeakObjectPtr<UWorld> WeakWorld(World);
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakBridge, WeakWorld, Run, RequestId, Socket](float) -> bool {
        UEngineWireSubsystem* Self = WeakBridge.Get();
        UWorld* Live = WeakWorld.Get();
        if (!Self)
        {
            return false;
        }
        const double End = Run->Start + NetworkSeconds;
        FPair Pair;
        if (Live && FPlatformTime::Seconds() < End && Run->Planner->Next(Pair))
        {
            McpRoadPlanning::FRoadAsk Ask = Run->Ask;
            Ask.From = Run->Sites[Pair.A];
            Ask.To = Run->Sites[Pair.B];
            McpRoadPlanning::FRoadRoute Road;
            FString Error, Code;
            const double Now = FPlatformTime::Seconds();
            // No time spent on why a road failed: the next search may join the sites another way.
            if (McpRoadPlanning::PlanRoute(Live, Ask, Now, FMath::Min(Now + NetworkRoadSeconds, End), Now, Road, Error, Code))
            {
                Run->Planner->Resolve(Road.Laid.LengthCm);
                Run->Roads.Add(PairId(Pair), MoveTemp(Road));
            }
            else
            {
                Run->Planner->Resolve(-1.0);
                const TSharedPtr<FJsonObject> Refusal = MakeShared<FJsonObject>();
                Refusal->SetNumberField(TEXT("from"), Pair.A);
                Refusal->SetNumberField(TEXT("to"), Pair.B);
                Refusal->SetStringField(TEXT("code"), Code);
                Refusal->SetStringField(TEXT("reason"), Error);
                Run->Refusals.Add(MakeShared<FJsonValueObject>(Refusal));
            }
            return true;
        }
        Run->bStopped = !Live || FPlatformTime::Seconds() >= End;
        FString Message;
        const TSharedPtr<FJsonObject> Result = NetworkReply(*Run, Message);
        Self->RunLatentReply(RequestId, TEXT("build_environment plan_road_network"), [Self, Socket, RequestId, Message, Result]() { Self->SendAutomationResponse(Socket, RequestId, true, Message, Result); });
        return false;
    }), 0.0f);
    return true;
}
} // namespace McpRoadNetwork
