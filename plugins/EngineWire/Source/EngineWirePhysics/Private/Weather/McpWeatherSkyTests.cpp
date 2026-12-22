// Copyright (c) 2025 EngineWire Contributors
//
// The sky test's rule in a world of its own, built of the engine's plane and cube (their collision one-sided triangles,
// as the engine cooks them): a street, a roof facing up over one end of it and a ceiling facing down over the other,
// with nothing over it. A trace meets a one-sided plane only on its face, so the ceiling is passed from above and met
// from below; each flake is traced down from the sky plane and back up from the site, so the roof and the ceiling both
// shelter the street under them, and the probe's flight, traced the same two ways, agrees. A sky box's inside, five
// planes facing in round all the rest, is a sky dome: passed through, the sky plane inside it, nested ones found
// outermost first; one that does not hold every other actor's footprint, or whose top is nearer the rest than the sky
// plane's 100 cm, is none and covers the street, as do a plane facing down over all the rest (a ceiling: nothing round
// its sides) and a solid lid, met from above. One whose sides lean in is the sky down to its rim, where the probe's
// flights would meet it, so no probe goes there.

#include "Weather/McpWeather.h"
#include "Weather/McpWeatherProbe.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "CollisionQueryParams.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Math/RotationMatrix.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWeatherShelterRuleTest, "EngineWire.Physics.Weather.ShelterRule", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWeatherSkyDomeTest, "EngineWire.Physics.Weather.SkyDome", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
const FVector WeatherTestOpen(0.0, 0.0, 0.0), WeatherTestUnderRoof(-1000.0, 0.0, 0.0), WeatherTestUnderCeiling(1000.0, 0.0, 0.0);

/** A world of its own: a street 40 m by 10 m, its top at z 0, and two planes 3 m square at z 300 over it, the roof at x
 *  -1000 facing up and the ceiling at x 1000 facing down (rolled over). Destroyed with it. */
struct FWeatherTestWorld
{
    UWorld* World = nullptr;
    UStaticMesh* Plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    AActor* Street = nullptr;
    AActor* Roof = nullptr;
    AActor* Ceiling = nullptr;

    FWeatherTestWorld()
    {
        World = UWorld::CreateWorld(EWorldType::Editor, false, MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("WeatherSkyTest")), nullptr, true);
        if (World)
        {
            World->GetOutermost()->SetFlags(RF_Transient);
        }
        Street = Place(Cube, FVector(0.0, 0.0, -10.0), FRotator::ZeroRotator, FVector(40.0, 10.0, 0.2));
        Roof = Place(Plane, FVector(-1000.0, 0.0, 300.0), FRotator::ZeroRotator, FVector(3.0));
        Ceiling = Place(Plane, FVector(1000.0, 0.0, 300.0), FRotator(0.0, 0.0, 180.0), FVector(3.0));
    }
    ~FWeatherTestWorld()
    {
        if (World)
        {
            World->DestroyWorld(false);
        }
    }
    FWeatherTestWorld(const FWeatherTestWorld&) = delete;
    FWeatherTestWorld& operator=(const FWeatherTestWorld&) = delete;

    bool Ready() const { return World && Street && Roof && Ceiling; }

    AActor* Place(UStaticMesh* Mesh, const FVector& At, const FRotator& Turn, const FVector& Scale) const
    {
        if (!World || !Mesh)
        {
            return nullptr;
        }
        FActorSpawnParameters Params;
        Params.ObjectFlags = RF_Transient;
        AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform(Turn, At, Scale), Params);
        if (Actor)
        {
            Actor->GetStaticMeshComponent()->SetStaticMesh(Mesh);
        }
        return Actor;
    }

    /** A sky box's inside: one actor of five of the planes facing in, a cube Half cm from its middle At to each face,
     *  open below. bTent leans its sides out 45 degrees under At, as the side of a round dome near its rim. */
    AActor* Shell(const FVector& At, double Half, bool bTent = false) const
    {
        const FVector Scale(Half / 50.0, Half / 50.0, 1.0);
        AActor* Box = Place(Plane, At + FVector(0.0, 0.0, Half), FRotator(0.0, 0.0, 180.0), Scale);
        if (!Box)
        {
            return nullptr;
        }
        for (const FVector& In : {FVector(-1.0, 0.0, 0.0), FVector(1.0, 0.0, 0.0), FVector(0.0, -1.0, 0.0), FVector(0.0, 1.0, 0.0)})
        {
            UStaticMeshComponent* Side = NewObject<UStaticMeshComponent>(Box, NAME_None, RF_Transient);
            Side->SetStaticMesh(Plane);
            Side->SetWorldTransform(FTransform(FRotationMatrix::MakeFromZ(bTent ? In - FVector::UpVector : In).Rotator(), At - In * Half, Scale));
            Side->RegisterComponent();
        }
        return Box;
    }

    /** The exposure of an upward site at At under the snow's default cone (64 directions), and the traces it took. */
    double Exposure(const FVector& At, double SkyZ, const TArray<const AActor*>& Ignore, int32& Traces) const
    {
        double Share = 0.0, Catch = 0.0;
        Traces = McpWeather::ExposureAt(*World, At, FVector::UpVector, McpWeather::SkyDirections(McpWeather::FPrecip(), 64), SkyZ, ECC_Visibility, Ignore, Share, Catch);
        return Share;
    }

    /** The share of a probe's flakes predicted to land on a 20 cm patch at At. */
    double Probe(const FVector& At, double SkyZ) const
    {
        McpWeather::FProbe Patch;
        Patch.Pos = At, Patch.HalfCm = 10.0;
        McpWeather::PredictProbe(*World, McpWeather::FPrecip(), SkyZ, ECC_Visibility, Patch);
        return Patch.Predicted;
    }
};
} // namespace

bool FMcpWeatherShelterRuleTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const FWeatherTestWorld T;
    if (!TestTrue(TEXT("a world of its own with the engine's plane and cube"), T.Ready()))
    {
        return false;
    }
    // the engine's own fact the rule rests on: a one-sided plane is met only on its face
    const FCollisionQueryParams Complex(SCENE_QUERY_STAT(McpWeatherSkyTest), true);
    TestFalse(TEXT("a trace down passes the ceiling's back"), T.World->LineTraceTestByChannel(FVector(1000.0, 0.0, 1000.0), FVector(1000.0, 0.0, 100.0), ECC_Visibility, Complex));
    TestTrue(TEXT("a trace up meets its face"), T.World->LineTraceTestByChannel(FVector(1000.0, 0.0, 100.0), FVector(1000.0, 0.0, 1000.0), ECC_Visibility, Complex));
    TestEqual(TEXT("no sky dome here: the street's footprint holds the planes', but it is below them"), McpWeather::SkyDomes(*T.World, ECC_Visibility, {}).Num(), 0);
    const AActor* By = nullptr;
    const double SkyZ = McpWeather::SkyTop(*T.World, ECC_Visibility, 0.0, {}, By);
    TestEqual(TEXT("the sky plane 100 cm over the planes"), SkyZ, 400.0, 1.0);
    TestTrue(TEXT("set by one of them"), By == T.Roof || By == T.Ceiling);
    int32 Traces = 0;
    TestEqual(TEXT("every flake reaches the open street"), T.Exposure(WeatherTestOpen, SkyZ, {}, Traces), 1.0);
    TestEqual(TEXT("each traced down and back up"), Traces, 128);
    TestEqual(TEXT("none reaches the street under the roof"), T.Exposure(WeatherTestUnderRoof, SkyZ, {}, Traces), 0.0);
    TestEqual(TEXT("each stopped on its way down"), Traces, 64);
    TestEqual(TEXT("none reaches the street under the ceiling, with no roof over it"), T.Exposure(WeatherTestUnderCeiling, SkyZ, {}, Traces), 0.0);
    TestEqual(TEXT("each passing its back on the way down and stopped on the way back up"), Traces, 128);
    TestEqual(TEXT("the probe's flakes all land on the open street"), T.Probe(WeatherTestOpen, SkyZ), 1.0);
    TestEqual(TEXT("and none under the roof"), T.Probe(WeatherTestUnderRoof, SkyZ), 0.0);
    TestEqual(TEXT("nor under the ceiling: its flight is traced back up too"), T.Probe(WeatherTestUnderCeiling, SkyZ), 0.0);
    return true;
}

bool FMcpWeatherSkyDomeTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const AActor* By = nullptr;
    int32 Traces = 0;
    {
        const FWeatherTestWorld T;
        const AActor* Over = T.Place(T.Plane, FVector(0.0, 0.0, 4000.0), FRotator(0.0, 0.0, 180.0), FVector(100.0, 100.0, 1.0));
        if (!TestTrue(TEXT("a world of its own under a plane 100 m square facing down"), T.Ready() && Over))
        {
            return false;
        }
        TestEqual(TEXT("a plane facing down over all the rest is a ceiling, no sky dome: nothing round its sides"), McpWeather::SkyDomes(*T.World, ECC_Visibility, {}).Num(), 0);
        const double SkyZ = McpWeather::SkyTop(*T.World, ECC_Visibility, 0.0, {}, By);
        TestTrue(TEXT("it sets the sky plane"), By == Over);
        TestEqual(TEXT("100 cm over it"), SkyZ, 4100.0, 1.0);
        TestEqual(TEXT("and covers the open street, each flake traced back up into it"), T.Exposure(WeatherTestOpen, SkyZ, {}, Traces), 0.0);
    }
    {
        const FWeatherTestWorld T;
        const AActor* Sky = T.Shell(FVector(0.0, 0.0, 2000.0), 3000.0);
        if (!TestTrue(TEXT("a world of its own inside a sky box 60 m wide, five planes facing in"), T.Ready() && Sky))
        {
            return false;
        }
        TArray<const AActor*> Domes = McpWeather::SkyDomes(*T.World, ECC_Visibility, {});
        TestTrue(TEXT("a one-sided shell round all the rest is a sky dome"), Domes.Num() == 1 && Domes[0] == Sky);
        double SkyZ = McpWeather::SkyTop(*T.World, ECC_Visibility, 0.0, Domes, By);
        TestEqual(TEXT("the sky plane lies inside it, 100 cm over the roof and the ceiling"), SkyZ, 400.0, 1.0);
        TestEqual(TEXT("every flake reaches the open street under it"), T.Exposure(WeatherTestOpen, SkyZ, Domes, Traces), 1.0);
        TestEqual(TEXT("the ceiling still shelters the street under it"), T.Exposure(WeatherTestUnderCeiling, SkyZ, Domes, Traces), 0.0);
        TestEqual(TEXT("the probe's flights start inside the dome and all land on the open street"), T.Probe(WeatherTestOpen, SkyZ), 1.0);
        const AActor* Outer = T.Shell(FVector(0.0, 0.0, 3000.0), 6000.0);
        Domes = McpWeather::SkyDomes(*T.World, ECC_Visibility, {});
        TestTrue(TEXT("nested domes, outermost first"), Outer && Domes.Num() == 2 && Domes[0] == Outer && Domes[1] == Sky);
        TestTrue(TEXT("a cube outside the inner one"), T.Place(T.Cube, FVector(4500.0, 0.0, 50.0), FRotator::ZeroRotator, FVector(1.0)) != nullptr);
        Domes = McpWeather::SkyDomes(*T.World, ECC_Visibility, {});
        TestTrue(TEXT("a shell that does not hold every other actor's footprint is no dome"), Domes.Num() == 1 && Domes[0] == Outer);
        SkyZ = McpWeather::SkyTop(*T.World, ECC_Visibility, 0.0, Domes, By);
        TestTrue(TEXT("it sets the sky plane"), By == Sky);
        TestEqual(TEXT("100 cm over its top"), SkyZ, 5100.0, 1.0);
        TestEqual(TEXT("and covers the open street"), T.Exposure(WeatherTestOpen, SkyZ, Domes, Traces), 0.0);
    }
    {
        const FWeatherTestWorld T;
        const AActor* Low = T.Shell(FVector(0.0, 0.0, -2650.0), 3000.0);
        if (!TestTrue(TEXT("a world of its own under a sky box whose top is 50 cm over the roof and the ceiling"), T.Ready() && Low))
        {
            return false;
        }
        const TArray<const AActor*> Domes = McpWeather::SkyDomes(*T.World, ECC_Visibility, {});
        TestEqual(TEXT("a shell the sky plane would lie outside of is no dome"), Domes.Num(), 0);
        const double SkyZ = McpWeather::SkyTop(*T.World, ECC_Visibility, 0.0, Domes, By);
        TestEqual(TEXT("so the analysis finds the open street covered"), T.Exposure(WeatherTestOpen, SkyZ, Domes, Traces), 0.0);
        TestEqual(TEXT("as the probe's flights, traced back up into the shell, do"), T.Probe(WeatherTestOpen, SkyZ), 0.0);
    }
    {
        // its side is 46 m out at the sky plane's height and 50 m out on the ground
        const FWeatherTestWorld T;
        const AActor* Tent = T.Shell(FVector(0.0, 0.0, 2000.0), 3000.0, true);
        const FVector Rim(4700.0, 0.0, 0.0);
        if (!TestTrue(TEXT("a world of its own in a sky tent, with a tile 3 m inside its rim"), T.Ready() && Tent && T.Place(T.Plane, Rim, FRotator::ZeroRotator, FVector(1.0))))
        {
            return false;
        }
        McpWeather::FField Field;
        Field.SkyIgnore = McpWeather::SkyDomes(*T.World, ECC_Visibility, {});
        TestTrue(TEXT("the tent is a sky dome"), Field.SkyIgnore.Num() == 1 && Field.SkyIgnore[0] == Tent);
        Field.SkyZ = McpWeather::SkyTop(*T.World, ECC_Visibility, 0.0, Field.SkyIgnore, By);
        TestEqual(TEXT("the sky plane 100 cm over the roof and the ceiling, outside the tent over the tile"), Field.SkyZ, 400.0, 1.0);
        TestEqual(TEXT("the tile sees all of the sky"), T.Exposure(Rim, Field.SkyZ, Field.SkyIgnore, Traces), 1.0);
        TestTrue(TEXT("but in the game its flakes meet the tent"), T.Probe(Rim, Field.SkyZ) < 0.5);
        McpWeather::FSite Site;
        Site.Normal = FVector::UpVector, Site.Area = 2500.0;
        Site.Pos = Rim;
        TestFalse(TEXT("so no probe goes there"), McpWeather::FlightsClear(McpWeather::FPrecip(), Field, Site, ECC_Visibility));
        Site.Pos = WeatherTestOpen;
        TestTrue(TEXT("one may on the open street, far from it"), McpWeather::FlightsClear(McpWeather::FPrecip(), Field, Site, ECC_Visibility));
        Field.SkyIgnore.Add(T.Street);
        TestTrue(TEXT("also when the street itself is passed through"), McpWeather::FlightsClear(McpWeather::FPrecip(), Field, Site, ECC_Visibility));
    }
    const FWeatherTestWorld T;
    const AActor* Lid = T.Place(T.Cube, FVector(0.0, 0.0, 2000.0), FRotator::ZeroRotator, FVector(100.0, 100.0, 0.1));
    if (!TestTrue(TEXT("a world of its own under a solid lid 100 m square"), T.Ready() && Lid))
    {
        return false;
    }
    const TArray<const AActor*> Domes = McpWeather::SkyDomes(*T.World, ECC_Visibility, {});
    TestEqual(TEXT("a solid lid over everything is no dome: a trace down meets it too"), Domes.Num(), 0);
    const double SkyZ = McpWeather::SkyTop(*T.World, ECC_Visibility, 0.0, Domes, By);
    TestTrue(TEXT("it sets the sky plane"), By == Lid);
    TestEqual(TEXT("100 cm over its top"), SkyZ, 2105.0, 1.0);
    TestEqual(TEXT("and covers the open street"), T.Exposure(WeatherTestOpen, SkyZ, Domes, Traces), 0.0);
    return true;
}
#endif
