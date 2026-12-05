// Copyright (c) 2025 EngineWire Contributors
//
// Looks (McpLook.h) as visual regression checks: the looks kept for a level are its visual regression suite. The audits
// that judge how a level renders (inspect audit_rendering, audit_materials) judge each of them again as part of their
// checks, so a setting, material or light change that alters what a player sees is a finding with where it shows.

#include "Domains/Inspect/Look/McpLook.h"
#include "Domains/Inspect/Look/McpLookReply.h"

#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/Paths.h"

namespace McpLook
{
namespace
{
FString LevelOf(UWorld* World)
{
    return World && World->GetOutermost() ? UWorld::RemovePIEPrefix(World->GetOutermost()->GetName()) : FString();
}

FKeptVerdict JudgeOne(UWorld* World, const FString& Name, const FView& Kept, const TArray<FLinearColor>& Reference, double Threshold,
                      double RegionShare)
{
    FKeptVerdict Out;
    Out.Name = Name;
    Out.Verdict = TEXT("unknown");
    if (!FApp::CanEverRender())
    {
        Out.Actual = TEXT("this editor does not render (-nullrhi), so no frame can be compared");
        return Out;
    }
    // As diff_look draws it by default: the look's camera as it stands now, else the pose it was kept at.
    FView View = Kept;
    FString Code, Error;
    FView FromCamera;
    if (!Kept.Camera.IsEmpty() && CameraView(World, Kept.Camera, Kept.Size.X, double(Kept.Size.X) / FMath::Max(1, Kept.Size.Y), FromCamera, Code, Error))
    {
        View = FromCamera;
    }
    View.Size = Kept.Size;
    View.Source = Kept.Source;
    bool bUnknown = true;
    const bool bSame = JudgeFrame(World, View, Reference, Name, Threshold, Out.Actual, bUnknown, Out.Mean, RegionShare);
    Out.Verdict = bUnknown ? TEXT("unknown") : (bSame ? TEXT("same") : TEXT("changed"));
    return Out;
}
} // namespace

TArray<FKeptVerdict> JudgeKeptLooks(UWorld* World, double Threshold, const TArray<FString>& Names, double RegionShare)
{
    Threshold = Threshold > 0.0 ? Threshold : DefaultThreshold;
    TArray<FKeptVerdict> Out;
    const FString Level = LevelOf(World);
    TArray<FString> Files;
    IFileManager::Get().FindFiles(Files, *(BaselineFolder() / TEXT("*.json")), true, false);
    Files.Sort();
    TSet<FString> Unseen(Names);
    for (const FString& File : Files)
    {
        const FString Name = FPaths::GetBaseFilename(File);
        const bool bNamed = Names.Contains(Name);
        if (Names.Num() > 0 && !bNamed)
        {
            continue;
        }
        FView Kept;
        TArray<FLinearColor> Reference;
        TSharedPtr<FJsonObject> Meta;
        FString Code, Error;
        const bool bLoaded = ValidName(Name, Error) && Load(Name, Kept, Reference, Meta, Code, Error);
        // Load reads the record before the image, so the level a look was kept for is known even when its image is gone
        // or corrupt. A look asked for by name, or one this level keeps, that cannot be judged is unknown with why, not
        // left out; a file of another kind in the folder is neither.
        const FString KeptFor = Meta.IsValid() ? GetJsonStringField(Meta, TEXT("level")) : FString();
        if (Meta.IsValid() && KeptFor != Level)
        {
            if (bNamed)
            {
                Unseen.Remove(Name);
                Out.Add({Name, TEXT("unknown"), FString::Printf(TEXT("the look '%s' was kept for level %s, not this one (%s): open that level "
                                                                     "to judge it"), *Name, KeptFor.IsEmpty() ? TEXT("(none named)") : *KeptFor, *Level)});
            }
            continue; // kept for another level
        }
        if (!bLoaded)
        {
            if (bNamed || Meta.IsValid())
            {
                Unseen.Remove(Name);
                Out.Add({Name, TEXT("unknown"), FString::Printf(TEXT("the look cannot be read: %s"), *Error)});
            }
            continue;
        }
        Unseen.Remove(Name);
        Out.Add(JudgeOne(World, Name, Kept, Reference, Threshold, RegionShare));
    }
    for (const FString& Name : Unseen)
    {
        Out.Add({Name, TEXT("unknown"), FString::Printf(TEXT("no look named '%s' is kept for this level (inspect capture_look keeps one)"), *Name)});
    }
    return Out;
}

TSharedPtr<FJsonObject> KeptLooksBlock(UWorld* World, const TSharedPtr<FJsonObject>& Payload, TArray<FKeptVerdict>& OutChanged)
{
    const double Asked = GetJsonNumberField(Payload, TEXT("lookThreshold"), 0.0);
    const double Threshold = Asked > 0.0 ? Asked : DefaultThreshold;
    const TArray<FKeptVerdict> Verdicts = JudgeKeptLooks(World, Threshold, McpHandlerUtils::GetStringArrayField(Payload, TEXT("lookNames")),
                                                              ReadRegionShare(Payload, TEXT("lookRegionShare")));
    TArray<TSharedPtr<FJsonValue>> Rows;
    int32 Unknown = 0;
    for (const FKeptVerdict& Verdict : Verdicts)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("name"), Verdict.Name);
        Row->SetStringField(TEXT("verdict"), Verdict.Verdict);
        if (Verdict.Mean >= 0.0)
        {
            Row->SetNumberField(TEXT("mean"), Verdict.Mean);
        }
        Row->SetStringField(TEXT("actual"), Verdict.Actual);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
        Unknown += Verdict.Verdict == TEXT("unknown") ? 1 : 0;
        if (Verdict.Verdict == TEXT("changed"))
        {
            OutChanged.Add(Verdict);
        }
    }
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetNumberField(TEXT("judged"), Verdicts.Num() - Unknown);
    Out->SetNumberField(TEXT("changed"), OutChanged.Num());
    Out->SetNumberField(TEXT("unknown"), Unknown);
    Out->SetNumberField(TEXT("threshold"), Threshold);
    Out->SetArrayField(TEXT("looks"), Rows);
    return Out;
}
} // namespace McpLook
