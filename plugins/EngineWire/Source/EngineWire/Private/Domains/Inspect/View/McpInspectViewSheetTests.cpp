// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Inspect/View/McpInspectViewSheet.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "EngineWireSubsystem.h"
#include "HAL/FileManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "PreviewScene.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpViewsAlongRouteTest, "EngineWire.Inspect.ViewsAlongRoute", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpCaptureViewsTest, "EngineWire.Inspect.CaptureViews", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace ViewSheetTests
{
TSharedPtr<FJsonObject> Parse(const FString& Json)
{
    TSharedPtr<FJsonObject> Out;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Out);
    return Out;
}

// Each view a payload asks for as name, place, pitch, yaw and angle in whole numbers; or why there is none.
FString ViewsOf(UWorld* World, const FString& Json)
{
    TArray<McpInspectHandlers::FMcpPlacedView> Views;
    FString Code, Error, Said;
    if (!McpInspectHandlers::McpReadPlacedViews(World, Parse(Json), Views, Code, Error))
    {
        return Code + TEXT(": ") + Error;
    }
    for (const McpInspectHandlers::FMcpPlacedView& Each : Views)
    {
        const FVector At = Each.View.Location;
        const FRotator To = Each.View.Rotation;
        Said += FString::Printf(TEXT("%s: %d %d %d, %d %d, %d;"), *Each.Name, FMath::RoundToInt32(At.X), FMath::RoundToInt32(At.Y), FMath::RoundToInt32(At.Z),
                                FMath::RoundToInt32(To.Pitch), FMath::RoundToInt32(FRotator::ClampAxis(To.Yaw)), FMath::RoundToInt32(Each.View.Fov));
    }
    return Said;
}
} // namespace ViewSheetTests

// Round a corner: at the corner itself one looks down the next leg, at the end on the way one came, and back is the other way
// round. A view on its own turns to the actor it names. What makes no picture, or too many for one sheet, says so.
bool FMcpViewsAlongRouteTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace ViewSheetTests;
    FPreviewScene Preview;
    UWorld* const World = Preview.GetWorld();
    const FString Door = World->SpawnActor<AStaticMeshActor>(FVector(1000.0, 1000.0, 0.0), FRotator::ZeroRotator)->GetName();
    const auto Views = [&](const TCHAR* Json) { return ViewsOf(World, FString(Json).Replace(TEXT("DOOR"), *Door)); };
    TestEqual(TEXT("three places, ahead and back"), Views(TEXT(R"({"route": [{"x": 0, "y": 0, "z": 0}, [1000, 0, 0], "DOOR"], "count": 3, "look": "both", "eyeHeightCm": 160})")),
              FString(TEXT("0.0 m: 0 0 160, 0 0, 90;0.0 m back: 0 0 160, 0 180, 90;10.0 m: 1000 0 160, 0 90, 90;10.0 m back: 1000 0 160, 0 270, 90;"
                           "20.0 m: 1000 1000 160, 0 90, 90;20.0 m back: 1000 1000 160, 0 270, 90;")));
    TestTrue(TEXT("ahead alone, and into the corner as one comes up to it"),
             Views(TEXT(R"({"route": [[0, 0, 0], [1000, 0, 0], [1000, 1000, 0]], "count": 9})")).Contains(TEXT(";5.0 m: 500 0 0, 0 0, 90;7.5 m: 750 0 0, 0 11, 90;10.0 m:")));
    TestEqual(TEXT("one that looks at an actor, one with an angle of its own"),
              Views(TEXT(R"({"fov": 60, "views": [{"location": [0, 0, 0], "lookAt": "DOOR", "name": "gate"}, {"location": "DOOR", "rotation": {"yaw": 30}, "fov": 20}]})")),
              FString(TEXT("gate: 0 0 0, 0 45, 60;: 1000 1000 0, 0 30, 20;")));
    TestEqual(TEXT("a place with an axis missing"), Views(TEXT(R"({"views": [{"location": {"x": 1, "y": 2}, "lookAt": "DOOR"}]})")),
              FString(TEXT("INVALID_ARGUMENT: views, number 1: a place is a point {x, y, z} or the name of an actor")));
    TestEqual(TEXT("an actor that is not there"), Views(TEXT(R"({"route": [[0, 0, 0], "Nobody"]})")), FString(TEXT("ACTOR_NOT_FOUND: route, place 2: no actor 'Nobody' in the level")));
    TestTrue(TEXT("a route that goes nowhere"), Views(TEXT(R"({"route": ["DOOR", "DOOR"]})")).StartsWith(TEXT("INVALID_ARGUMENT: route takes two places")));
    TestTrue(TEXT("more than a sheet holds"), Views(TEXT(R"({"route": [[0, 0, 0], "DOOR"], "count": 19, "look": "both"})")).Contains(TEXT("38 pictures")));
    TestTrue(TEXT("a call and a script's step wait for a frame that holds the sky they are lit by"),
             McpLook::DrawsLook(TEXT("inspect"), Parse(TEXT(R"({"action": "capture_views"})"))) && McpLook::DrawsLook(TEXT("capture_views"), nullptr));
    return TestTrue(TEXT("nothing asked for"), Views(TEXT("{}")).Contains(TEXT("give views")));
}

