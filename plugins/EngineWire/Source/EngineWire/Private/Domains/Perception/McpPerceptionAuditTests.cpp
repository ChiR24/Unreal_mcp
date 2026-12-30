// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Perception/McpPerception.h"
#include "Domains/Perception/McpPerceptionDiff.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/TextRenderActor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "PreviewScene.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPerceptionAuditTest, "EngineWire.Perception.AuditMaterials",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPerceptionComparedTest, "EngineWire.Perception.FramesCompared",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPerceptionUnlitTest, "EngineWire.Perception.UnlitInLevel",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// What in a level no light shades: its meshes, the largest first, but nothing hidden, no lit one and no text, which is unlit by nature.
bool FMcpPerceptionUnlitTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    FPreviewScene Preview;
    UWorld& World = *Preview.GetWorld();
    UMaterialInterface* const Glow = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineMaterials/EmissiveMeshMaterial.EmissiveMeshMaterial"));
    const auto Cube = [&World](double Scale, UMaterialInterface* Material)
    {
        AStaticMeshActor* const Actor = World.SpawnActor<AStaticMeshActor>();
        Actor->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
        Actor->GetStaticMeshComponent()->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
        Actor->GetStaticMeshComponent()->SetMaterial(0, Material);
        Actor->SetActorScale3D(FVector(Scale));
        Actor->SetActorEnableCollision(false); // as scenery is imported: what collides alone would measure it as nothing
        Actor->GetStaticMeshComponent()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        return Actor;
    };
    Cube(1.0, Glow);
    Cube(5.0, nullptr);
    Cube(3.0, Glow);
    Cube(9.0, Glow)->SetActorHiddenInGame(true);
    World.SpawnActor<ATextRenderActor>()->GetTextRender()->SetTextMaterial(Glow);
    const TSharedPtr<FJsonObject> Said = McpPerception::UnlitInLevel(World);
    FString Sizes;
    for (const TSharedPtr<FJsonValue>& Row : Said->GetArrayField(TEXT("actors")))
    {
        Sizes += FString::Printf(TEXT("%g of %g, %g cm, %s;"), Row->AsObject()->GetNumberField(TEXT("unlitMaterials")), Row->AsObject()->GetNumberField(TEXT("materials")),
                                 Row->AsObject()->GetNumberField(TEXT("sizeCm")), *FPaths::GetExtension(Row->AsObject()->GetStringField(TEXT("first"))));
    }
    TestEqual(TEXT("the two cubes that glow"), Sizes, FString(TEXT("1 of 1, 300 cm, EmissiveMeshMaterial;1 of 1, 100 cm, EmissiveMeshMaterial;")));
    return TestEqual(TEXT("and how many there are"), Said->GetIntegerField(TEXT("actorCount")), 2);
}

// A picture that went from red to green has not settled, grain has; and frames of two sizes are refused, not told alike.
bool FMcpPerceptionComparedTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpPerception::Diff;
    const FIntPoint Size(64, 64);
    const auto Signature = [Size](FColor Colour)
    {
        TArray<FColor> Pixels;
        Pixels.Init(Colour, Size.X * Size.Y);
        return ViewSignatureForMcp(Pixels, Size);
    };
    TestFalse(TEXT("red that turned green"), ViewSignaturesMatchForMcp(Signature(FColor(200, 0, 0)), Signature(FColor(0, 200, 0))));
    TestTrue(TEXT("three of 255 is grain"), ViewSignaturesMatchForMcp(Signature(FColor(200, 0, 0)), Signature(FColor(203, 0, 0))));

    FSavedView Saved;
    Saved.Frame.Size = FIntPoint(32, 32);
    Saved.Frame.Shown.Init(FLinearColor::Gray, 32 * 32);
    FViewMeasure Wide;
    Wide.Size = FIntPoint(64, 32);
    Wide.Shown.Init(FLinearColor::Gray, 64 * 32);
    TArray<float> Error;
    FString Why;
    TestTrue(TEXT("a frame compares with itself"), PixelFlip(Wide, Wide, Error, Why) && Error.Num() == 64 * 32);
    TestFalse(TEXT("two sizes do not"), PixelFlip(Saved.Frame, Wide, Error, Why));
    TestTrue(TEXT("and both are named: ") + Why, Why.Contains(TEXT("32x32")) && Why.Contains(TEXT("64x32")));
    TestFalse(TEXT("nor is a change told of them"), CompareFrames(TEXT("before"), Saved, Wide, nullptr, Why).IsValid());
    TestTrue(TEXT("the frame kept is named: ") + Why, Why.Contains(TEXT("'before'")));
    return true;
}

