// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Inspect/Flicker/McpFlicker.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Domains/MaterialAuthoring/McpMatPrivate.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "MaterialEditingLibrary.h"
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
    TestTrue(TEXT("looked at within them"), Spots[0].Points.Num() == 5 && Spots[0].Points[4].X >= 32 && Spots[0].Points[4].X < 96);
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
    return true;
}

// A cube whose light goes on and off with the drawings, in a view that stands still: found, boxed and named. Needs a renderer.
bool FMcpFlickerPictureTest::RunTest(const FString&)
{
    UEngineWireSubsystem* Bridge = GEditor->GetEditorSubsystem<UEngineWireSubsystem>();
    const FVector Far(0.0, 0.0, 60000.0);
    const TSharedPtr<FJsonObject> Ask = MakeShared<FJsonObject>();
    Ask->SetStringField(TEXT("action"), TEXT("find_flicker"));
    Ask->SetObjectField(TEXT("location"), McpHandlerUtils::VectorToJson(Far - FVector(400.0, 0.0, 0.0)));
    Ask->SetObjectField(TEXT("rotation"), McpHandlerUtils::RotatorToJson(FRotator::ZeroRotator));
    const auto Answer = [&]
    {
        return McpCaptureResponse(TEXT("find-flicker"), [&] { McpFlicker::Handle(*Bridge, TEXT("find-flicker"), Ask, nullptr); });
    };
    if (!FApp::CanEverRender())
    {
        TestEqual(TEXT("with no renderer it says so"), Answer().ErrorCode, FString(TEXT("NO_RENDERER")));
        return true;
    }
    AStaticMeshActor* Lamp = FlickerTests::Cube(*GEditor->GetEditorWorldContext().World(), Far, FVector(1.0));
    UMaterial* Material = NewObject<UMaterial>(GetTransientPackage());
    Material->SetShadingModel(MSM_Unlit);
    UMaterialExpressionCustom* Blinks = Cast<UMaterialExpressionCustom>(UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionCustom::StaticClass(), -300, 0));
    Blinks->Code = TEXT("return View.StateFrameIndexMod8 < 4 ? 0.9 : 0.05;");
    Blinks->OutputType = CMOT_Float1;
    Blinks->Inputs.Reset();
    UMaterialEditingLibrary::ConnectMaterialProperty(Blinks, FString(), MP_EmissiveColor);
    McpMaterialAuthoringHandlers::McpRecompileEdited(Material);
    Lamp->GetStaticMeshComponent()->SetMaterial(0, Material);
    if (GShaderCompilingManager)
    {
        GShaderCompilingManager->FinishAllCompilation();
    }
    const FMcpCapturedResponse Said = Answer();
    AddInfo(Said.Message);
    const TArray<TSharedPtr<FJsonValue>>* Spots = nullptr;
    if (TestTrue(TEXT("something flickers: ") + Said.Message, Said.bSuccess && Said.Result.IsValid() && Said.Result->TryGetArrayField(TEXT("spots"), Spots) && Spots->Num() > 0))
    {
        const TArray<TSharedPtr<FJsonValue>> Standing = (*Spots)[0]->AsObject()->GetArrayField(TEXT("standing"));
        TestTrue(TEXT("and the lamp stands there"), Standing.Num() > 0 && Standing[0]->AsObject()->GetStringField(TEXT("actorName")) == McpActorRef(Lamp));
        TestTrue(TEXT("with the picture"), Said.Result->HasField(TEXT("imageBase64")));
    }
    Lamp->GetStaticMeshComponent()->SetMaterial(0, nullptr);
    const FMcpCapturedResponse Still = Answer();
    TestTrue(TEXT("without that light it stands still: ") + Still.Message, Still.bSuccess && Still.Result.IsValid() && Still.Result->GetArrayField(TEXT("spots")).Num() == 0);
    Lamp->Destroy();
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
