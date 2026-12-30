// Copyright (c) 2025 EngineWire Contributors
//
// What an assertion reads of the editor itself: editor.level (the open level, compared by its path or by its name alone),
// editor.project, editor.engine, editor.playing, how many packages hold unsaved changes: editor.unsaved, and
// editor.unsavedAssets, which leaves the levels out, how much is still being built (editor.building) and what memory the
// machine has left (editor.freeMemoryGB). Required of a call, they keep it from running in another project or level than it
// was written for, over somebody's unsaved work, or in an editor that is busy, where several sessions share one: each of
// their scripts began with hundreds of characters that asked for these one by one.

#include "Domains/Debug/Contracts/McpContractsVerdict.h"

#include "Foundation/Diagnostics/McpLowMemory.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/Viewport/McpScreenshotResample.h"
#include "Misc/App.h"
#include "Misc/EngineVersion.h"
#include "Misc/PackageName.h"
#include "Safety/McpSafeOperationsAssetSave.h"

namespace McpContracts
{
bool ReadsEditor(const McpPratt::FNode& Node)
{
    return (Node.Path.Num() == 2 && Node.Path[0] == TEXT("editor"))
        || Node.Args.ContainsByPredicate([](const TSharedPtr<McpPratt::FNode>& Arg) { return Arg.IsValid() && ReadsEditor(*Arg); });
}

bool ReadEditor(const FString& Name, FValue& Out, TArray<FString>& Shown, FVerdict& OutVerdict)
{
    FString Which;
    if (Name == TEXT("level"))
    {
        const UWorld* World = McpHandlerUtils::GetEditorWorld();
        if (!World || !McpCapabilityPrincipal::ActiveRequestPermitsObject(World))
        {
            OutVerdict = Unknown(TEXT("the open level lies outside the paths this caller is held to"));
            return false;
        }
        Out.Text = World->GetOutermost()->GetName();
        Out.Short = FPackageName::GetShortName(Out.Text);
    }
    else if (Name == TEXT("project"))
    {
        Out.Text = FApp::GetProjectName();
    }
    else if (Name == TEXT("engine"))
    {
        Out.Text = FEngineVersion::Current().ToString(EVersionComponent::Minor);
        Out.bNumber = true;
        Out.Number = FCString::Atod(*Out.Text);
    }
    else if (Name == TEXT("building"))
    {
        const int32 Shaders = McpShaderJobsRemaining(), Assets = McpAssetBuildsRemaining();
        Out.bNumber = true;
        Out.Number = Shaders + Assets;
        Out.Text = FString::FromInt(Shaders + Assets);
        Which = Shaders + Assets == 0 ? FString() : FString::Printf(TEXT(": %d shader job(s), %d mesh(es) and texture(s)"), Shaders, Assets);
    }
    else if (Name == TEXT("freeMemoryGB"))
    {
        Out.bNumber = true;
        Out.Number = double(McpLowMemory::Left()) / McpLowMemory::GB;
        Out.Text = FString::Printf(TEXT("%.1f"), Out.Number);
    }
    else if (Name == TEXT("playing"))
    {
        Out.bNumber = true;
        Out.Number = McpHandlerUtils::IsPlaySessionRunning() ? 1.0 : 0.0;
        Out.Text = Out.Number > 0.0 ? TEXT("True") : TEXT("False");
    }
    else if (Name == TEXT("unsaved") || Name == TEXT("unsavedAssets"))
    {
        int32 Levels = 0;
        TArray<UPackage*> Packages = McpSafeOperations::McpToldBlockingDirtyPackages(Levels);
        Packages.RemoveAt(0, Name == TEXT("unsaved") ? 0 : Levels);
        Out.bNumber = true;
        Out.Number = Packages.Num();
        Out.Text = FString::FromInt(Packages.Num());
        for (int32 Index = 0; Index < Packages.Num() && Index < 3; ++Index)
        {
            Which += (Index > 0 ? TEXT(", ") : TEXT(": ")) + Packages[Index]->GetName();
        }
        Which += Packages.Num() > 3 ? TEXT(", ...") : TEXT("");
    }
    else
    {
        OutVerdict = Unknown(TEXT("of the editor, an assertion reads editor.level, editor.project, editor.engine, editor.playing, editor.unsaved, editor.unsavedAssets, editor.building and editor.freeMemoryGB"));
        return false;
    }
    Shown.Add(FString::Printf(TEXT("editor.%s is %s%s"), *Name, *Out.Text, *Which));
    return true;
}
} // namespace McpContracts
