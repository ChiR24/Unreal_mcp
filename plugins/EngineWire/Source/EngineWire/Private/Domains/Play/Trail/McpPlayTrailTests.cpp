// McpPlayTrailTests.cpp: a Play of the user, fed by hand: a gap that swallows them three times, a hub they come back to, a door
// they stand at. And a real one, started as the editor's own button starts it, which get_last_play then tells of.

#include "Domains/Play/Trail/McpPlayTrail.h"
#include "Testing/McpIsolatedTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Domains/Play/McpPlaySession.h"
#include "Editor.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Pawn.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationEditorCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPlayTrailTest, "EngineWire.Play.Trail", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPlayTrailInPlayTest, "EngineWire.Play.TrailOfTheUser", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace PlayTrailTestParts
{
TSharedPtr<FJsonObject> Row(const TSharedPtr<FJsonObject>& Of, const TCHAR* Field, int32 Index = 0)
{
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    return Of.IsValid() && Of->TryGetArrayField(Field, Rows) && Rows && Rows->IsValidIndex(Index) ? (*Rows)[Index]->AsObject() : TSharedPtr<FJsonObject>();
}

double Across(const TSharedPtr<FJsonObject>& Of, const TCHAR* Field)
{
    const TArray<TSharedPtr<FJsonValue>>* At = nullptr;
    return Of.IsValid() && Of->TryGetArrayField(Field, At) && At && At->Num() == 3 ? (*At)[0]->AsNumber() : -1.0;
}
} // namespace PlayTrailTestParts

bool FMcpPlayTrailTest::RunTest(const FString& Parameters)
{
    using namespace PlayTrailTestParts;
    using McpPlayThrough::ELook;
    (void)Parameters;
    const TCHAR* const One = TEXT("/Game/Trail/L_One");
    McpPlayTrail::FTrail Trail;
    double Clock = 0.0;
    int32 Made = 0;
    const auto Go = [&](double Seconds, const TCHAR* Level, TFunctionRef<FVector(double)> Where, bool bOnGround = true)
    {
        for (double T = 0.0; T < Seconds; T += 0.1)
        {
            Clock += 0.1;
            Made += Trail.See(Clock, ELook::Running, Level, Where(T), false, bOnGround) ? 1 : 0;
        }
    };
    const auto Falls = [&] { Go(1.0, One, [](double T) { return FVector(3000.0 + 100.0 * T, 0.0, 90.0 - 3000.0 * T); }, false); };

    // Set down in the air above a marker at 950, which is none of the cubes they ran through.
    Go(6.0, One, [](double T) { return FVector(500.0 * T, 0.0, 90.0); });
    for (int32 Try = 0; Try < 3; ++Try)
    {
        Falls();
        Go(0.3, One, [](double) { return FVector(950.0, 0.0, 290.0); }, false);
        Go(2.0, One, [](double T) { return FVector(950.0 + 1000.0 * T, 0.0, 90.0); });
    }
    TArray<McpPlayTrail::FPlace> Places = Trail.Places();
    if (!TestTrue(FString::Printf(TEXT("a gap that swallows them three times is one place (%d, %d)"), Trail.Backs.Num(), Places.Num()), Trail.Backs.Num() == 3 && Places.Num() == 1 && Places[0].At.Num() == 3))
    {
        return false;
    }
    const McpPlayTrail::FPutBack& First = Places[0].First;
    TestTrue(TEXT("told with where they ended up, where they had left the ground, and where the game set them down"),
             First.From.Z < -2000.0 && First.LeftGround.IsSet() && FMath::IsNearlyEqual(First.LeftGround.GetValue().X, 2950.0, 60.0) && First.To.X == 950.0);
    TestTrue(TEXT("a pawn that is new but close by is a mount"), !Trail.Progress.IsAnother(FVector(2950.0, 100.0, 90.0)) && Trail.Progress.IsAnother(FVector(0.0, 0.0, 90.0)));

    Go(2.0, TEXT("/Game/Trail/L_Two"), [](double T) { return FVector(300.0 * T, 0.0, 90.0); });
    Go(2.0, One, [](double T) { return FVector(300.0 * T, 0.0, 90.0); });
    TestTrue(TEXT("a level come back to is a visit more and no death"), Trail.Visits.Num() == 3 && Trail.Backs.Num() == 3);
    Trail.See(Clock += 0.1, ELook::Running, One, FVector(0.0, 0.0, 90.0), true, true);
    TestTrue(TEXT("one begun again is"), Trail.Visits.Num() == 3 && Trail.Visits.Last().PutBack == 1 && Trail.Backs.Num() == 4);
    Go(20.0, One, [](double) { return FVector(100.0, 0.0, 90.0); });
    Go(1.0, TEXT("/Game/Trail/L_Two"), [](double T) { return FVector(300.0 * T, 0.0, 90.0); });
    TestTrue(TEXT("they stood at a door for twenty seconds, and it led on"), Made == 1 && Trail.Stops.Num() == 1 && Trail.Stops[0].bWentOn);
    bool bInOrder = Trail.Path.Num() > 15 && Trail.Path.Num() <= 40 && Trail.Path[0].Key < 0.2;
    for (int32 Index = 1; Index < Trail.Path.Num(); ++Index)
    {
        bInOrder &= Trail.Path[Index].Key > Trail.Path[Index - 1].Key;
    }
    TestTrue(FString::Printf(TEXT("the way of %.0f s is told in %d places"), Clock, Trail.Path.Num()), bInOrder);

    const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
    const FString Said = McpPlayTrail::Tell(Trail, *Data);
    const TSharedPtr<FJsonObject> Worst = Row(Data, TEXT("putBacks"));
    TestTrue(TEXT("the worst place first: ") + Said, Worst.IsValid() && Worst->GetNumberField(TEXT("times")) == 3.0 && Across(Worst, TEXT("leftGround")) > 2800.0 &&
             Said.Contains(TEXT("4 time(s), 3 of them from about the same place")) && Said.Contains(TEXT("L_Two")));
    TestTrue(TEXT("each visit with its own"), Row(Data, TEXT("levels"), 3).IsValid() && Row(Data, TEXT("levels"), 2)->GetNumberField(TEXT("putBack")) == 1.0);
    TestFalse(TEXT("no picture is offered of a level that is not open"), Data->HasField(TEXT("nextCall")));
    return true;
}

bool FMcpPlayTrailInPlayTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        AddInfo(TEXT("A Play runs already: nothing to test on."));
        return true;
    }
    const double Until = FPlatformTime::Seconds() + 90.0;
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false)); // theirs, as the editor's own button starts it
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Until, Step = 0, Next = uint64(0)]() mutable -> bool
    {
        UWorld* World = McpHandlerUtils::GetPlayWorld();
        APawn* Pawn = World && World->HasBegunPlay() ? McpPlaySession::ResolvePawn(World, FString()) : nullptr;
        if (!Pawn || GFrameCounter < Next)
        {
            return FPlatformTime::Seconds() > Until;
        }
        // To a place high up, away from it and back, as a game does it at a death; some looks at each.
        const double Along[] = {0.0, 3000.0, 0.0};
        if (Step < 3)
        {
            Pawn->SetActorLocation(FVector(Along[Step++], 0.0, 300000.0));
            Next = GFrameCounter + 5;
            return false;
        }
        GEditor->RequestEndPlayMap();
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Until] { return !McpHandlerUtils::IsPlaySessionRunning() || FPlatformTime::Seconds() > Until; }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this]() -> bool
    {
        using namespace PlayTrailTestParts;
        const auto Ask = [](const TCHAR* Tool, const TCHAR* Action)
        {
            const FString Id = FString(TEXT("trail-of-the-user-")) + Action;
            const TSharedPtr<FJsonObject> Call = MakeShared<FJsonObject>();
            Call->SetStringField(TEXT("action"), Action);
            Call->SetStringField(TEXT("subAction"), Action);
            return McpCaptureResponse(Id, [&] { GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, Tool, Call, nullptr); }, false);
        };
        const FMcpCapturedResponse Reply = Ask(TEXT("control_editor"), TEXT("get_last_play"));
        const TSharedPtr<FJsonObject> Told = McpHandlerUtils::GetObjectFieldOrNull(Reply.Result, TEXT("data"));
        const TSharedPtr<FJsonObject> Back = Row(Told, TEXT("putBacks"));
        TestTrue(TEXT("the Play just ended is told, with the one place the player was put back from: ") + Reply.Message,
                 Reply.bSuccess && Back.IsValid() && Back->GetNumberField(TEXT("times")) == 1.0 && Across(Back, TEXT("from")) > 2900.0 && FMath::Abs(Across(Back, TEXT("to"))) < 100.0);
        const TSharedPtr<FJsonObject> End = McpHandlerUtils::GetObjectFieldOrNull(Told, TEXT("end"));
        const TSharedPtr<FJsonObject> Eye = McpHandlerUtils::GetObjectFieldOrNull(McpHandlerUtils::GetObjectFieldOrNull(End, TEXT("camera")), TEXT("location"));
        TestTrue(TEXT("and with what the camera saw last"), Eye.IsValid() && FMath::IsNearlyEqual(Eye->GetNumberField(TEXT("z")), 300000.0, 1000.0));
        // The camera's 90 degrees go across 4:3; a project that keeps the height's angle shows more in a wide picture.
        const bool bWider = GetDefault<ULocalPlayer>()->AspectRatioAxisConstraint == AspectRatio_MaintainYFOV;
        const double Across = GetJsonNumberField(McpHandlerUtils::GetObjectFieldOrNull(End, TEXT("camera")), TEXT("fov"), 0.0);
        TestTrue(FString::Printf(TEXT("as wide as the player saw it (%.1f degrees)"), Across), bWider ? Across > 100.0 : FMath::IsNearlyEqual(Across, 90.0, 0.1));
        const TSharedPtr<FJsonObject> Next = McpHandlerUtils::GetObjectFieldOrNull(Told, TEXT("nextCall"));
        TestTrue(TEXT("a picture from there is one call away"), Next.IsValid() && McpHandlerUtils::GetObjectFieldOrNull(Next, TEXT("params")).IsValid());
        const TSharedPtr<FJsonObject> Short = McpHandlerUtils::GetObjectFieldOrNull(Ask(TEXT("inspect"), TEXT("get_editor_focus")).Result, TEXT("lastPlay"));
        TestTrue(TEXT("who asks what the user has in front of them hears that they played"), Short.IsValid() && Short->GetNumberField(TEXT("putBack")) == 1.0);
        FMcpCapabilityPrincipal Held;
        Held.Identity = TEXT("test:held");
        Held.AllowedPathPrefixes = {TEXT("/Game/TrailNobody")};
        const McpCapabilityPrincipal::FActiveRequestScope Scope(&Held);
        TestEqual(TEXT("a caller held to a folder is told of no Play in another"), McpPlayTrail::Known().Num(), 0);
        return true;
    }));
    return true;
}
#endif
