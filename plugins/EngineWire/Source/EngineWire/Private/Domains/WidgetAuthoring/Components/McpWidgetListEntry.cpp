#include "Domains/WidgetAuthoring/Components/McpWidgetListEntry.h"

#include "Blueprint/IUserObjectListEntry.h"
#include "Blueprint/UserWidget.h"
#include "Components/ListViewBase.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/McpOwnTransaction.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Dom/JsonObject.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Misc/PackageName.h"
#include "Safety/McpSafeOperations.h"
#include "WidgetBlueprint.h"

namespace WidgetAuthoringHandlers
{
FString McpResolveListEntryClass(const FString& EntryPath, UClass*& OutClass, FString& OutCode)
{
    OutClass = nullptr;
    OutCode = TEXT("INVALID_ARGUMENT");
    if (EntryPath.TrimStartAndEnd().IsEmpty())
    {
        return TEXT("A list needs entryWidgetClass: the Widget Blueprint each entry is drawn with (/Game/UI/WBP_Row). "
                    "Without one the Widget Blueprint holding the list does not compile. Nothing was added.");
    }
    // A Widget Blueprint is loaded, and given the list-entry interface and saved, only inside the caller's paths; a
    // native class (/Script) is only read.
    const FString EntryPackage = FPackageName::ObjectPathToPackageName(EntryPath.TrimStartAndEnd());
    if (!EntryPackage.StartsWith(TEXT("/Script/")) && !McpCapabilityPrincipal::ActiveRequestPermitsPath(EntryPackage))
    {
        OutCode = TEXT("PATH_NOT_PERMITTED");
        return FString::Printf(TEXT("entryWidgetClass '%s' is outside the caller's allowed paths. Nothing was added."), *EntryPath);
    }
    UObject* Loaded = McpLoadAsset(EntryPath);
    if (const UWidgetBlueprint* EntryBP = Cast<UWidgetBlueprint>(Loaded))
    {
        OutClass = EntryBP->GeneratedClass;
    }
    else if (UClass* Class = Cast<UClass>(Loaded))
    {
        OutClass = Class;
    }
    else if (!Loaded)
    {
        OutClass = LoadObject<UClass>(nullptr, *EntryPath);
    }
    if (!OutClass || !OutClass->IsChildOf(UUserWidget::StaticClass()))
    {
        OutClass = nullptr;
        OutCode = TEXT("ASSET_NOT_FOUND");
        return FString::Printf(TEXT("entryWidgetClass '%s' is not a Widget Blueprint or UserWidget class that loads. Nothing was added."),
                               *EntryPath);
    }
    // A native class cannot be given the interface here, as a Widget Blueprint can.
    if (!OutClass->ImplementsInterface(UUserObjectListEntry::StaticClass()) && !Cast<UWidgetBlueprint>(OutClass->ClassGeneratedBy))
    {
        const FString Name = OutClass->GetName();
        OutClass = nullptr;
        return FString::Printf(TEXT("%s does not implement User Object List Entry, which a list entry must. Nothing was added."), *Name);
    }
    return FString();
}

void McpPrepareListEntryClass(UClass*& EntryClass, const TSharedPtr<FJsonObject>& Result)
{
    bool bInterfaceAdded = false;
    UWidgetBlueprint* EntryBP = Cast<UWidgetBlueprint>(EntryClass->ClassGeneratedBy);
    if (EntryBP && !EntryClass->ImplementsInterface(UUserObjectListEntry::StaticClass()))
    {
        // Another Blueprint's change, compiled and saved here: it is kept out of the undo step of the edit that needs
        // it (one handed over is paused), so undoing the list view does not take the interface off a saved Blueprint.
        const FMcpOwnTransaction::FPause StepPause;
        EntryBP->Modify();
        if (FBlueprintEditorUtils::ImplementNewInterface(EntryBP, MCP_CLASS_ID(UUserObjectListEntry::StaticClass())))
        {
            McpSafeCompileBlueprint(EntryBP);
            bInterfaceAdded = true;
            EntryClass = EntryBP->GeneratedClass;
            Result->SetBoolField(TEXT("entryBlueprintSaved"), McpSafeAssetSave(EntryBP));
        }
    }
    Result->SetBoolField(TEXT("entryInterfaceAdded"), bInterfaceAdded);
}

void McpSetListEntryClass(UWidget* List, UClass* EntryClass)
{
    // EntryWidgetClass is protected, with no setter outside the designer.
    if (FClassProperty* Property = FindFProperty<FClassProperty>(UListViewBase::StaticClass(), TEXT("EntryWidgetClass")))
    {
        Property->SetObjectPropertyValue_InContainer(List, EntryClass);
    }
}
}
