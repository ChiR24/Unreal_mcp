// Copyright (c) 2025 EngineWire Contributors
//
// What an assertion reads of the editor itself: editor.level (the open level, compared by its path or by its name alone),
// editor.project, editor.playing, and how many packages hold unsaved changes: editor.unsaved, and editor.unsavedAssets,
// which leaves the levels out. Required of a call, they keep it from running in another project or level than it was
// written for, or over somebody's unsaved work, in an editor several sessions share.

#include "Domains/Debug/Contracts/McpContractsVerdict.h"

#include "Foundation/McpCapabilityPrincipal.h"
#include "Misc/App.h"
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
        OutVerdict = Unknown(TEXT("of the editor, an assertion reads editor.level, editor.project, editor.playing, editor.unsaved and editor.unsavedAssets"));
        return false;
    }
    Shown.Add(FString::Printf(TEXT("editor.%s is %s%s"), *Name, *Out.Text, *Which));
    return true;
}
} // namespace McpContracts
