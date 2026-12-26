// McpViewSettle.cpp — a viewport capture waits for the frame to stop changing before it is read.
//
// Nanite cluster pages and texture mips a fresh view asks for stream in over the next engine ticks, from async reads
// that no amount of drawing inside one call completes; a capture taken at once drew a just-built or just-framed
// Nanite mesh as blobs of its coarsest clusters, which read as a broken mesh. The capture compares the frame with
// the one it recorded on its previous pass and takes the picture again a beat later until two in a row match.
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"
#include "Foundation/Viewport/McpPictureQuality.h"
#include "Foundation/Viewport/McpPlayerPicture.h"

#include "Editor.h"
#include "EditorViewportClient.h"
#include "Misc/Parse.h"
#include "RHI.h"
#include "Scalability.h"

namespace McpPictureQuality
{
namespace QualityParts
{
struct FHeld
{
    FString Holder;
    int32 Level = 0;
};
TArray<FHeld> Held;
Scalability::FQualityLevels Was; // the editor's own, as the first of them found it

void Draw(int32 Level)
{
    Scalability::FQualityLevels Levels;
    Levels.SetFromSingleQualityLevel(Level);
    Scalability::SetQualityLevels(Levels);
}
} // namespace QualityParts

FString Take(const FString& Holder, const TSharedPtr<FJsonObject>& Payload)
{
    using namespace QualityParts;
    if (!Payload.IsValid() || !Payload->HasField(TEXT("quality")))
    {
        return FString();
    }
    double Level = -1.0;
    if (!Payload->TryGetNumberField(TEXT("quality"), Level) || Level < 0.0 || Level > 4.0 || Level != FMath::FloorToDouble(Level))
    {
        return TEXT("quality is 0 (low), 1 (medium), 2 (high), 3 (epic) or 4 (cinematic).");
    }
    if (Held.Num() == 0)
    {
        Was = Scalability::GetQualityLevels();
    }
    Held.Add({Holder, static_cast<int32>(Level)});
    Draw(Held.Last().Level);
    return FString();
}

FString TakeForPlay(const TSharedPtr<FJsonObject>& Payload)
{
    static bool bListens = false;
    if (!bListens)
    {
        bListens = true;
        FEditorDelegates::EndPIE.AddLambda([](bool) { GiveBack(Play); });
        FEditorDelegates::CancelPIE.AddLambda([] { GiveBack(Play); });
    }
    return Take(Play, Payload);
}

void GiveBack(const FString& Holder)
{
    using namespace QualityParts;
    if (!IsInGameThread() || Held.RemoveAll([&Holder](const FHeld& Each) { return Each.Holder == Holder; }) == 0)
    {
        return; // all of them take it on the game thread
    }
    if (Held.Num() > 0)
    {
        Draw(Held.Last().Level);
        return;
    }
    Scalability::SetQualityLevels(Was);
}
} // namespace McpPictureQuality

TArray<TSharedPtr<FJsonValue>> ViewCaptureWarningsForMcp(FEditorViewportClient* Client)
{
    TArray<TSharedPtr<FJsonValue>> Warnings;
    // Nothing that ticks moves in a viewport that is not realtime. A Niagara effect in the picture has been run on for it
    // (McpRunEffectsInPicture); an old Cascade one is named, since warnings of every picture were acted on by nobody.
    if (const FString Still = Client && !Client->IsRealtime() ? McpEffectInPicture(Client->GetWorld(), McpViewportPicture(*Client)) : FString(); !Still.IsEmpty())
    {
        Warnings.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("The level viewport is not realtime, so the effect %s stands still or is missing in this picture (control_editor configure_viewport turns it on)."), *Still)));
    }
    // Over budget the renderer drops texture mips and every frame slows: a capture came back soft after 27 s, and only
    // the red line drawn into the picture said why.
    const double OverMB = double(GDemotedLocalMemorySize) / (1024.0 * 1024.0);
    if (OverMB >= 1.0)
    {
        Warnings.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("Video memory is %.0f MB over budget, so textures in this picture may be blurred and captures run slowly: lower the editor scalability (console command scalability 0) or close another application holding the GPU."), OverMB)));
    }
    return Warnings;
}

namespace
{
constexpr int32 SettleBlock = 32;
constexpr int32 MaxSettleRounds = 5;
} // namespace

// The frame as the mean colour of each 32 px block, two hex digits a channel (their sum alone read a red frame and a
// green one as the same): block means, so anti-aliasing jitter along an edge is not change.
FString ViewSignatureForMcp(const TArray<FColor>& Pixels, const FIntPoint Size)
{
    FString Signature;
    for (int32 BlockY = 0; BlockY + SettleBlock <= Size.Y; BlockY += SettleBlock)
    {
        for (int32 BlockX = 0; BlockX + SettleBlock <= Size.X; BlockX += SettleBlock)
        {
            int32 Sum[3] = {0, 0, 0};
            for (int32 Y = BlockY; Y < BlockY + SettleBlock; Y += 8)
            {
                for (int32 X = BlockX; X < BlockX + SettleBlock; X += 8)
                {
                    const FColor& Pixel = Pixels[Y * Size.X + X];
                    Sum[0] += Pixel.R;
                    Sum[1] += Pixel.G;
                    Sum[2] += Pixel.B;
                }
            }
            Signature += FString::Printf(TEXT("%02x%02x%02x"), Sum[0] / 16, Sum[1] / 16, Sum[2] / 16);
        }
    }
    return Signature;
}

// Under 0.5% of the blocks moved a channel's mean by more than 6 of 255.
bool ViewSignaturesMatchForMcp(const FString& A, const FString& B)
{
    if (A.Len() != B.Len() || A.IsEmpty()) return false;
    int32 Changed = 0;
    for (int32 At = 0; At + 5 < A.Len(); At += 6)
    {
        bool bMoved = false;
        for (int32 Digit = At; Digit < At + 6; Digit += 2)
        {
            const int32 Left = FParse::HexDigit(A[Digit]) * 16 + FParse::HexDigit(A[Digit + 1]);
            const int32 Right = FParse::HexDigit(B[Digit]) * 16 + FParse::HexDigit(B[Digit + 1]);
            bMoved |= FMath::Abs(Left - Right) > 6;
        }
        Changed += bMoved ? 1 : 0;
    }
    return Changed * 200 <= A.Len() / 6;
}

bool ViewFrameSettledForMcp(FViewport* Viewport, const TSharedPtr<FJsonObject>& Payload, const int32 Looks)
{
    TArray<FColor> Pixels;
    const FIntPoint Size = Viewport ? Viewport->GetSizeXY() : FIntPoint::ZeroValue;
    if (!Viewport || !Viewport->ReadPixels(Pixels, FReadSurfaceDataFlags(RCM_UNorm)) || Pixels.Num() < Size.X * Size.Y) return true;
    const FString Signature = ViewSignatureForMcp(Pixels, Size);
    double Round = GetJsonNumberField(Payload, TEXT("_settleRound"), 0.0);
    if ((Round >= Looks && ViewSignaturesMatchForMcp(Signature, GetJsonStringField(Payload, TEXT("_settleFrame")))) || Round >= MaxSettleRounds) return true;
    Payload->SetStringField(TEXT("_settleFrame"), Signature);
    Payload->SetNumberField(TEXT("_settleRound"), Round + 1.0);
    return false;
}
