// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Inspect/Flicker/McpFlickerView.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraActor.h"
#include "Components/StaticMeshComponent.h"
#include "Domains/MaterialAuthoring/McpMatPrivate.h"
#include "Domains/Play/McpPlaySession.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"
#include "GameFramework/PlayerController.h"
#include "MaterialEditingLibrary.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "PreviewScene.h"
#include "ShaderCompiler.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpFlickerMapTest, "EngineWire.Inspect.Flicker.Measure",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpFlickerSurfacesTest, "EngineWire.Inspect.Flicker.Surfaces",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpFlickerPictureTest, "EngineWire.Inspect.Flicker.Picture",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpFlickerGameTest, "EngineWire.Inspect.Flicker.Game",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace FlickerTests
{
AStaticMeshActor* Cube(UWorld& World, const FVector& At, const FVector& Scale)
{
    AStaticMeshActor* Actor = World.SpawnActor<AStaticMeshActor>();
    Actor->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
    Actor->GetStaticMeshComponent()->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    Actor->SetActorScale3D(Scale);
    Actor->SetActorLocation(At);
    return Actor;
}

// Glows as Code answers, whatever light there is.
void Glow(AStaticMeshActor& Actor, const TCHAR* Code)
{
    UMaterial* Material = NewObject<UMaterial>(GetTransientPackage());
    Material->SetShadingModel(MSM_Unlit);
    UMaterialExpressionCustom* Says = Cast<UMaterialExpressionCustom>(UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionCustom::StaticClass(), -300, 0));
    Says->Code = Code;
    Says->OutputType = CMOT_Float1;
    Says->Inputs.SetNum(1);
    Says->Inputs[0].InputName = TEXT("UV");
    Says->Inputs[0].Input.Expression = UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionTextureCoordinate::StaticClass(), -600, 0);
    UMaterialEditingLibrary::ConnectMaterialProperty(Says, FString(), MP_EmissiveColor);
    McpMaterialAuthoringHandlers::McpRecompileEdited(Material);
    Material->EnsureIsComplete(); // its shaders are looked for in the cache first, which waiting for the compiler does not wait for
    Actor.GetStaticMeshComponent()->SetMaterial(0, Material);
}

// Dark is black: alone in an empty world, a new project's exposure makes a twentieth as white as the rest.
const TCHAR* const Blinks = TEXT("return View.StateFrameIndexMod8 < 4 ? 0.9 : 0.0;");

FMcpCapturedResponse Find(const TSharedPtr<FJsonObject>& Ask)
{
    if (GShaderCompilingManager)
    {
        GShaderCompilingManager->FinishAllCompilation();
    }
    Ask->SetStringField(TEXT("action"), TEXT("find_flicker"));
    UEngineWireSubsystem* Bridge = GEditor->GetEditorSubsystem<UEngineWireSubsystem>();
    return McpCaptureResponse(TEXT("find-flicker"), [&] { McpFlicker::Handle(*Bridge, TEXT("find-flicker"), Ask, nullptr); });
}

// The actors named at any of the places of a reply.
TArray<FString> Named(const FMcpCapturedResponse& Said)
{
    TArray<FString> Out;
    const TArray<TSharedPtr<FJsonValue>>* Spots = nullptr;
    if (Said.bSuccess && Said.Result.IsValid() && Said.Result->TryGetArrayField(TEXT("spots"), Spots))
    {
        for (const TSharedPtr<FJsonValue>& Spot : *Spots)
        {
            for (const TSharedPtr<FJsonValue>& Each : Spot->AsObject()->GetArrayField(TEXT("standing")))
            {
                Out.AddUnique(Each->AsObject()->GetStringField(TEXT("actorName")));
            }
        }
    }
    return Out;
}
} // namespace FlickerTests

