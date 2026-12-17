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

// Makes EntryClass fit to draw a list's entries, before the list is made. An entry Widget Blueprint that is not yet a
// list entry is made one as the Details panel's Interfaces list does (UserObjectListEntry), then compiled and saved,
// so the list's Blueprint still compiles after a restart: entryInterfaceAdded and, then, entryBlueprintSaved go into
// Result, and EntryClass is the class to set. It is another asset's change and stays out of the list's undo step (a
// step handed over is paused across it), which is why it runs before the list widget exists: see AddConfiguredWidget.
void McpPrepareListEntryClass(UClass*& EntryClass, const TSharedPtr<FJsonObject>& Result);

// Sets List's entry class, which McpPrepareListEntryClass has made fit.
void McpSetListEntryClass(UWidget* List, UClass* EntryClass);
}
