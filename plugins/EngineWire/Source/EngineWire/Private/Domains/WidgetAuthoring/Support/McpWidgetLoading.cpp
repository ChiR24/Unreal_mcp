#include "Domains/WidgetAuthoring/Support/McpWidgetBPLoading.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetResolve.h"
#include "Foundation/BridgeHelpers/Security/McpAssetPathCanonical.h"
#include "Safety/McpSafeOperations.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Domains/WidgetAuthoring/Support/McpWidgetGuidRegistry.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Editor.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"
#include "WidgetBlueprint.h"
#include "Animation/WidgetAnimation.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Widget.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "EngineWireSubsystem.h"

namespace WidgetAuthoringHelpers
{
static UWidgetBlueprint* LoadWidgetBlueprintRaw(const FString& WidgetPath)
{
    // A class path (WBP_X_C) names the generated class, not the Blueprint.
    if (WidgetPath.EndsWith(TEXT("_C")))
    {
        return nullptr;
    }
    // The shared canonicalizer: the /Content alias the gate accepts as /Game's, and a bare path under /Game.
    const FString Path = McpCanonicalizeContentPath(WidgetPath, true);
    FString Loaded;
    return Path.IsEmpty() ? nullptr : McpLoadCanonicalAsset<UWidgetBlueprint>(Path, Loaded);
}
// The widget compiler ensures that every source widget and animation has a
// WidgetVariableNameToGuidMap entry. Assets authored before the registry existed (or renamed
// without moving their entry) trip that ensure on the next compile, so repair the map on load.
UWidgetBlueprint* LoadWidgetBlueprint(const FString& WidgetPath)
{
    UWidgetBlueprint* WidgetBP = LoadWidgetBlueprintRaw(WidgetPath);
    if (WidgetBP)
    {
        RegisterAllWidgetGuids(WidgetBP);
    }
    return WidgetBP;
}
UWidgetBlueprint* LoadWidgetBlueprintOrReply(UEngineWireSubsystem& Subsystem, const FString& RequestId,
                                             const TSharedPtr<FMcpBridgeWebSocket>& Socket, const FString& WidgetPath)
{
    UWidgetBlueprint* WidgetBP = LoadWidgetBlueprint(WidgetPath);
    if (!WidgetBP)
    {
        Subsystem.SendAutomationError(Socket, RequestId, TEXT("Widget blueprint not found"), TEXT("NOT_FOUND"));
    }
    return WidgetBP;
}
FString WidgetBlueprintPackagePath(const UWidgetBlueprint* WidgetBP)
{
    return WidgetBP && WidgetBP->GetOutermost() ? WidgetBP->GetOutermost()->GetName() : FString();
}

bool RefreshWidgetBlueprintClass(UWidgetBlueprint* WidgetBP)
{
    if (!WidgetBP || (McpHandlerUtils::IsPlaySessionRunning()))
    {
        return false;
    }
    const bool bCompiled = McpSafeCompileBlueprint(WidgetBP);
    // The engine only relinks the Blueprints that read this one's widgets, mapping each old property to a new one
    // by name, so removing a widget left their compiled code pointing at nothing - and a widget of that name added
    // back did not repair it: a game mode focusing the rebuilt PlayButton failed every play with "Attempted to
    // access missing property" while it still read up to date. Compiled in full, each finds the widget by name again
    // (or reports that it is gone).
    TArray<UBlueprint*> Dependents;
    FBlueprintEditorUtils::GetDependentBlueprints(WidgetBP, Dependents);
    for (UBlueprint* Dependent : Dependents)
    {
        McpSafeCompileBlueprint(Dependent);
    }
    return bCompiled;
}

bool MarkWidgetBlueprintModifiedAndSave(UWidgetBlueprint* WidgetBP)
{
    if (!WidgetBP)
    {
        return false;
    }
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(WidgetBP);
    return McpSafeOperations::McpSafeAssetSave(WidgetBP);
}

bool CompileAndSaveWidgetBlueprint(UWidgetBlueprint* WidgetBP, const TSharedPtr<FJsonObject>& Result)
{
    const bool bCompiled = RefreshWidgetBlueprintClass(WidgetBP);
    Result->SetBoolField(TEXT("compiled"), bCompiled);
    const bool bSaved = bCompiled && McpSafeOperations::McpSafeAssetSave(WidgetBP);
    Result->SetBoolField(TEXT("saved"), bSaved);
    return bSaved;
}

bool SaveWidgetOrReply(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket,
                       UWidgetBlueprint* WidgetBP, const TSharedPtr<FJsonObject>& Result)
{
    if (CompileAndSaveWidgetBlueprint(WidgetBP, Result)) return true;
    Result->SetStringField(TEXT("widgetPath"), WidgetBlueprintPackagePath(WidgetBP));
    Subsystem.SendAutomationResponse(Socket, RequestId, false, TEXT("Widget changed in memory but was not compiled and saved."), Result,
        Result->GetBoolField(TEXT("compiled")) ? TEXT("SAVE_FAILED") : TEXT("COMPILE_FAILED"));
    return false;
}

UWidgetAnimation* FindWidgetAnimation(UWidgetBlueprint* WidgetBP, const FString& AnimationName)
{
    for (UWidgetAnimation* Anim : WidgetBP->Animations)
    {
        if (Anim && Anim->GetName().Equals(AnimationName, ESearchCase::IgnoreCase))
        {
            return Anim;
        }
    }
    return nullptr;
}

UWidgetAnimation* ResolveWidgetAnimation(UEngineWireSubsystem& Subsystem, const FString& RequestId,
                                         TSharedPtr<FMcpBridgeWebSocket> Socket, const TSharedPtr<FJsonObject>& Payload,
                                         UWidgetBlueprint*& OutWidgetBP)
{
    const FString WidgetPath = GetJsonStringField(Payload, TEXT("widgetPath"));
    const FString AnimationName = GetJsonStringField(Payload, TEXT("animationName"));
    if (WidgetPath.IsEmpty() || AnimationName.IsEmpty())
    {
        Subsystem.SendAutomationError(Socket, RequestId,
            TEXT("Missing required parameters: widgetPath, animationName"), TEXT("MISSING_PARAMETER"));
        return nullptr;
    }
    OutWidgetBP = LoadWidgetBlueprintOrReply(Subsystem, RequestId, Socket, WidgetPath);
    if (!OutWidgetBP)
    {
        return nullptr;
    }
    UWidgetAnimation* Animation = FindWidgetAnimation(OutWidgetBP, AnimationName);
    if (!Animation)
    {
        Subsystem.SendAutomationError(Socket, RequestId,
            FString::Printf(TEXT("Animation '%s' not found; create it with create_widget_animation first"), *AnimationName),
            TEXT("ANIMATION_NOT_FOUND"));
    }
    return Animation;
}
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Testing/McpIsolatedTest.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetBlueprintGeneratedClass.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveWidgetSave, "EngineWire.Preservation.WidgetSave", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveWidgetSave::RunTest(const FString&)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    UPackage* Package = McpCreatePackageOrNull(TEXT("/Temp/McpWidgetSave_") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
    if (!TestNotNull(TEXT("private package"), Package)) return false;
    UWidgetBlueprint* BP = Cast<UWidgetBlueprint>(FKismetEditorUtilities::CreateBlueprint(UUserWidget::StaticClass(), Package,
        TEXT("WBP_Unsaved"), BPTYPE_Normal, UWidgetBlueprint::StaticClass(), UWidgetBlueprintGeneratedClass::StaticClass()));
    ON_SCOPE_EXIT { McpLetGoBlueprint(BP); Package->SetDirtyFlag(false); Package->MarkAsGarbage(); };
    if (!TestNotNull(TEXT("widget blueprint"), BP)) return false;
    auto* Bridge = GEditor->GetEditorSubsystem<UEngineWireSubsystem>();
    const FString Id = FGuid::NewGuid().ToString();
    const auto Result = MakeShared<FJsonObject>();
    const auto Reply = McpCaptureResponse(Id, [&] {
        TestFalse(TEXT("no second success reply"), WidgetAuthoringHelpers::SaveWidgetOrReply(*Bridge, Id, nullptr, BP, Result));
    }, false);
    TestTrue(TEXT("compiled, not saved"), Result->GetBoolField(TEXT("compiled")) && !Result->GetBoolField(TEXT("saved")));
    TestEqual(TEXT("save refused by the real sink"), Reply.ErrorCode, FString(TEXT("SAVE_FAILED")));
    return true;
}
#endif