// What goes to and fro counts, at every drawing or over several; what drifts one way, or by less than one sees, does not.
bool FMcpFlickerMapTest::RunTest(const FString&)
{
    const FIntPoint Size(320, 180);
    McpFlicker::FMap Map;
    for (int32 Drawing = 0; Drawing < 24; ++Drawing)
    {
        TArray<FColor> Pixels;
        Pixels.Init(FColor(100, 100, 100), Size.X * Size.Y);
        const auto Fill = [&Pixels, &Size](const FIntRect& Box, int32 Grey)
        {
            for (int32 Y = Box.Min.Y; Y < Box.Max.Y; ++Y)
            {
                for (int32 X = Box.Min.X; X < Box.Max.X; ++X)
                {
                    Pixels[Y * Size.X + X] = FColor(Grey, Grey, Grey);
                }
            }
        };
        Fill(FIntRect(32, 32, 96, 64), Drawing % 2 ? 130 : 100);                          // every drawing another
        Fill(FIntRect(200, 32, 232, 64), 100 + 6 * FMath::Abs(Drawing % 8 - 4));          // a slow wave
        Fill(FIntRect(32, 120, 96, 152), 60 + 5 * Drawing);                               // a drift
        Fill(FIntRect(200, 120, 232, 152), Drawing % 2 ? 104 : 100);                      // noise
        Map.See(Pixels, Size);
    }
    const TArray<McpFlicker::FSpot> Spots = Map.Spots(8);
    if (!TestEqual(TEXT("two places flicker"), Spots.Num(), 2))
    {
        return false;
    }
    TestTrue(TEXT("the larger first, with its box: ") + Spots[0].Box.ToString(), Spots[0].Box == FIntRect(32, 32, 96, 64));
    TestTrue(TEXT("then the slow wave: ") + Spots[1].Box.ToString(), Spots[1].Box == FIntRect(200, 32, 232, 64));
    TestTrue(TEXT("looked at in the middle first, and within them"), Spots[0].Points.Num() == 5 && Spots[0].Points[0] == FIntPoint(64, 48) && Spots[0].Points[4].X >= 32 && Spots[0].Points[4].X < 96);
    TestTrue(FString::Printf(TEXT("%.3f %% of the picture"), Map.Percent()), FMath::IsNearlyEqual(Map.Percent(), 100.0 * (64 * 32 + 32 * 32) / (320 * 180), 0.001));
    TestEqual(TEXT("the largest alone when one is asked for"), Map.Spots(1).Num(), 1);
    return true;
}

// The line through a spot meets the front of what is drawn there, whether it collides or not, and tells two faces in one plane.
bool FMcpFlickerSurfacesTest::RunTest(const FString&)
{
    FPreviewScene Preview;
    UWorld& World = *Preview.GetWorld();
    AStaticMeshActor* Wall = FlickerTests::Cube(World, FVector::ZeroVector, FVector(1.0));
    AStaticMeshActor* Sign = FlickerTests::Cube(World, FVector(-25.0, 0.0, 0.0), FVector(0.5)); // its front in the wall's
    AStaticMeshActor* Behind = FlickerTests::Cube(World, FVector(300.0, 0.0, 0.0), FVector(-1.0, 1.0, 1.0));
    for (AStaticMeshActor* Each : {Wall, Sign, Behind})
    {
        Each->SetActorEnableCollision(false);
    }
    const FVector From(-500.0, 3.0, 7.0), Line(2000.0, 0.0, 0.0);
    TArray<McpFlicker::FSurface> Met = McpFlicker::Along(World, From, Line);
    if (!TestEqual(TEXT("the three fronts and no back"), Met.Num(), 3))
    {
        return false;
    }
    TestTrue(FString::Printf(TEXT("the wall's front, %.2f away"), Met[0].Distance), FMath::IsNearlyEqual(Met[0].Distance, 450.0, 0.01));
    TestTrue(TEXT("the sign's in one plane with it"), McpFlicker::InOnePlane(Met[0], Met[1]));
    TestTrue(FString::Printf(TEXT("the mirrored one's front, %.2f away"), Met[2].Distance), Met[2].Part == Behind->GetStaticMeshComponent() && FMath::IsNearlyEqual(Met[2].Distance, 750.0, 0.01));
    TestFalse(TEXT("not in their plane"), McpFlicker::InOnePlane(Met[1], Met[2]));
    Sign->SetActorLocation(FVector(-27.0, 0.0, 0.0));
    Met = McpFlicker::Along(World, From, Line);
    TestTrue(TEXT("a sign two units off the wall"), Met.Num() == 3 && Met[0].Part == Sign->GetStaticMeshComponent() && !McpFlicker::InOnePlane(Met[0], Met[1]));
    Sign->SetActorHiddenInGame(true);
    TestEqual(TEXT("a hidden one is not seen"), McpFlicker::Along(World, From, Line).Num(), 2);
    FMcpCapabilityPrincipal Caller;
    Caller.AllowedPathPrefixes = {TEXT("/Game/Elsewhere")};
    const McpCapabilityPrincipal::FActiveRequestScope Scope(&Caller);
    TestEqual(TEXT("nor what stands in a level the caller may not see"), McpFlicker::Along(World, From, Line).Num(), 0);
    return true;
}

