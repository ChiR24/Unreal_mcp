#pragma once

#include "CoreMinimal.h"

class UWidget;
class UWidgetAnimation;
class UWidgetBlueprint;
class UWidgetTree;

namespace WidgetAuthoringHelpers
{
void RegisterWidgetGuid(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget);
void UnregisterWidgetGuid(UWidgetBlueprint* WidgetBlueprint, UWidget* Widget);
void RegisterAnimationGuid(UWidgetBlueprint* WidgetBlueprint, UWidgetAnimation* Animation);
// A new animation AnimationName on WidgetBlueprint as the UMG editor makes one: its MovieScene of the same name at a
// 20 fps display rate, a playback range from 0 to EndSeconds plus one tick, its GUID registered. Null with OutError,
// before anything is made, when EndSeconds is past what the scene's tick rate holds.
UWidgetAnimation* McpCreateWidgetAnimation(UWidgetBlueprint* WidgetBlueprint, const FString& AnimationName, double EndSeconds,
                                           FString& OutError);
// Takes Animation out of the Blueprint as the UMG editor's delete does: out of Animations, renamed into the transient
// package so its name is free at once, and (5.6 and later) its variable GUID entry removed.
void RemoveWidgetAnimation(UWidgetBlueprint* WidgetBlueprint, UWidgetAnimation* Animation);
void RegisterAllWidgetGuids(UWidgetBlueprint* WidgetBlueprint);

// Frees Name under the tree before a widget is made or renamed to it. Undo takes an added widget out of the tree,
// marks it garbage and keeps the object, which still holds its name; NewObject over an object of another class, and a
// rename onto any object, are Fatal logs. What holds the name without being part of the tree moves to the transient
// package, outside the undo history: an undo would put a recorded rename back, and the engine makes room for that by
// renaming whatever holds the name by then, which is the new widget.
void McpReleaseWidgetName(UWidgetTree* WidgetTree, FName Name);
// The same for an animation's name under the Blueprint, which an undone create leaves held.
void McpReleaseAnimationName(UWidgetBlueprint* WidgetBlueprint, FName Name);
}
