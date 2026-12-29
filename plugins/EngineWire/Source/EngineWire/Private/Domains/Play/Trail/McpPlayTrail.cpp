#include "Domains/Play/Trail/McpPlayTrail.h"

#include "Containers/Ticker.h"
#include "Domains/ControlActor/Motion/McpMotionPoints.h"
#include "Domains/Play/McpPlaySession.h"
#include "Editor.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/Viewport/McpPlayerPicture.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PawnMovementComponent.h"
#include "GameFramework/PlayerController.h"

namespace McpPlayTrail
{
namespace TrailParts // named: a unity blob merges files, and anonymous helper names collide
{
constexpr int32 MaxTrails = 8;
constexpr int32 MaxPath = 40;        // thinned to half of it when full
constexpr double StuckSeconds = 15.0; // somebody who looks around for a moment is not held up
constexpr double SamePlaceCm = 400.0;

TArray<FTrail> GTrails; // the running Play's, or the last one's, at the end

/** What the last look saw of the Play that GTrails.Last() is about. */
struct FSeen
{
    TWeakObjectPtr<UGameInstance> Game; // lives from Play's start to its end, through every level
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<APawn> Pawn;
    FString Level;
    double Began = 0.0, Real = 0.0, GameTime = 0.0;
};
FSeen GSeen;
FTSTicker::FDelegateHandle GTicks;

void Begin(UGameInstance* Game)
{
    if (GTrails.Num() > 0 && !GTrails.Last().bTheirs)
    {
        GTrails.Pop(); // a call's own, which would push out the user's
    }
    if (GTrails.Num() > MaxTrails)
    {
        GTrails.RemoveAt(0); // the one that begins stands beside them: it may be a call's
    }
    GTrails.AddDefaulted_GetRef().bByCall = McpPlaySession::RunsForCall();
    GSeen = FSeen();
    GSeen.Game = Game;
    GSeen.Began = GSeen.Real = FPlatformTime::Seconds();
}

// In every frame of somebody's game: a few pointers and one look into a set, nothing loaded and nothing changed.
void Look()
{
    const McpCapabilityPrincipal::FActiveRequestScope Nobody(nullptr); // whoever's call this frame falls into
    UWorld* World = McpHandlerUtils::GetPlayWorld();
    UGameInstance* Game = World && World->HasBegunPlay() && !GEditor->bIsSimulatingInEditor ? World->GetGameInstance() : nullptr;
    const APlayerController* Player = Game ? World->GetFirstPlayerController() : nullptr;
    if (!Player)
    {
        return; // no Play, one without a player, or a level on its way
    }
    if (GSeen.Game.Get() != Game)
    {
        Begin(Game);
    }
    FTrail& Trail = GTrails.Last();
    Trail.bTheirs = Trail.bTheirs || McpPlaySession::UserPlays();
    const bool bAnotherWorld = GSeen.World.Get() != World;
    if (bAnotherWorld)
    {
        GSeen.World = World;
        GSeen.Level = UWorld::RemovePIEPrefix(World->GetOutermost()->GetName());
        GSeen.GameTime = -1.0;
    }
    const double Real = FPlatformTime::Seconds();
    // As play_through takes it: a clock slowed to a hundredth stands still as well.
    const bool bPaused = !bAnotherWorld && World->GetTimeSeconds() - GSeen.GameTime <= 0.01 * (Real - GSeen.Real);
    GSeen.Real = Real;
    GSeen.GameTime = World->GetTimeSeconds();
    if (Player->PlayerCameraManager)
    {
        Player->GetPlayerViewPoint(Trail.Eye, Trail.Facing);
        Trail.Fov = McpPlayerAngleAcross(*Player, FIntPoint(1280, 720)); // the size its picture is asked for (Tell)
    }
    APawn* Pawn = Player->GetPawn();
    const FVector Place = Pawn ? Pawn->GetActorLocation() : FVector::ZeroVector;
    const bool bAnother = bAnotherWorld || (Pawn && GSeen.Pawn.Get() != Pawn && Trail.Progress.IsAnother(Place));
    const UPawnMovementComponent* Moves = Pawn ? Pawn->GetMovementComponent() : nullptr;
    GSeen.Pawn = Pawn;
    const auto State = !Pawn ? McpPlayThrough::ELook::NoPawn : bPaused ? McpPlayThrough::ELook::Paused : McpPlayThrough::ELook::Running;
    if (Trail.See(Real - GSeen.Began, State, GSeen.Level, Place, bAnother, Moves && Moves->IsMovingOnGround(), Pawn ? Pawn->GetVelocity().Size() : 0.0))
    {
        Trail.Against.SetNum(Trail.Stops.Num() + Trail.Progress.Stops.Num());
        Trail.Against.Last() = Pawn && !bPaused ? McpStandsAgainst(*Pawn) : FString();
    }
}
} // namespace TrailParts

bool FTrail::See(double Now, McpPlayThrough::ELook Look, const FString& Level, const FVector& Place, bool bAnother, bool bOnGround, double Speed)
{
    if (Visits.Num() == 0 || Visits.Last().Level != Level)
    {
        if (Progress.IsStopped())
        {
            Progress.Stops.Last().bWentOn = true;
        }
        Stops.Append(Progress.Stops);
        Where.Reset();
        LeftGround.Reset();
        Progress = McpPlayThrough::FProgress();
        Progress.StuckSeconds = TrailParts::StuckSeconds;
        Visits.Add({Level, Now, 0});
    }
    Seconds = Now;
    const bool bStops = Progress.See(Now, Look, Level, Place, bAnother, Speed);
    if (Look == McpPlayThrough::ELook::NoPawn)
    {
        return bStops;
    }
    if (Progress.PutBack > Visits.Last().PutBack)
    {
        Visits.Last().PutBack = Progress.PutBack;
        Backs.Add({Level, Where.Get(Place), Place, LeftGround, Now});
        LeftGround.Reset();
    }
    Where = Place;
    if (bOnGround)
    {
        LeftGround = Place;
    }
    if (Now >= NextPath)
    {
        if (Path.Num() == TrailParts::MaxPath)
        {
            for (int32 Index = Path.Num() - 1; Index > 0; Index -= 2)
            {
                Path.RemoveAt(Index);
            }
            PathEvery *= 2.0;
        }
        Path.Emplace(Now, Place);
        NextPath = Now + PathEvery;
    }
    return bStops;
}

TArray<FPlace> FTrail::Places() const
{
    TArray<FPlace> Out;
    for (const FPutBack& Back : Backs)
    {
        FPlace* Same = Out.FindByPredicate([&Back](const FPlace& Each)
        {
            return Each.First.Level == Back.Level && FVector::Dist(Each.First.From, Back.From) < TrailParts::SamePlaceCm;
        });
        if (!Same)
        {
            Same = &Out.AddDefaulted_GetRef();
            Same->First = Back;
        }
        Same->At.Add(Back.At);
    }
    Out.StableSort([](const FPlace& A, const FPlace& B) { return A.At.Num() > B.At.Num(); });
    return Out;
}

void Watch(bool bOn)
{
    using namespace TrailParts;
    FTSTicker::GetCoreTicker().RemoveTicker(GTicks);
    GTicks.Reset();
    if (bOn)
    {
        GTicks = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float) { Look(); return true; }), 0.0f);
    }
}

TArray<const FTrail*> Known()
{
    TArray<const FTrail*> Out;
    for (int32 Index = TrailParts::GTrails.Num() - 1; Index >= 0 && Out.Num() < TrailParts::MaxTrails; --Index)
    {
        const FTrail& Trail = TrailParts::GTrails[Index];
        if (Trail.bTheirs && !Trail.Visits.ContainsByPredicate([](const FVisit& Visit) { return !McpCapabilityPrincipal::ActiveRequestPermitsPath(Visit.Level); }))
        {
            Out.Add(&Trail); // mcp-cap: reported plays
        }
    }
    return Out;
}

bool Runs(const FTrail& Trail)
{
    using namespace TrailParts;
    const UWorld* World = McpHandlerUtils::GetPlayWorld();
    return World && GTrails.Num() > 0 && &Trail == &GTrails.Last() && GSeen.Game.Get() == World->GetGameInstance();
}
} // namespace McpPlayTrail
