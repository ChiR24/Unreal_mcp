#pragma once

#include "CoreMinimal.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetResolve.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"

#include "Components/Button.h"
#include "Sound/SoundBase.h"
#include "Styling/SlateColor.h"

// The default style's brushes are tinted grey (and darker when pressed), and that tint multiplies the background
// colour: a gold button drew olive. The asked colour is the resting face; hover lifts it and press dims it.
inline void McpSetButtonFaceColor(UButton *Button, const FLinearColor &Color) {
  FButtonStyle Style = MCP_UBUTTON_GET_STYLE(Button);
  Style.Normal.TintColor = FSlateColor(FLinearColor::White);
  Style.Hovered.TintColor = FSlateColor(FLinearColor(1.25f, 1.25f, 1.25f, 1.0f));
  Style.Pressed.TintColor = FSlateColor(FLinearColor(0.75f, 0.75f, 0.75f, 1.0f));
  Style.Disabled.TintColor = FSlateColor(FLinearColor(0.45f, 0.45f, 0.45f, 0.7f));
  Button->SetStyle(Style);
  Button->SetBackgroundColor(Color);
}

// A button's hover and press sounds live in its style, and nothing on the
// published surface reached them: a menu got click sounds only by wiring every
// button's OnHovered/OnClicked to PlaySound2D. An empty path clears the sound.
inline bool McpApplyButtonSound(UWidget *Widget, const TCHAR *Field, const FString &SoundPath,
                                FString &OutError, bool bWrite = true) {
  UButton *Button = Cast<UButton>(Widget);
  if (!Button) {
    OutError = FString::Printf(TEXT("%s has no `%s`; only Button carries hover and press sounds."),
                               *Widget->GetClass()->GetName(), Field);
    return false;
  }
  // Through the shared canonicalizer and the strict loader, as every other asset path a request names.
  const FString SafeSoundPath = SanitizeProjectRelativePath(SoundPath);
  FString ResolvedSoundPath;
  UObject *Sound = SafeSoundPath.IsEmpty() ? nullptr : McpLoadCanonicalAsset<USoundBase>(SafeSoundPath, ResolvedSoundPath);
  if (!SoundPath.IsEmpty() && !Sound) {
    OutError = FString::Printf(TEXT("`%s` %s is not a sound asset; pass a SoundCue, SoundWave or ")
                               TEXT("MetaSound path such as /Game/Audio/SC_Click."), Field, *SoundPath);
    return false;
  }
  FButtonStyle Style = MCP_UBUTTON_GET_STYLE(Button);
  (FCString::Strcmp(Field, TEXT("hoverSoundPath")) == 0 ? Style.HoveredSlateSound
                                                         : Style.PressedSlateSound)
      .SetResourceObject(Sound);
  if (bWrite) { Button->SetStyle(Style); }
  return true;
}