// A cube whose light goes on and off with the drawings, in a view that stands still: found, boxed and named. Needs a renderer.
bool FMcpFlickerPictureTest::RunTest(const FString&)
{
    const FVector Far(0.0, 0.0, 60000.0);
    const TSharedPtr<FJsonObject> Ask = MakeShared<FJsonObject>();
    Ask->SetObjectField(TEXT("location"), McpHandlerUtils::VectorToJson(Far - FVector(400.0, 0.0, 0.0)));
    Ask->SetObjectField(TEXT("rotation"), McpHandlerUtils::RotatorToJson(FRotator::ZeroRotator));
    if (!FApp::CanEverRender())
    {
        TestEqual(TEXT("with no renderer it says so"), FlickerTests::Find(Ask).ErrorCode, FString(TEXT("NO_RENDERER")));
        return true;
    }
    AStaticMeshActor* Lamp = FlickerTests::Cube(*GEditor->GetEditorWorldContext().World(), Far, FVector(1.0));
    FlickerTests::Glow(*Lamp, FlickerTests::Blinks);
    const FMcpCapturedResponse Said = FlickerTests::Find(Ask);
    FViewport* const Viewport = GetActiveEditorViewportClientForMcp()->Viewport;
    const FIntPoint Size = Viewport->GetSizeXY();
    TArray<FColor> Pixels;
    AddInfo(Said.Message + TEXT(" The lamp last looked like ") + (Viewport->ReadPixels(Pixels) && Pixels.Num() == Size.X * Size.Y ? Pixels[(Size.Y / 2) * Size.X + Size.X / 2].ToString() : TEXT("nothing")));
    TestTrue(TEXT("the lamp flickers, and is named: ") + Said.Message, FlickerTests::Named(Said).Contains(McpActorRef(Lamp)));
    TestTrue(TEXT("with the picture"), Said.Result.IsValid() && Said.Result->HasField(TEXT("imageBase64")));
    Lamp->GetStaticMeshComponent()->SetMaterial(0, nullptr);
    const FMcpCapturedResponse Still = FlickerTests::Find(Ask);
    TestTrue(TEXT("without that light it stands still: ") + Still.Message, Still.bSuccess && Still.Result.IsValid() && Still.Result->GetArrayField(TEXT("spots")).Num() == 0);
    Lamp->Destroy();
    return true;
}

