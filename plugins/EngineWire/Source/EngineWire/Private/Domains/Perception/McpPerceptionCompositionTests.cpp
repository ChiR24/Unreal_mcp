// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Perception/McpPerception.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPerceptionCompositionTest, "EngineWire.Perception.Composition",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// A frame of 36 x 24 cells of dark grey ground, with a 4 x 4 square of Subject in Look centred on cell (X, Y).
McpPerception::FFrame Shot(AActor* Subject, int32 X, int32 Y, const FVector3f& Look)
{
    McpPerception::FFrame Frame;
    Frame.Width = 36;
    Frame.Height = 24;
    Frame.Lab.Init(FVector3f(0.3f, 0.f, 0.f), Frame.Width * Frame.Height);
    Frame.Color.Init(FLinearColor(0.2f, 0.2f, 0.2f), Frame.Width * Frame.Height);
    Frame.Actor.Init(nullptr, Frame.Width * Frame.Height);
    for (int32 Row = Y - 2; Row < Y + 2; ++Row)
    {
        for (int32 Column = X - 2; Column < X + 2; ++Column)
        {
            Frame.Lab[Row * Frame.Width + Column] = Look;
            Frame.Actor[Row * Frame.Width + Column] = Subject;
        }
    }
    return Frame;
}

FString Field(const TSharedPtr<FJsonObject>& Out, const TCHAR* Section, const TCHAR* Name)
{
    const TSharedPtr<FJsonObject>* Object = nullptr;
    return Out->TryGetObjectField(Section, Object) ? (*Object)->GetStringField(Name) : FString();
}
} // namespace

// Known answers: a bright square on a thirds point reads as placed on the thirds and clearly; one in the centre reads
// centre; one the colour of the ground merges; a subject out of view is not placed; depth in front of, at and behind it
// is three layers, one plane is flat.
bool FMcpPerceptionCompositionTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using McpPerception::Composition;
    AActor* Subject = NewObject<AActor>(GetTransientPackage());
    const FVector3f Bright(0.9f, 0.1f, 0.05f);
    const McpPerception::FFrame OnThirds = Shot(Subject, 12, 8, Bright);
    TArray<double> Saliency;
    Saliency.Init(0.0, OnThirds.Width * OnThirds.Height);
    const TSharedPtr<FJsonObject> Thirds = Composition(OnThirds, Saliency, TArray<float>(), Subject, nullptr);
    TestEqual(TEXT("on a thirds point"), Field(Thirds, TEXT("proportion"), TEXT("placement")), FString(TEXT("thirds")));
    TestEqual(TEXT("bright on dark reads clearly"), Field(Thirds, TEXT("silhouette"), TEXT("reads")), FString(TEXT("clearly")));
    TestFalse(TEXT("no depth drawn, none judged"), Thirds->HasField(TEXT("depth")));

    const TSharedPtr<FJsonObject> Centre = Composition(Shot(Subject, 18, 12, Bright), Saliency, TArray<float>(), Subject, nullptr);
    TestEqual(TEXT("in the centre"), Field(Centre, TEXT("proportion"), TEXT("placement")), FString(TEXT("centre")));

    const TSharedPtr<FJsonObject> Merged = Composition(Shot(Subject, 12, 8, FVector3f(0.31f, 0.f, 0.f)), Saliency, TArray<float>(), Subject, nullptr);
    TestEqual(TEXT("ground-coloured merges"), Field(Merged, TEXT("silhouette"), TEXT("reads")), FString(TEXT("merges")));

    // A named subject the frame does not draw: nothing placed or outlined is judged, and the shot scores 0.
    AActor* Other = NewObject<AActor>(GetTransientPackage());
    const TSharedPtr<FJsonObject> Missed = Composition(Shot(Other, 12, 8, Bright), Saliency, TArray<float>(), Subject, nullptr);
    TestFalse(TEXT("no placement for a subject out of view"), Missed->HasField(TEXT("proportion")) || Missed->HasField(TEXT("silhouette")));
    TestEqual(TEXT("a shot missing its subject scores 0"), Missed->GetNumberField(TEXT("score")), 0.0);

    // The subject at 10 m, the bottom quarter of the frame at 4 m, the top half at 100 m.
    TArray<float> Depth;
    for (int32 Index = 0; Index < OnThirds.Width * OnThirds.Height; ++Index)
    {
        const int32 Row = Index / OnThirds.Width;
        Depth.Add(OnThirds.Actor[Index] ? 1000.f : Row >= 18 ? 400.f : Row < 12 ? 10000.f : 1100.f);
    }
    const TSharedPtr<FJsonObject> Deep = Composition(OnThirds, Saliency, Depth, Subject, nullptr);
    const TSharedPtr<FJsonObject>* Layers = nullptr;
    TestTrue(TEXT("three layers"), Deep->TryGetObjectField(TEXT("depth"), Layers) && (*Layers)->GetNumberField(TEXT("layers")) == 3);
    TArray<float> Flat;
    Flat.Init(1000.f, Depth.Num());
    const TSharedPtr<FJsonObject> OnePlane = Composition(OnThirds, Saliency, Flat, Subject, nullptr);
    TestTrue(TEXT("one plane"), OnePlane->TryGetObjectField(TEXT("depth"), Layers) && (*Layers)->GetNumberField(TEXT("layers")) == 1);
    TestTrue(TEXT("a flat shot scores lower"), OnePlane->GetNumberField(TEXT("score")) < Deep->GetNumberField(TEXT("score")));
    return true;
}
#endif