// Two pictures from one place between a wall that glows and a black one: the first is bright, the second is not, both are kept as
// files and stand on the sheet handed back.
bool FMcpCaptureViewsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UEngineWireSubsystem* const Bridge = GEditor->GetEditorSubsystem<UEngineWireSubsystem>();
    const auto Ask = [&](const FString& Json)
    {
        const TSharedPtr<FJsonObject> Payload = ViewSheetTests::Parse(Json);
        return McpCaptureResponse(TEXT("capture-views"), [&] { McpInspectHandlers::HandleInspectCaptureViewsAction(*Bridge, TEXT("capture-views"), Payload, nullptr); });
    };
    TestEqual(TEXT("a sheet of no size"), Ask(TEXT(R"({"views": [{"location": [0, 0, 0], "lookAt": [1, 0, 0]}], "resolution": "wide"})")).ErrorCode, FString(TEXT("INVALID_ARGUMENT")));
    if (!FApp::CanEverRender())
    {
        return TestEqual(TEXT("an editor that does not render"), Ask(TEXT(R"({"views": [{"location": [0, 0, 0], "lookAt": [1, 0, 0]}]})")).ErrorCode, FString(TEXT("RENDERING_UNAVAILABLE")));
    }
    UWorld* const World = GEditor->GetEditorWorldContext().World();
    const bool bWasDirty = World->GetOutermost()->IsDirty();
    const FVector Here(700000.0, 700000.0, 90000.0); // away from whatever the open level holds
    UMaterialInterface* const Glow = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineMaterials/EmissiveMeshMaterial.EmissiveMeshMaterial"));
    const auto Wall = [&](double X, const FLinearColor& Colour)
    {
        FActorSpawnParameters Kept;
        Kept.ObjectFlags = RF_Transient;
        AStaticMeshActor* const Actor = World->SpawnActor<AStaticMeshActor>(Here + FVector(X, 0.0, 0.0), FRotator::ZeroRotator, Kept);
        Actor->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
        Actor->GetStaticMeshComponent()->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
        UMaterialInstanceDynamic* const Paint = UMaterialInstanceDynamic::Create(Glow, Actor);
        Paint->SetVectorParameterValue(TEXT("Color"), Colour);
        Actor->GetStaticMeshComponent()->SetMaterial(0, Paint);
        Actor->SetActorScale3D(FVector(10.0));
        return Actor;
    };
    AStaticMeshActor* const Bright = Wall(600.0, FLinearColor::White);
    AStaticMeshActor* const Black = Wall(-600.0, FLinearColor::Black);
    const FString Place = FString::Printf(TEXT(R"("location": [%f, %f, %f])"), Here.X, Here.Y, Here.Z);
    const FMcpCapturedResponse Reply = Ask(FString::Printf(TEXT(R"({"width": 320, "views": [{%s, "lookAt": "%s", "name": "day"}, {%s, "lookAt": "%s"}]})"),
                                                          *Place, *Bright->GetPathName(), *Place, *Black->GetPathName()));
    World->DestroyActor(Bright);
    World->DestroyActor(Black);
    World->GetOutermost()->SetDirtyFlag(bWasDirty);
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    if (!TestTrue(FString::Printf(TEXT("two pictures (%s)"), *Reply.Message), Reply.bSuccess && Reply.Result->TryGetArrayField(TEXT("pictures"), Rows) && Rows->Num() == 2))
    {
        return false;
    }
    double Median[2] = {0.0, 0.0};
    FString File;
    for (int32 At = 0; At < 2; ++At)
    {
        const TSharedPtr<FJsonObject> Row = (*Rows)[At]->AsObject();
        Median[At] = Row->GetObjectField(TEXT("brightness"))->GetNumberField(TEXT("median"));
        File = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / Row->GetStringField(TEXT("path")));
        TestTrue(FString::Printf(TEXT("%s is there"), *File), IFileManager::Get().FileExists(*File));
    }
    const FString Folder = FPaths::GetPath(File);
    if (TestTrue(FString::Printf(TEXT("%s is the pictures' own folder"), *Folder), FPaths::GetCleanFilename(Folder).StartsWith(TEXT("Views_"))))
    {
        IFileManager::Get().DeleteDirectory(*Folder, false, true); // a row without its path would have named the project
    }
    TestEqual(TEXT("the first one's name"), (*Rows)[0]->AsObject()->GetStringField(TEXT("name")), FString(TEXT("day")));
    TestTrue(FString::Printf(TEXT("the wall that glows is brighter than the black one (%.2f, %.2f)"), Median[0], Median[1]), Median[0] > Median[1] + 0.2 && Median[1] < 0.05);
    return TestFalse(TEXT("the sheet is handed back"), Reply.Result->GetStringField(TEXT("imageBase64")).IsEmpty());
}
#endif // WITH_DEV_AUTOMATION_TESTS
