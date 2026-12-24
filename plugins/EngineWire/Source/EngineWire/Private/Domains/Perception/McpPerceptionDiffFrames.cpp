// Copyright (c) 2025 EngineWire Contributors
//
// describe_view's change since a saved frame. The two frames are compared by LDR-FLIP (Andersson et al. 2020;
// McpFlip), the per-pixel perceptual error of flipping between them on a display, as looks are (diff_look): colour and
// edges, at the frequencies the eye resolves from where the display is seen. A pixel changed when its error is one
// diff_look's regions take (0.5) and stands above the renderer's own noise there (McpPerceptionDiff measures it when the
// frame is saved); an 8 x 8 block changed when four of its pixels did, diff_look's smallest region. Changed blocks near
// each other join into regions, each named by the actors drawn there before and after.

#include "Domains/Perception/McpPerceptionDiff.h"
#include "Domains/Perception/McpPerception.h"

#include "Domains/Inspect/View/McpInspectViewIds.h"
#include "Foundation/Image/McpFlip.h"
#include "GameFramework/Actor.h"
#include "Templates/Greater.h"

namespace McpPerception::Diff
{
namespace
{
constexpr int32 DiffBlock = 8;  // pixels per block side
constexpr int32 DiffStride = 2; // actor samples: every second pixel of every second row
constexpr int32 RegionLimit = 8;
constexpr int32 DrawnLimit = 3;
constexpr float PixelThreshold = 0.5f; // a pixel's FLIP error that is a change: diff_look's region threshold
constexpr float MinChanged = 4.f;      // changed pixels that make a block changed: diff_look's smallest region
constexpr float NoiseFactor = 3.f;     // a pixel's change stands this far above its own noise

int32 SamplesAcross(const FIntPoint& Size)
{
    return (Size.X + DiffStride - 1) / DiffStride;
}

// The actors drawn over a set of blocks, by their share of its samples (up to three).
TArray<TSharedPtr<FJsonValue>> DrawnOver(const FViewMeasure& Frame, const TArray<int32>& Blocks)
{
    TMap<FString, int32> Counts;
    int32 Samples = 0;
    for (const int32 Block : Blocks)
    {
        for (int32 Y = (Block / Frame.BlocksX) * DiffBlock; Y < (Block / Frame.BlocksX + 1) * DiffBlock; Y += DiffStride)
        {
            for (int32 X = (Block % Frame.BlocksX) * DiffBlock; X < (Block % Frame.BlocksX + 1) * DiffBlock; X += DiffStride)
            {
                ++Samples;
                const uint16 Slot = Frame.Actor[(Y / DiffStride) * SamplesAcross(Frame.Size) + X / DiffStride];
                if (Slot)
                {
                    ++Counts.FindOrAdd(Frame.Names[Slot - 1]);
                }
            }
        }
    }
    Counts.ValueSort(TGreater<int32>());
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (const TPair<FString, int32>& Entry : Counts)
    {
        // mcp-cap: sample (before and after name the DrawnLimit actors covering most of a region, each with its share)
        if (Rows.Num() == DrawnLimit)
        {
            break;
        }
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("name"), Entry.Key);
        Row->SetNumberField(TEXT("share"), FMath::RoundToDouble(1000.0 * Entry.Value / FMath::Max(Samples, 1)) / 10.0);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    return Rows;
}

struct FRegion
{
    TArray<int32> Blocks;
    float Peak = 0.f;
    FIntRect Box = FIntRect(MAX_int32, MAX_int32, 0, 0);
};
} // namespace

FViewMeasure MeasureFrame(const McpInspectHandlers::FMcpViewCapture& View)
{
    using namespace McpInspectHandlers;
    FViewMeasure Out;
    Out.Size = View.Size;
    Out.BlocksX = View.Size.X / DiffBlock;
    Out.BlocksY = View.Size.Y / DiffBlock;
    Out.Luma.SetNumUninitialized(View.Colors.Num());
    Out.Shown.SetNumUninitialized(View.Colors.Num());
    for (int32 Index = 0; Index < View.Colors.Num(); ++Index)
    {
        const FColor& Pixel = View.Colors[Index];
        Out.Shown[Index] = FLinearColor(Pixel.R / 255.f, Pixel.G / 255.f, Pixel.B / 255.f, 1.f);
        Out.Luma[Index] = uint8(FMath::Clamp(FMath::RoundToInt(0.2126f * Pixel.R + 0.7152f * Pixel.G + 0.0722f * Pixel.B), 0, 255));
    }
    for (int32 BlockY = 0; BlockY < Out.BlocksY; ++BlockY)
    {
        for (int32 BlockX = 0; BlockX < Out.BlocksX; ++BlockX)
        {
            Out.BlockColour.Add(BlockMean(View, BlockX, BlockY, DiffBlock));
        }
    }
    TMap<uint32, FMcpViewProxy> Proxies;
    TMap<const AActor*, uint16> Slots;
    for (int32 Y = 0; Y < View.Size.Y; Y += DiffStride)
    {
        for (int32 X = 0; X < View.Size.X; X += DiffStride)
        {
            const FMcpViewProxy Proxy = McpViewProxyAt(Proxies, View.Ids[Y * View.Size.X + X]);
            const uint16* Slot = Proxy.Kind == EMcpViewKind::Actor ? Slots.Find(Proxy.Actor) : nullptr;
            if (!Slot && Proxy.Kind == EMcpViewKind::Actor && Out.Names.Num() < MAX_uint16 - 1)
            {
                Out.Names.Add(Proxy.Actor->GetActorLabel());
                Slot = &Slots.Add(Proxy.Actor, uint16(Out.Names.Num()));
            }
            Out.Actor.Add(Slot ? *Slot : 0);
        }
    }
    return Out;
}

bool PixelFlip(const FViewMeasure& A, const FViewMeasure& B, TArray<float>& OutError, FString& OutWhy)
{
    OutError.Reset();
    McpFlip::FResult Flip;
    // The frame fills the display's width, seen from the default distance (as diff_look reads a look without viewing).
    const double Ppd = McpFlip::PixelsPerDegreeFromMonitor() * double(A.Size.X) / 3840.0;
    if (A.Size != B.Size)
    {
        OutWhy = FString::Printf(TEXT("the frames are of two sizes, %dx%d and %dx%d"), A.Size.X, A.Size.Y, B.Size.X, B.Size.Y);
        return false;
    }
    if (!McpFlip::Ldr(A.Shown, B.Shown, A.Size, Ppd, Flip, OutWhy))
    {
        return false;
    }
    OutError = MoveTemp(Flip.Error);
    return true;
}

TSharedPtr<FJsonObject> CompareFrames(const FString& Name, const FSavedView& Saved, const FViewMeasure& Now, const TArray<float>* NowNoise, FString& OutWhy)
{
    TArray<float> Flip;
    if (!PixelFlip(Saved.Frame, Now, Flip, OutWhy))
    {
        OutWhy = FString::Printf(TEXT("The frame could not be compared with '%s': %s."), *Name, *OutWhy);
        return nullptr;
    }
    const int32 Blocks = Now.BlocksX * Now.BlocksY;
    const bool bNoise = Saved.NoiseFlip.Num() == Flip.Num();
    const bool bNowNoise = NowNoise && NowNoise->Num() == Flip.Num();
    TArray<float> Ratio; // at or above 1: the block changed (MinChanged of its pixels changed beyond their noise)
    Ratio.Init(0.f, Blocks);
    for (int32 Block = 0; Block < Blocks && Flip.Num() > 0; ++Block)
    {
        int32 Changed = 0;
        for (int32 Y = (Block / Now.BlocksX) * DiffBlock; Y < (Block / Now.BlocksX + 1) * DiffBlock; ++Y)
        {
            for (int32 X = (Block % Now.BlocksX) * DiffBlock; X < (Block % Now.BlocksX + 1) * DiffBlock; ++X)
            {
                const int32 At = Y * Now.Size.X + X;
                // Beyond the noise of either side: the renderer's own variation where the frame was saved, and where it is now.
                const float Noise = FMath::Max(bNoise ? Saved.NoiseFlip[At] : 0.f, bNowNoise ? (*NowNoise)[At] : 0.f);
                Changed += Flip[At] > PixelThreshold && Flip[At] > NoiseFactor * Noise ? 1 : 0;
            }
        }
        Ratio[Block] = float(Changed) / MinChanged;
    }
    // Changed blocks up to one block apart, corners included: a moved object's outline and the shading it changes
    // around it are one region, not several.
    TArray<bool> Seen;
    Seen.Init(false, Blocks);
    TArray<FRegion> Regions;
    for (int32 Seed = 0; Seed < Blocks; ++Seed)
    {
        if (Seen[Seed] || Ratio[Seed] < 1.f)
        {
            continue;
        }
        FRegion Region;
        TArray<int32> Open = {Seed};
        Seen[Seed] = true;
        while (Open.Num() > 0)
        {
            const int32 Block = Open.Pop();
            const int32 X = Block % Now.BlocksX, Y = Block / Now.BlocksX;
            Region.Blocks.Add(Block);
            Region.Peak = FMath::Max(Region.Peak, Ratio[Block]);
            Region.Box = FIntRect(FMath::Min(Region.Box.Min.X, X), FMath::Min(Region.Box.Min.Y, Y),
                                  FMath::Max(Region.Box.Max.X, X + 1), FMath::Max(Region.Box.Max.Y, Y + 1));
            for (int32 Near = 0; Near < 25; ++Near)
            {
                const int32 NX = X + Near % 5 - 2, NY = Y + Near / 5 - 2;
                const int32 Next = NY * Now.BlocksX + NX;
                if (NX >= 0 && NY >= 0 && NX < Now.BlocksX && NY < Now.BlocksY && !Seen[Next] && Ratio[Next] >= 1.f)
                {
                    Seen[Next] = true;
                    Open.Add(Next);
                }
            }
        }
        if (Region.Blocks.Num() >= 2 || Region.Peak >= 2.f) // one block just over the noise is a sparkle
        {
            Regions.Add(MoveTemp(Region));
        }
    }
    Regions.Sort([](const FRegion& A, const FRegion& B) { return A.Blocks.Num() > B.Blocks.Num(); });
    const auto Across = [&Now](int32 Block) { return FMath::RoundToDouble(1000.0 * Block * DiffBlock / Now.Size.X) / 10.0; };
    const auto Down = [&Now](int32 Block) { return FMath::RoundToDouble(1000.0 * Block * DiffBlock / Now.Size.Y) / 10.0; };
    int32 Changed = 0;
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (const FRegion& Region : Regions)
    {
        Changed += Region.Blocks.Num();
        if (Rows.Num() == RegionLimit)
        {
            continue;
        }
        TArray<TSharedPtr<FJsonValue>> Box;
        for (const double Edge : {Across(Region.Box.Min.X), Down(Region.Box.Min.Y), Across(Region.Box.Max.X), Down(Region.Box.Max.Y)})
        {
            Box.Add(MakeShared<FJsonValueNumber>(Edge));
        }
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetArrayField(TEXT("box"), Box);
        Row->SetNumberField(TEXT("share"), FMath::RoundToDouble(1000.0 * Region.Blocks.Num() / FMath::Max(Blocks, 1)) / 10.0);
        Row->SetArrayField(TEXT("before"), DrawnOver(Saved.Frame, Region.Blocks));
        Row->SetArrayField(TEXT("after"), DrawnOver(Now, Region.Blocks));
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    double LumaBefore = 0.0, LumaNow = 0.0;
    for (int32 Index = 0; Index < Now.Luma.Num(); ++Index)
    {
        LumaBefore += Saved.Frame.Luma[Index];
        LumaNow += Now.Luma[Index];
    }
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("comparedWith"), Name);
    Out->SetNumberField(TEXT("changed"), FMath::RoundToDouble(1000.0 * Changed / FMath::Max(Blocks, 1)) / 10.0);
    Out->SetNumberField(TEXT("regionCount"), Regions.Num());
    Out->SetArrayField(TEXT("regions"), Rows);
    Out->SetBoolField(TEXT("regionsTruncated"), Rows.Num() < Regions.Num());
    Out->SetNumberField(TEXT("brightnessShift"), FMath::RoundToDouble(100.0 * (LumaNow - LumaBefore) / (255.0 * FMath::Max(Now.Luma.Num(), 1))) / 100.0);
    return Out;
}
} // namespace McpPerception::Diff
