#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class UClass;
class UWidget;

namespace WidgetAuthoringHandlers
{
// The widget class a List View or Tree View draws each entry with, from entryWidgetClass (a Widget Blueprint path, or
// a UserWidget class). Without one the Widget Blueprint holding the list does not compile ("has no EntryWidgetClass
// specified"), so a list added with none broke every later compile of it. Empty when it resolves; else why not, with
// OutCode.
FString McpResolveListEntryClass(const FString& EntryPath, UClass*& OutClass, FString& OutCode);

// Sets List's entry class. A Widget Blueprint that is not yet a list entry is made one as the Details panel's
// Interfaces list does (UserObjectListEntry) and compiled; returns whether it was.
// Sets the list's entry class. An entry Widget Blueprint without User Object List Entry is given it (in the open undo
// step), compiled and saved, so the list's Blueprint still compiles after a restart: entryInterfaceAdded and, then,
// entryBlueprintSaved go into Result.
void McpSetListEntryClass(UWidget* List, UClass* EntryClass, const TSharedPtr<FJsonObject>& Result);
}
