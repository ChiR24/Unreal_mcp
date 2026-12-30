// Copyright (c) 2025 EngineWire Contributors
#include "Domains/Debug/Contracts/McpContracts.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/Solvers/Pratt/McpPratt.h"
#include "Foundation/Viewport/McpScreenshotResample.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/EngineVersion.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpContractsEditorTest, "EngineWire.Debug.Contracts.Editor",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A requirement on the editor: the open level by its path or its name, the project, the engine, whether Play runs, what is still
// being built, the memory left, and what is unsaved, an asset apart from the levels and by its name. A caller held to other paths is not told which level is open.
bool FMcpContractsEditorTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const auto Judge = [this](const FString& Text) {
        TSharedPtr<McpPratt::FNode> Root;
        FString Error;
        TestTrue(FString::Printf(TEXT("'%s' parses (%s)"), *Text, *Error), McpPratt::Parse(Text, Root, Error));
        return McpContracts::Judge(Root, nullptr, nullptr);
    };
    const auto Says = [this, &Judge](const FString& Text, const TCHAR* Verdict) {
        const McpContracts::FVerdict Got = Judge(Text);
        TestEqual(Text + TEXT(" (") + Got.Actual + TEXT(")"), Got.Verdict, FString(Verdict));
    };
    const UWorld* const Open = McpHandlerUtils::GetEditorWorld();
    if (!TestNotNull(TEXT("a level is open"), Open))
    {
        return false;
    }
    const FString Level = Open->GetOutermost()->GetName();
    Says(FString::Printf(TEXT("editor.level == \"%s\""), *Level), TEXT("ok"));
    Says(FString::Printf(TEXT("editor.level == \"%s\""), *FPackageName::GetShortName(Level)), TEXT("ok"));
    Says(FString::Printf(TEXT("editor.level != \"%s\""), *FPackageName::GetShortName(Level)), TEXT("failed"));
    Says(TEXT("editor.level == L_McpAnotherLevel"), TEXT("failed"));
    Says(TEXT("editor.level == /Game/McpElsewhere/") + FPackageName::GetShortName(Level), TEXT("failed"));
    Says(FString::Printf(TEXT("editor.project == \"%s\" and editor.playing == false"), FApp::GetProjectName()), TEXT("ok"));
    Says(TEXT("editor.project == McpAnotherProject"), TEXT("failed"));
    Says(TEXT("editor.saved == true"), TEXT("unknown"));
    Says(FString::Printf(TEXT("editor.engine == %d.%d and editor.engine > 4.27"), FEngineVersion::Current().GetMajor(), FEngineVersion::Current().GetMinor()), TEXT("ok"));
    Says(TEXT("editor.engine == 4.27"), TEXT("failed"));
    Says(FString::Printf(TEXT("editor.building == %d"), McpShaderJobsRemaining() + McpAssetBuildsRemaining()), TEXT("ok"));
    Says(TEXT("editor.building < 0"), TEXT("failed"));
    Says(TEXT("editor.freeMemoryGB > 0.01 and editor.freeMemoryGB < 100000"), TEXT("ok"));

    UPackage* const Package = CreatePackage(*(TEXT("/Game/McpEditorRead_") + FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    UStaticMesh* const Asset = NewObject<UStaticMesh>(Package, *FPackageName::GetShortName(Package), RF_Public | RF_Standalone);
    Package->SetDirtyFlag(true);
    Says(TEXT("editor.unsavedAssets == 0"), TEXT("failed"));
    Says(TEXT("editor.unsaved >= editor.unsavedAssets"), TEXT("ok"));
    {
        FMcpCapabilityPrincipal Elsewhere;
        Elsewhere.AllowedPathPrefixes = {TEXT("/Game/McpNobody")};
        const McpCapabilityPrincipal::FActiveRequestScope Scope(&Elsewhere);
        const McpContracts::FVerdict Held = Judge(TEXT("editor.level == L_McpAnotherLevel"));
        TestTrue(TEXT("a caller held to other paths is not told the level: ") + Held.Actual, Held.Verdict == TEXT("unknown") && !Held.Actual.Contains(Level));
        Says(TEXT("editor.unsaved == 0"), TEXT("ok"));
    }
    Package->SetDirtyFlag(false);
    Asset->ClearFlags(RF_Public | RF_Standalone);
    Asset->MarkAsGarbage();
    return true;
}
#endif
