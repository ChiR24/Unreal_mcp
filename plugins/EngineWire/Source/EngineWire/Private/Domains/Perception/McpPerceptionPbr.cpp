// Copyright (c) 2025 EngineWire Contributors
//
// audit_materials' pbr check: the viewport drawn in the Buffer Visualization view mode once each for the G-buffer's base
// colour, metallic and roughness, each cell read where the frame read its actor (the hit proxy at the cell's centre),
// then what every lit, opaque actor in view shows judged against physically based ranges, and whether the lit view draws
// it black where its base colour is not (renders_black). Each buffer's post-process material is compiled before the view
// is drawn: until its shaders are in, the view draws something else. The view mode, the buffer and game view are put
// back as they were.

#include "Domains/Perception/McpPerception.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Components/PrimitiveComponent.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"
#include "Foundation/BridgeHelpers/Responses/McpResponseVerify.h"
#include "EditorViewportClient.h"
#include "GameFramework/Actor.h"
#include "BufferVisualizationData.h"
#include "MaterialShared.h"
#include "ShaderCompiler.h"
#include "Materials/MaterialInterface.h"

namespace McpPerception
{
namespace
{
constexpr int32 PbrMinCells = 20;
constexpr int32 PbrMaxRows = 30;
constexpr float BlackShown = 0.02f; // a cell's brightest channel as shown under this is black on any display
const TCHAR* const PbrBuffers[] = {TEXT("BaseColor"), TEXT("Metallic"), TEXT("Roughness")};

struct FPbrActor
{
    TArray<FColor> Base;
    TArray<float> Metal;
    TArray<float> Rough;
    TArray<FLinearColor> Shown;
};

bool PbrBlack(const FLinearColor& Shown)
{
    return FMath::Max3(Shown.R, Shown.G, Shown.B) < BlackShown;
}

// A buffer's grey as drawn back to its value: the view shows the value through the display's sRGB encoding.
float PbrValue(uint8 Shown)
{
    return SrgbToLinear(Shown / 255.f);
}

// Why an actor's G-buffer says nothing of its look: an unlit material writes black base colour and a translucent one
// writes none (what is behind shows through). Empty when every material it draws is lit and opaque.
FString PbrSkipReason(const AActor* Actor)
{
    TInlineComponentArray<UPrimitiveComponent*> Primitives(Actor);
    for (const UPrimitiveComponent* Primitive : Primitives)
    {
        TArray<UMaterialInterface*> Materials;
        Primitive->GetUsedMaterials(Materials);
        for (const UMaterialInterface* Material : Materials)
        {
            if (Material && Material->GetShadingModels().HasOnlyShadingModel(MSM_Unlit))
            {
                return FString::Printf(TEXT("unlit material %s"), *Material->GetName());
            }
            if (Material && Material->GetBlendMode() != BLEND_Opaque && Material->GetBlendMode() != BLEND_Masked)
            {
                return FString::Printf(TEXT("translucent material %s"), *Material->GetName());
            }
        }
    }
    return FString();
}

// Why the post-process material that draws Buffer cannot draw it yet, compiling its shaders for the editor's shader
// platform first; empty when it can. They compile on first use, and until they are in, the view draws something else,
// which would read as values.
FString PbrBufferMissing(const TCHAR* Buffer, const UWorld* World)
{
    UMaterialInterface* Material = GetBufferVisualizationData().GetMaterial(FName(Buffer));
    if (!Material || !World)
    {
        return FString::Printf(TEXT("the engine has no %s buffer view"), Buffer);
    }
    FMaterialResource* Resource = MCP_GET_MATERIAL_RESOURCE(Material);
    if (!Resource)
    {
        return FString::Printf(TEXT("%s has no shaders for this platform"), *Material->GetName());
    }
    Resource->FinishCompilation();
    return Resource->GetGameThreadShaderMap() ? FString() : FString::Printf(TEXT("%s did not compile"), *Material->GetName());
}

// The viewport drawn once per buffer: the pixels of each, in PbrBuffers' order, empty with OutWhy when one could not be
// drawn or read.
TArray<TArray<FColor>> PbrReadBuffers(FEditorViewportClient& Client, FIntPoint& OutSize, FString& OutWhy)
{
    FViewport* Viewport = Client.Viewport;
    for (const TCHAR* Buffer : PbrBuffers)
    {
        OutWhy = PbrBufferMissing(Buffer, Client.GetWorld());
        if (!OutWhy.IsEmpty())
        {
            return TArray<TArray<FColor>>();
        }
    }
    OutWhy = TEXT("the viewport could not be read");
    const EViewModeIndex Was = Client.GetViewMode();
    const FName WasBuffer = Client.CurrentBufferVisualizationMode;
    const bool bSwitch = !Client.IsInGameView();
    if (bSwitch)
    {
        Client.SetGameView(true); // game view first and off last: it saves and puts back the show flags
    }
    TArray<TArray<FColor>> Out;
    for (const TCHAR* Buffer : PbrBuffers)
    {
        Client.ChangeBufferVisualizationMode(FName(Buffer)); // also sets VMI_VisualizeBuffer
        Client.Invalidate();
        // The first frame in a buffer asks for whatever shaders the view still lacks; the frames after it show the buffer.
        DrawViewportFramesForMcp(Viewport, Client.GetWorld(), 1);
        if (GShaderCompilingManager)
        {
            GShaderCompilingManager->FinishAllCompilation();
            GShaderCompilingManager->ProcessAsyncResults(false, true);
        }
        DrawViewportFramesForMcp(Viewport, Client.GetWorld(), 2);
        Viewport->ReadPixels(Out.AddDefaulted_GetRef(), FReadSurfaceDataFlags(RCM_UNorm));
    }
    OutSize = Viewport->GetSizeXY();
    Client.CurrentBufferVisualizationMode = WasBuffer;
    Client.SetViewMode(Was);
    if (bSwitch)
    {
        Client.SetGameView(false);
    }
    Client.Invalidate();
    DrawViewportFramesForMcp(Viewport, Client.GetWorld(), 1);
    const bool bRead = !Out.ContainsByPredicate([&OutSize](const TArray<FColor>& Pixels) { return Pixels.Num() != OutSize.X * OutSize.Y; });
    return bRead ? Out : TArray<TArray<FColor>>();
}

template <typename T>
T PbrMedian(TArray<T> Values)
{
    Values.Sort();
    return Values.Num() > 0 ? Values[Values.Num() / 2] : T();
}
} // namespace

TSharedPtr<FJsonObject> PbrAsRendered(FEditorViewportClient& Client, const FFrame& Frame, FString& OutError)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    FIntPoint Size;
    FString Why;
    const TArray<TArray<FColor>> Buffers = PbrReadBuffers(Client, Size, Why);
    if (Buffers.Num() != int32(UE_ARRAY_COUNT(PbrBuffers)))
    {
        Out->SetStringField(TEXT("note"), FString::Printf(TEXT("the buffer visualization view could not be drawn: %s"), *Why));
        return Out;
    }
    TMap<AActor*, FPbrActor> ByActor;
    int32 BlackCells = 0;
    for (int32 Y = 0; Y < Frame.Height; ++Y)
    {
        for (int32 X = 0; X < Frame.Width; ++X)
        {
            AActor* Actor = Frame.Actor[Y * Frame.Width + X];
            const FLinearColor& Shown = Frame.Color[Y * Frame.Width + X];
            BlackCells += PbrBlack(Shown) ? 1 : 0;
            const int32 Pixel = FMath::Min(Y * Frame.Block + Frame.Block / 2, Size.Y - 1) * Size.X + FMath::Min(X * Frame.Block + Frame.Block / 2, Size.X - 1);
            if (Actor)
            {
                FPbrActor& Entry = ByActor.FindOrAdd(Actor);
                Entry.Base.Add(Buffers[0][Pixel]);
                Entry.Metal.Add(PbrValue(Buffers[1][Pixel].R));
                Entry.Rough.Add(PbrValue(Buffers[2][Pixel].R));
                Entry.Shown.Add(Shown);
            }
        }
    }
    ByActor.ValueStableSort([](const FPbrActor& L, const FPbrActor& R) { return L.Base.Num() > R.Base.Num(); });
    // Each lit, opaque actor's cells to the judge; its row filled once every actor is judged.
    struct FJudged
    {
        AActor* Actor;
        const FPbrActor* Cells;
        int32 Id;
    };
    FPbrJudge Judge;
    TArray<FJudged> Judged;
    TArray<TSharedPtr<FJsonValue>> Rows, Clean, Skipped; // flagged actors first, then the rest, PbrMaxRows in all
    for (const TPair<AActor*, FPbrActor>& Pair : ByActor)
    {
        const FPbrActor& Cells = Pair.Value;
        if (Cells.Base.Num() < PbrMinCells)
        {
            continue;
        }
        const FString Skip = PbrSkipReason(Pair.Key);
        if (!Skip.IsEmpty())
        {
            TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
            Row->SetStringField(TEXT("actorName"), McpActorRef(Pair.Key));
            Row->SetStringField(TEXT("reason"), Skip);
            Skipped.Add(MakeShared<FJsonValueObject>(Row));
            continue;
        }
        int32 OwnBlack = 0;
        for (const FLinearColor& Shown : Cells.Shown)
        {
            OwnBlack += PbrBlack(Shown) ? 1 : 0;
        }
        const int32 Others = Frame.Width * Frame.Height - Cells.Shown.Num();
        Judged.Add({Pair.Key, &Cells, Judge.Add(Cells.Base, Cells.Metal, Cells.Rough, &Cells.Shown, Others > 0 ? double(BlackCells - OwnBlack) / Others : 0.0)});
    }
    if (!Judge.Run(OutError))
    {
        return nullptr;
    }
    int32 Flagged = 0;
    for (const FJudged& Entry : Judged)
    {
        const FPbrActor& Cells = *Entry.Cells;
        const TArray<FString>& Findings = Judge.Findings(Entry.Id);
        Flagged += Findings.Num() > 0 ? 1 : 0;
        TArray<uint8> Reds, Greens, Blues;
        for (const FColor& Colour : Cells.Base)
        {
            Reds.Add(Colour.R);
            Greens.Add(Colour.G);
            Blues.Add(Colour.B);
        }
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("actorName"), McpActorRef(Entry.Actor));
        Row->SetNumberField(TEXT("share"), McpRoundTo(double(Cells.Base.Num()) / (Frame.Width * Frame.Height), 1000.0));
        TArray<TSharedPtr<FJsonValue>> Median;
        for (const TArray<uint8>* Channel : {&Reds, &Greens, &Blues})
        {
            Median.Add(MakeShared<FJsonValueNumber>(PbrMedian(*Channel)));
        }
        Row->SetArrayField(TEXT("baseColor"), Median);
        Row->SetNumberField(TEXT("metallic"), McpRoundTo(PbrMedian(Cells.Metal), 100.0));
        Row->SetNumberField(TEXT("roughness"), McpRoundTo(PbrMedian(Cells.Rough), 100.0));
        TArray<TSharedPtr<FJsonValue>> Kinds = McpHandlerUtils::ToJsonStringArray(Findings);
        Row->SetArrayField(TEXT("findings"), Kinds);
        (Findings.Num() > 0 ? Rows : Clean).Add(MakeShared<FJsonValueObject>(Row));
    }
    Rows.Append(Clean);
    Rows.SetNum(FMath::Min(Rows.Num(), PbrMaxRows));
    Out->SetNumberField(TEXT("judged"), Judged.Num());
    Out->SetNumberField(TEXT("flagged"), Flagged);
    Out->SetArrayField(TEXT("actors"), Rows);
    if (Skipped.Num() > 0)
    {
        Out->SetArrayField(TEXT("skipped"), Skipped);
    }
    return Out;
}
} // namespace McpPerception
