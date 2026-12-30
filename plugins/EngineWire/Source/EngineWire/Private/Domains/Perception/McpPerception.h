// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Foundation/Datalog/McpDatalog.h"
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class AActor;
class IConsoleVariable;
class UMaterialInterface;
class UTexture;
class FEditorViewportClient;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UWorld;
struct FExpressionInput;
namespace McpInspectHandlers
{
struct FMcpViewCapture;
}
namespace McpBudgetManifest
{
struct FResolved;
}

// inspect analyze_view: the level viewport's picture judged as a reviewer would, in numbers a model that cannot see it
// can act on: where the eye goes (saliency, and the share each actor draws), the palette and how its hues sit together,
// how the light falls (exposure, contrast, the key and fill on a subject, a colour cast) and what costs most to shade.
namespace McpPerception
{
/** The frame on a coarse grid of cells (block averages of the viewport's pixels): each cell's colour as shown (sRGB,
 *  0-1), its OKLab colour (L 0-1, a and b about -0.4 to 0.4) and the actor drawn at its centre (null for none). */
struct FFrame
{
    int32 Width = 0;
    int32 Height = 0;
    int32 Block = 1; // viewport pixels per cell side
    TArray<FLinearColor> Color;
    TArray<FVector3f> Lab;
    TArray<AActor*> Actor;
};

/** The frame of a viewport capture, on a grid of cells about 240 across (McpPerceptionAnalyze). */
FFrame BuildFrame(const McpInspectHandlers::FMcpViewCapture& View);

/** The mean colour, as shown (bytes over 255), of View's Block-pixel square at block column X and row Y. */
FLinearColor BlockMean(const McpInspectHandlers::FMcpViewCapture& View, int32 X, int32 Y, int32 Block);

/** OKLab (Ottosson 2020) of an sRGB colour (0-1, as displayed). */
FVector3f OkLab(const FLinearColor& Srgb);

/** sRGB's transfer: a value as displayed (0-1) to linear light, and linear light (held to 0-1) to its displayed value. */
float SrgbToLinear(float Value);
float LinearToSrgb(float Value);

/** Saliency by Boolean Map Saliency (Zhang and Sclaroff 2016) on OKLab: the share of the frame's saliency each actor
 *  draws (top 5), where the most salient cell is, and the subject's share and rank when named (McpPerceptionSaliency). */
TSharedPtr<FJsonObject> Saliency(const FFrame& Frame, const AActor* Subject);

/** The Boolean Map Saliency of each cell of Frame (unnormalised, blurred), the map Saliency reads. */
TArray<double> SaliencyMap(const FFrame& Frame);

/** How the shot is composed (McpPerceptionComposition): proportion (where the subject or the eye's focus sits against the
 *  thirds and the centre, how much of the frame it fills, how the visual weight balances), depth (the share of the frame
 *  in front of, at and behind the subject, from the scene depth in cm per cell; empty when it could not be drawn),
 *  silhouette (the contrast along the subject's outline against what is behind it) and colour harmony (Palette's
 *  harmony, passed in), each scored 0 to 1, with notes saying what to change. Subject null: the actor the eye goes to.
 *  Judged by rule set composition; null with OutError when it does not run. */
TSharedPtr<FJsonObject> Composition(const FFrame& Frame, const TArray<double>& Saliency, const TArray<float>& DepthCm,
                                    const AActor* Subject, const TSharedPtr<FJsonObject>& Harmony, FString* OutError = nullptr);

/** The palette (OKLab k-means, 5 colours with shares), the best-fitting hue template of Cohen-Or et al. (2006) with how
 *  far the hues sit outside it, and the colour cast of near-neutral surfaces (McpPerceptionColor). A score only. */
TSharedPtr<FJsonObject> Palette(const FFrame& Frame);

/** Of the materials Actor draws with, how many no light shades (X), of how many (Y). With OutOfMeshes those of its static and
 *  skeletal meshes alone, the sky left out, and the first unlit one. */
FIntPoint UnlitMaterials(const AActor& Actor, const UMaterialInterface** OutOfMeshes = nullptr);

/** The level's actors whose meshes draw with unlit materials, the largest first: what is still old after a level got new ones. */
TSharedPtr<FJsonObject> UnlitInLevel(UWorld& World);

/** Exposure (a lightness histogram, clipped and crushed shares, contrast, flat lighting) and, for a subject lit by the
 *  scene's sun, its key to fill ratio in stops from the lit and shadowed sides (McpPerceptionLight). Normals are world
 *  normals, one per cell (empty when there is no subject or no sun); ToSun points at the sun. */
TSharedPtr<FJsonObject> Light(const FFrame& Frame, const AActor* Subject, const TArray<FVector3f>& Normals, const FVector3f& ToSun);

/** How much of the frame, and of each actor, the shader complexity view draws at a high cost: the viewport is drawn
 *  once in that view mode and put back (McpPerceptionCost). */
TSharedPtr<FJsonObject> ShaderCost(FEditorViewportClient& Client, const FFrame& Frame);

/** describe_view compareWith: OutCamera names the camera the frame saved under that name was taken from, so the capture
 *  is taken from there (it stays Payload without compareWith). False with OutError and OutCode: VIEW_BASELINE_NOT_FOUND,
 *  or CAMERA_MOVED when the payload names another location or rotation (McpPerceptionDiff). */
bool PrepareViewDiff(const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FJsonObject>& OutCamera, FString& OutError, FString& OutCode);

/** For the frames of describe_view's saveAs and compareWith: the level viewport's exposure held fixed while they are drawn
 *  (McpPerceptionExposure.cpp), metered manually at the exposure the frame saved under compareWith was drawn at, else
 *  at the exposure the view has adapted to now; the viewport's own exposure setting and the metering are put back when
 *  it ends. Auto exposure keeps adapting
 *  from frame to frame, and frames drawn seconds apart at two exposures differ where nothing in the level did: most
 *  of all where the frame holds extreme values (on the Linux editor's software Vulkan, a band along the bottom and right
 *  edges that bloom turns into blocks of colour whose look follows the exposure). Drawn at one exposure, the same scene
 *  gives the same frame. A viewport already set to a fixed exposure is left as it is. */
class FViewExposureHold
{
public:
    explicit FViewExposureHold(const TSharedPtr<FJsonObject>& Payload);
    ~FViewExposureHold();
    FViewExposureHold(const FViewExposureHold&) = delete;
    FViewExposureHold& operator=(const FViewExposureHold&) = delete;
    /** The exposure (the scale the scene is drawn at) the frames are drawn at, while a hold is alive; false when none is
     *  known (no adapted exposure yet, or the renderer never read it back). */
    static bool Current(float& OutExposure);
    /** {exposure, held (the exposure reached the frame), frames (drawn for it)}; null when nothing was held. */
    TSharedPtr<FJsonObject> Describe() const;

private:
    float Asked = 0.f;
    float ReadBack = 0.f;
    int32 Frames = 0;
    FEditorViewportClient* Client = nullptr;
    IConsoleVariable* Metering = nullptr;
    int32 PreviousMetering = -1;
    float PreviousEv100 = 0.f;
    bool bPreviousFixed = false;
    bool bHeld = false;
};

/** The exposure the frame saved as Name was drawn at; false when there is none or it was drawn without one. */
bool SavedViewExposure(const FString& Name, float& OutExposure);

/** describe_view saveAs and compareWith on a frame drawn as the game shows it: OutChange is what changed since the frame
 *  saved under compareWith (null without it), then the frame is kept under saveAs with the renderer's own noise, read
 *  from a second capture. False with OutError and OutCode: VIEW_SIZE_CHANGED, CAMERA_MOVED (another field of view), or
 *  a capture refusal. */
bool DiffView(const TSharedPtr<FJsonObject>& Payload, const McpInspectHandlers::FMcpViewCapture& View,
              TSharedPtr<FJsonObject>& OutChange, FString& OutError, FString& OutCode);

/** Surfaces judged against physically based ranges by rule set pbr (Resources/Rules/pbr.dl, McpPerceptionPbrJudge.cpp):
 *  too_dark, too_bright, dark_metal, partial_metallic and mirror_roughness, each when a quarter of the cells (half for a
 *  mirror) shows it, and renders_black for a surface with its lit view read. Each surface is added, then all are judged
 *  in one run. */
class FPbrJudge
{
public:
    /** A surface's cells (base colour as shown, sRGB; metallic and roughness 0-1), and, for renders_black, each cell as
     *  the lit view shows it and the share of the rest of the view drawn black. Its id. */
    int32 Add(const TArray<FColor>& Base, const TArray<float>& Metal, const TArray<float>& Rough, const TArray<FLinearColor>* Shown = nullptr,
              double OthersBlackShare = 0.0);
    /** Judges every surface added; false with OutError when the rule set did not load. */
    bool Run(FString& OutError);
    /** Surface Id's findings, in the order listed above. */
    const TArray<FString>& Findings(int32 Id) const { return Out[Id]; }

private:
    McpDatalog::FFactSet Facts;
    TArray<TArray<FString>> Out;
};

/** One actor's pbr findings (FPbrJudge on its cells alone). */
TArray<FString> PbrFindings(const TArray<FColor>& Base, const TArray<float>& Metal, const TArray<float>& Rough);

/** audit_materials' renders_black: an actor drawn black where its base colour is not (Shown is each cell as the lit view
 *  shows it, Base the G-buffer's base colour there): half its cells under 2% with a lit base colour, while under a quarter
 *  of the rest of the frame (OthersBlackShare) is that dark, so it is the actor and not the scene's light. Light that
 *  never reaches it, broken normals or a NaN in its shading draw it so (FPbrJudge on its cells alone). */
bool RendersBlack(const TArray<FLinearColor>& Shown, const TArray<FColor>& Base, double OthersBlackShare);

/** audit_materials' asset_ranges (McpPerceptionAssetRanges.cpp): each lit, opaque surface material under Root judged by
 *  FPbrJudge from its constants, parameters and sampled textures, without drawing it. Null with OutError when the rule
 *  set did not load. */
TSharedPtr<FJsonObject> AssetRanges(const FString& Root, FString& OutError);

/** What Input reads in Material where that is a constant or a parameter of its own (told in OutSource); false for a graph. */
ENGINEWIRE_API bool PlainInput(const UMaterialInterface& Material, const FExpressionInput& Input, FLinearColor& Out, FString* OutSource = nullptr);

/** The actors in view as the G-buffer holds them: the viewport drawn in the Buffer Visualization view mode for base
 *  colour, metallic and roughness and put back; lit, opaque actors judged by FPbrJudge, the others skipped. Null with
 *  OutError when the rule set did not load. */
TSharedPtr<FJsonObject> PbrAsRendered(FEditorViewportClient& Client, const FFrame& Frame, FString& OutError);

/** Every texture a material samples, at every quality level and feature level (McpPerceptionTexel). A primitive
 *  component's own GetUsedTextures asks for one quality level, and with EMaterialQualityLevel::Num it found none on 5.8. */
ENGINEWIRE_API TArray<UTexture*> UsedTexturesOf(const UMaterialInterface* Material);

/** 1 when a slot's texel density is Tolerance times its reference or more, -1 at 1 / Tolerance or less, else 0. */
int32 TexelVerdict(double Ratio, double Tolerance = 4.0);

/** What a slot's texel density is judged against: the project's target (the budget manifest's texelsPerMetre), else the
 *  median of the slots judged; Tolerance times over or under it is an outlier. Source and Platform say where it came from
 *  (McpBudgetManifest's sources), for the reply. */
struct FTexelReference
{
    double TargetPerMetre = 0.0; // 0: the median
    double Tolerance = 4.0;
    FString Source;
    FString Platform;
};

/** The texel reference a project's budgets set (McpBudgetManifest): its target and tolerance, else the median, fourfold. */
FTexelReference TexelReferenceOf(const McpBudgetManifest::FResolved& Budgets);

/** Texel density of each material slot of the actors' static meshes, against Reference (McpPerceptionTexel). */
TSharedPtr<FJsonObject> TexelDensity(const TSet<const AActor*>& Actors, const FTexelReference& Reference);

/** Groups of the level's static mesh actors drawing one mesh with one set of materials, worth instancing. */
TSharedPtr<FJsonObject> InstancingGroups(UWorld* World);

/** inspect audit_materials (McpPerceptionAudit). */
bool HandleAuditMaterials(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                          TSharedPtr<FMcpBridgeWebSocket> Socket);

/** inspect contact_sheet: an actor from several sides in one labelled image (McpPerceptionSheet). */
bool HandleContactSheet(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                        TSharedPtr<FMcpBridgeWebSocket> Socket);

/** inspect analyze_view. */
bool HandleAnalyzeView(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                       TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpPerception
