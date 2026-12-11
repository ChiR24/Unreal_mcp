#include "Domains/Play/McpPlaytest.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"

#include "Domains/Debug/Contracts/McpContracts.h"
#include "Domains/Log/McpScriptErrors.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Foundation/Solvers/Pratt/McpPratt.h"
#include "GameFramework/Pawn.h"

namespace McpPlaytest
{
namespace PlaytestRunParts
{
constexpr int32 MaxTimeline = 50;
constexpr double ProgressCm = 10.0;  // nearer by less than this is no progress
constexpr double ReachHeight = 250.0; // the goal counts within this height too (a pawn's half height and a step)

// The way left to the goal along Route from the point of it nearest Here, looked for from the segment the pawn is on.
double WayLeft(FRun& Run, const FVector& Here)
{
    if (Run.Route.Num() < 2)
    {
        return FVector::Dist2D(Here, Run.Goal);
    }
    double Nearest = TNumericLimits<double>::Max();
    double Left = 0.0;
    double After = 0.0; // the length of the route past segment Index
    int32 On = Run.RouteAt;
    for (int32 Index = Run.Route.Num() - 2; Index >= Run.RouteAt; --Index)
    {
        const FVector A(Run.Route[Index].X, Run.Route[Index].Y, 0.0), B(Run.Route[Index + 1].X, Run.Route[Index + 1].Y, 0.0);
        const FVector OnIt = FMath::ClosestPointOnSegment(FVector(Here.X, Here.Y, 0.0), A, B);
        const double Off = FVector::Dist(OnIt, FVector(Here.X, Here.Y, 0.0));
        if (Off <= Nearest)
        {
            Nearest = Off;
            Left = FVector::Dist(OnIt, B) + After;
            On = Index;
        }
        After += FVector::Dist(A, B);
    }
    Run.RouteAt = On;
    return Left + FVector::Dist2D(Run.Route.Last(), Run.Goal);
}
} // namespace PlaytestRunParts

FString Advance(FRun& Run)
{
    using namespace PlaytestRunParts;
    UWorld* World = Run.World.Get();
    if (!World || !GEditor || McpHandlerUtils::GetPlayWorld() != World)
    {
        return TEXT("world_ended");
    }
    if (World->IsPaused())
    {
        return TEXT("paused"); // a pause menu or a title screen: nothing moves until it is lifted
    }
    const APawn* Pawn = Run.Pawn.Get();
    if (!Pawn)
    {
        return TEXT("pawn_lost"); // destroyed: below KillZ, mostly
    }
    ++Run.Frames;
    const double Now = World->GetTimeSeconds() - Run.StartGame;
    const FVector Here = Pawn->GetActorLocation();
    Run.Traveled += FVector::Dist(Here, Run.Last);
    Run.Last = Here;
    if (Now >= Run.NextSample && Run.Timeline.Num() < MaxTimeline)
    {
        TSharedPtr<FJsonObject> Sample = MakeShared<FJsonObject>();
        Sample->SetNumberField(TEXT("t"), McpRoundTo(Now, 100.0));
        Sample->SetArrayField(TEXT("location"), McpHandlerUtils::RoundedVectorToJsonArray(Here, 1.0));
        Run.Timeline.Add(MakeShared<FJsonValueObject>(Sample));
        Run.NextSample = Now + Run.Interval;
    }
    const double Distance = FVector::Dist2D(Here, Run.Goal);
    if (Distance <= Run.AcceptRadius && FMath::Abs(Here.Z - Run.Goal.Z) <= ReachHeight)
    {
        Run.ReachedAt = Now;
        return TEXT("reached");
    }
    if (Here.Z < Run.Start.Z - Run.FallCm)
    {
        return TEXT("fell");
    }
    Run.BestDistance = FMath::Min(Run.BestDistance, Distance);
    const double Left = WayLeft(Run, Here);
    if (Left < Run.BestLeft - ProgressCm)
    {
        Run.BestLeft = Left;
        Run.LastProgressGame = Now;
    }
    else if (Now - Run.LastProgressGame > Run.StuckSeconds)
    {
        return TEXT("stuck");
    }
    return Now > Run.MaxGameSeconds || FPlatformTime::Seconds() - Run.StartReal > Run.MaxRealSeconds ? TEXT("timeout") : FString();
}

TSharedPtr<FJsonObject> Judge(FRun& Run, const FString& Ended, FString& OutVerdict, FString& OutMessage)
{
    TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
    TArray<FString> Messages;
    const TArray<FString> Errors = FMcpScriptErrors::Get().LinesSince(Run.LogSince, Messages);
    TArray<TSharedPtr<FJsonValue>> CheckRows;
    bool bCheckFailed = false;
    bool bCheckUnknown = false;
    UWorld* World = Run.World.Get();
    // A check the game ended before (the leg is judged a tick after its end) is unknown: a reached goal is no pass then.
    const McpContracts::FVerdict Unjudged{FString(TEXT("unknown")), FString(TEXT("Play ended before the check was judged.")), nullptr};
    for (int32 Index = 0; Index < Run.Checks.Num(); ++Index)
    {
        const McpContracts::FVerdict Verdict = World ? McpContracts::Judge(Run.Checks[Index], World, nullptr) : Unjudged;
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("text"), Run.CheckTexts[Index]);
        Row->SetStringField(TEXT("verdict"), Verdict.Verdict);
        Row->SetStringField(TEXT("actual"), Verdict.Actual);
        CheckRows.Add(MakeShared<FJsonValueObject>(Row));
        bCheckFailed |= Verdict.Verdict == TEXT("failed");
        bCheckUnknown |= Verdict.Verdict == TEXT("unknown");
    }
    const bool bReached = Ended == TEXT("reached");
    const bool bLost = Ended == TEXT("stuck") || Ended == TEXT("fell") || Ended == TEXT("pawn_lost");
    OutVerdict = Ended == TEXT("world_ended") ? TEXT("error")
               : bLost || Errors.Num() > 0 || bCheckFailed ? TEXT("fail")
               : bReached && !bCheckUnknown ? TEXT("pass")
               : TEXT("inconclusive");
    OutMessage = OutVerdict == TEXT("pass") ? FString::Printf(TEXT("Pass: the goal was reached after %.1f s, every check held."), Run.ReachedAt)
               : OutVerdict == TEXT("error") ? FString(TEXT("Error: the game left this level during the leg (Play stopped or the level changed)."))
               : Errors.Num() > 0 ? FString::Printf(TEXT("Fail: %d script error(s) during the leg, first: %s"), Errors.Num(), *Errors[0])
               : bCheckFailed ? FString(TEXT("Fail: a check did not hold (checks)."))
               : bLost ? FString::Printf(TEXT("Fail: the pawn %s %.0f cm from the goal."), Ended == TEXT("stuck") ? TEXT("got stuck") : TEXT("fell"),
                                         Run.BestDistance)
               : Ended == TEXT("paused") ? FString(TEXT("Inconclusive: the game paused during the leg (a pause menu or title screen); resume it and run the leg again."))
               : FString(TEXT("Inconclusive: still on the way when time ran out, or a check could not be judged yet."));
    Result->SetStringField(TEXT("verdict"), OutVerdict);
    Result->SetStringField(TEXT("ended"), Ended);
    Result->SetArrayField(TEXT("checks"), CheckRows);
    TArray<TSharedPtr<FJsonValue>> ErrorRows = McpHandlerUtils::ToJsonStringArray(Errors);
    Result->SetArrayField(TEXT("scriptErrors"), ErrorRows);
    Result->SetArrayField(TEXT("timeline"), Run.Timeline);
    Result->SetArrayField(TEXT("last"), McpHandlerUtils::RoundedVectorToJsonArray(Run.Last, 1.0));
    Result->SetNumberField(TEXT("bestDistance"), FMath::RoundToDouble(Run.BestDistance));
    Result->SetNumberField(TEXT("traveled"), FMath::RoundToDouble(Run.Traveled));
    Result->SetNumberField(TEXT("frames"), Run.Frames);
    return Result;
}
} // namespace McpPlaytest