namespace
{
// Forty cells of one look: a base colour (sRGB), a metallic and a roughness.
TArray<FString> AuditFindingsOf(FColor Base, float Metal, float Rough)
{
    TArray<FColor> Bases;
    TArray<float> Metals, Roughs;
    Bases.Init(Base, 40);
    Metals.Init(Metal, 40);
    Roughs.Init(Rough, 40);
    return McpPerception::PbrFindings(Bases, Metals, Roughs);
}
} // namespace

// Known answers: a mid grey rough dielectric is fine; black and white base colours, a dark metal, half metal and a mirror
// are each named; a quarter of the cells is enough, an eighth is not; texel density four times off either way is flagged.
bool FMcpPerceptionAuditTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    TestEqual(TEXT("mid grey, rough, not metal"), AuditFindingsOf(FColor(128, 128, 128), 0.f, 0.6f).Num(), 0);
    TestTrue(TEXT("black"), AuditFindingsOf(FColor(10, 10, 10), 0.f, 0.6f).Contains(TEXT("too_dark")));
    TestTrue(TEXT("snow white"), AuditFindingsOf(FColor(250, 250, 250), 0.f, 0.6f).Contains(TEXT("too_bright")));
    TestTrue(TEXT("a dark metal"), AuditFindingsOf(FColor(60, 60, 60), 1.f, 0.4f).Contains(TEXT("dark_metal")));
    TestFalse(TEXT("a dark metal is not a dark dielectric"), AuditFindingsOf(FColor(60, 60, 60), 1.f, 0.4f).Contains(TEXT("too_dark")));
    TestEqual(TEXT("a bright metal is fine, silver included"), AuditFindingsOf(FColor(250, 250, 250), 1.f, 0.3f).Num(), 0);
    TestTrue(TEXT("half metal"), AuditFindingsOf(FColor(128, 128, 128), 0.5f, 0.6f).Contains(TEXT("partial_metallic")));
    TestTrue(TEXT("a mirror"), AuditFindingsOf(FColor(128, 128, 128), 0.f, 0.f).Contains(TEXT("mirror_roughness")));

    TArray<FColor> Bases;
    TArray<float> Metals, Roughs;
    Bases.Init(FColor(128, 128, 128), 40);
    Metals.Init(0.f, 40);
    Roughs.Init(0.6f, 40);
    for (int32 Cell = 0; Cell < 5; ++Cell)
    {
        Bases[Cell] = FColor(5, 5, 5); // a dark eighth: a shadowed seam, not the material
    }
    TestEqual(TEXT("an eighth is not enough"), McpPerception::PbrFindings(Bases, Metals, Roughs).Num(), 0);
    for (int32 Cell = 5; Cell < 10; ++Cell)
    {
        Bases[Cell] = FColor(5, 5, 5);
    }
    TestTrue(TEXT("a quarter is"), McpPerception::PbrFindings(Bases, Metals, Roughs).Contains(TEXT("too_dark")));

    // renders_black: a grey base colour drawn black in a lit frame is the actor; in a dark frame it is the light.
    TArray<FLinearColor> Shown;
    Shown.Init(FLinearColor(0.005f, 0.005f, 0.005f), 40);
    TestTrue(TEXT("grey drawn black"), McpPerception::RendersBlack(Shown, Bases, 0.05));
    TestFalse(TEXT("a dark scene is not the actor"), McpPerception::RendersBlack(Shown, Bases, 0.6));
    TArray<FColor> Coal;
    Coal.Init(FColor(5, 5, 5), 40);
    TestFalse(TEXT("a black base colour drawn black is too_dark, not this"), McpPerception::RendersBlack(Shown, Coal, 0.05));
    Shown.Init(FLinearColor(0.4f, 0.4f, 0.4f), 40);
    TestFalse(TEXT("lit grey"), McpPerception::RendersBlack(Shown, Bases, 0.05));

    TestEqual(TEXT("ten times sharper"), McpPerception::TexelVerdict(10.0), 1);
    TestEqual(TEXT("four times blurrier"), McpPerception::TexelVerdict(0.25), -1);
    TestEqual(TEXT("twice is within"), McpPerception::TexelVerdict(2.0), 0);
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
