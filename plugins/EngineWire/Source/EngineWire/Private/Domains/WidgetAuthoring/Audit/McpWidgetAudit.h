#pragma once

#include "CoreMinimal.h"

class FJsonValue;
class UUserWidget;
class UWidgetBlueprint;
namespace WidgetAuthoringHelpers { struct FMcpTextLayers; }

// manage_blueprint audit_widget: a Widget Blueprint laid out offscreen at several screen sizes (the preview's draw) and
// checked the way a UI reviewer would: what leaves the screen or the safe area, text cut off by its box, widgets on top
// of each other, buttons too small to touch, text that does not stand out from what is behind it, and edges that
// almost line up. Reads only. Collecting is McpWidgetAuditCollect.cpp; the checks are rule set widget, fed and
// rendered by McpWidgetAuditChecks.cpp, McpWidgetAuditContrast.cpp and McpWidgetAuditViewModel.cpp.
namespace McpWidgetAudit
{
enum class EKind : uint8
{
    Panel,
    Text,
    Image,
    Interactive,
    Other
};

/** One visible widget as laid out. Rect is in screen pixels; Local and Desired in Slate units (before DPI scaling). */
struct FItem
{
    FString Name;
    EKind Kind = EKind::Other;
    FBox2D Rect = FBox2D(ForceInit);
    FVector2D Local = FVector2D::ZeroVector;
    FVector2D Desired = FVector2D::ZeroVector;
    TArray<int32> Ancestors; // indices of the visible widgets it sits in, nearest first
    bool bScrolled = false;  // inside a scroll box: its content may run past the screen on purpose
    bool bRetained = false;  // inside a retainer box: drawn through its texture, so the text layers do not hold its glyphs
    bool bWraps = false;     // a text that wraps to its box
    FString Text;
    float FontSize = 0.f;
    bool bBold = false;
    bool bColorSet = false; // Color is the text's own (not inherited from its parent)
    bool bTextBlock = false; // a text block (not a rich text): the drawing's text layers hold it
    FLinearColor Color = FLinearColor::White;
    float OutlineSize = 0.f; // the font's outline, Slate units: one this wide is the halo the letters read against
    FLinearColor OutlineColor = FLinearColor::Black;
    bool bFocusable = false; // takes keyboard and gamepad focus (and is enabled)
    // Navigation per direction (left, right, up, down): escape (empty), explicit, wrap, stop or custom, and for explicit
    // the name of the widget it goes to.
    FString Nav[4];
    FString NavTo[4];
};

struct FFinding
{
    FString Kind; // off_screen, clipped_text, overlap, unsafe, small_target, low_contrast, misaligned, unreachable_focus, focus_trap, mvvm_*
    int32 Severity = 0;
    FString Widget;
    FString Other;
    FBox2D Rect = FBox2D(ForceInit);
    FString Detail;
};

struct FOptions
{
    double SafeZone = 0.9;      // the title-safe share of each side of the screen
    double MinTarget = 0.0;     // touch: the smallest side an interactive widget may have, in Slate units (0: not checked)
    double NearMissPx = 4.0;    // edges this close but not equal read as misaligned
};

/** The visible widgets of Widget as it was last drawn, in tree order (a parent before its children). OutHidden gets the
 *  name of the top widget of each part that was not drawn (hidden, collapsed or fully transparent). */
TArray<FItem> Collect(UUserWidget& Widget, TArray<FString>* OutHidden = nullptr);

/** Layout and contrast findings for Items on a screen of Size pixels, judged by rule set widget (Resources/Rules/
 *  widget.dl): off_screen, clipped_text, unsafe, small_target, overlap, misaligned, and low_contrast for each text
 *  against the pixels around it (Pixels raw, alpha 0 where nothing drew; none: contrast is not checked). With Layers
 *  (McpDrawWidget's text layers) a text block is measured against what is drawn behind its glyphs, and one drawn under
 *  something opaque is covered_text, not judged against what covers it. False with OutError when the rule set did not
 *  load or refused a fact. */
bool CheckScreen(const TArray<FItem>& Items, const TArray<FColor>& Pixels, FIntPoint Size, const FOptions& Options, TArray<FFinding>& Out,
                 FString* OutError = nullptr, const WidgetAuthoringHelpers::FMcpTextLayers* Layers = nullptr);

/** unreachable_focus and focus_trap findings (McpWidgetAuditFocus.cpp): gamepad and arrow-key navigation from the first
 *  focusable widget, searched with McpModelCheck. False when a custom navigation rule leaves it unmodelled, or the model
 *  checker's rule set did not load. */
bool CheckFocus(const TArray<FItem>& Items, FIntPoint Size, TArray<FFinding>& Out);

// McpWidgetAuditViewModel.cpp: the Widget Blueprint's MVVM bindings (mvvm_broken_path, mvvm_type_mismatch,
// mvvm_not_notifying, mvvm_disabled_binding, mvvm_unused_viewmodel), judged by rule set widget; false when it has no
// view, or with OutError when the rule set did not load.
bool CheckViewModels(UWidgetBlueprint& Widget, TArray<FFinding>& Out, FString* OutError = nullptr);

/** WCAG 2.x contrast ratio of two sRGB colours, 1 to 21. */
double ContrastRatio(const FColor& A, const FColor& B);

/** Screen sizes from "WxH" strings (64-3840 by 64-2160, at most 6); no Values gives 1920x1080, 1280x720 and 3440x1440.
 *  False with OutError naming Field when a size cannot be read. */
bool ParseSizes(const TArray<TSharedPtr<FJsonValue>>* Values, const TCHAR* Field, TArray<FIntPoint>& Out, FString& OutError);
} // namespace McpWidgetAudit