// The running game as its player sees it: such a lamp, two boards whose fronts lie in one plane, and a crate with three wide bands
// that slides past, which does not flicker (twenty do where they stand still too: they are finer than what is drawn). Needs a renderer.
bool FMcpFlickerGameTest::RunTest(const FString&)
{
    if (McpHandlerUtils::IsPlaySessionRunning())
    {
        AddError(TEXT("a Play session runs already; this test starts and ends its own"));
        return false;
    }
    McpPlaySession::RequestPlay();
    const double Until = FPlatformTime::Seconds() + 120.0;
    const TSharedRef<int32> Ticks = MakeShared<int32>(0);
    const TSharedRef<TWeakObjectPtr<AStaticMeshActor>> Lamp = MakeShared<TWeakObjectPtr<AStaticMeshActor>>();
    const TSharedRef<TWeakObjectPtr<AStaticMeshActor>> Crate = MakeShared<TWeakObjectPtr<AStaticMeshActor>>();
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Until, Ticks, Lamp, Crate]() -> bool
    {
        UWorld* const World = McpHandlerUtils::GetPlayWorld();
        APlayerController* const Player = World && World->HasBegunPlay() ? World->GetFirstPlayerController() : nullptr;
        if (Crate->IsValid())
        {
            (*Crate)->AddActorWorldOffset(FVector(0.0, 3.0, 0.0));
        }
        if ((!Player || (*Ticks)++ < 8) && FPlatformTime::Seconds() < Until)
        {
            if (Player && *Ticks == 1)
            {
                const FVector Far(0.0, 0.0, 60000.0);
                const FRotator Turned(0.0, 30.0, 0.0);
                Player->SetViewTarget(World->SpawnActor<ACameraActor>(Far - FVector(600.0, 0.0, 0.0), FRotator::ZeroRotator));
                *Lamp = FlickerTests::Cube(*World, Far - FVector(0.0, 200.0, 0.0), FVector(1.0));
                AStaticMeshActor* const Wall = FlickerTests::Cube(*World, Far + FVector(0.0, 200.0, 0.0), FVector(0.2, 2.0, 2.0));
                AStaticMeshActor* const Sign = FlickerTests::Cube(*World, Wall->GetActorLocation() - Turned.RotateVector(FVector(5.0, 0.0, 0.0)), FVector(0.1, 1.0, 1.0));
                Wall->SetActorRotation(Turned);
                Sign->SetActorRotation(Turned);
                *Crate = FlickerTests::Cube(*World, Far - FVector(0.0, 50.0, 200.0), FVector(1.0));
                FlickerTests::Glow(**Crate, TEXT("return frac(3.0 * UV.x) < 0.5 ? 0.9 : 0.05;"));
                FlickerTests::Glow(**Lamp, FlickerTests::Blinks);
                FlickerTests::Glow(*Wall, TEXT("return 0.05;"));
                FlickerTests::Glow(*Sign, TEXT("return 0.9;"));
            }
            return false;
        }
        const TSharedPtr<FJsonObject> Ask = MakeShared<FJsonObject>();
        if (TestTrue(TEXT("Play has begun"), Player && Lamp->IsValid() && Crate->IsValid()))
        {
            McpFlicker::FPicture Picture;
            McpFlicker::FMap Moving;
            FString Error, Code;
            TArray<FColor> Pixels;
            for (int32 At = 0; At < 24 && McpFlicker::Take(Ask, Picture, Error, Code); ++At)
            {
                DrawViewportFramesForMcp(Picture.Viewport, World, 1);
                if (At >= 8 && Picture.Viewport->ReadPixels(Pixels))
                {
                    Moving.See(Pixels, Picture.Viewport->GetSizeXY());
                }
            }
            const TArray<McpFlicker::FSpot> Low = Moving.Spots(8).FilterByPredicate([&Picture](const McpFlicker::FSpot& Each) { return Each.Box.Min.Y > Picture.Viewport->GetSizeXY().Y / 2; });
            AddInfo(FString::Printf(TEXT("Left its speed, the crate would flicker in %d place(s)."), Low.Num()));
            const FMcpCapturedResponse Said = FlickerTests::Find(Ask);
            FString Reasons;
            for (const FString& Each : McpHandlerUtils::GetStringArrayField(Said.Result, TEXT("reasons")))
            {
                Reasons += TEXT(" | ") + Each;
            }
            AddInfo(Said.Message + Reasons);
            if (FApp::CanEverRender())
            {
                TestTrue(TEXT("the lamp flickers, and is named: ") + Said.Message, FlickerTests::Named(Said).Contains(McpActorRef(Lamp->Get())));
                TestFalse(TEXT("the crate that slides past does not"), FlickerTests::Named(Said).Contains(McpActorRef(Crate->Get())));
                TestTrue(TEXT("the world's time goes on"), World->DeltaTimeSeconds > 0.0f);
                TestTrue(TEXT("so do the boards, with what parts them, told once:") + Reasons, Reasons.Contains(TEXT("fix_coplanar")) && Reasons.Find(TEXT("lie in one plane")) == Reasons.Find(TEXT("lie in one plane"), ESearchCase::CaseSensitive, ESearchDir::FromEnd));
                TestFalse(TEXT("a paused game stands still again"), World->bIsCameraMoveableWhenPaused);
            }
            else
            {
                TestEqual(TEXT("with no renderer it says so"), Said.ErrorCode, FString(TEXT("NO_RENDERER")));
            }
            Ask->SetObjectField(TEXT("location"), McpHandlerUtils::VectorToJson(FVector::ZeroVector));
            TestEqual(TEXT("the player's view is not moved"), FlickerTests::Find(Ask).ErrorCode, FString(TEXT("INVALID_ARGUMENT")));
        }
        if (!McpHandlerUtils::IsPlaySessionRunning())
        {
            GEditor->CancelRequestPlaySession(); // it never began; called off while it runs, the editor logs errors
        }
        GEditor->RequestEndPlayMap();
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Until]() -> bool
    {
        return !McpHandlerUtils::IsPlaySessionRunning() || FPlatformTime::Seconds() > Until;
    }));
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
