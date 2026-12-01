// Copyright (c) 2025 EngineWire Contributors
//
// The project's budget manifest on disk and the engine figures a missing budget falls back to (McpBudgetManifest.h).

#include "Foundation/Budget/McpBudgetManifest.h"

#include "Engine/Engine.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

namespace McpBudgetManifest
{
FString ProjectManifestPath()
{
    return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("enginewire.manifest.json")));
}

FLoaded LoadProjectManifest()
{
    FLoaded Loaded;
    Loaded.Path = ProjectManifestPath();
    Loaded.bExists = IFileManager::Get().FileExists(*Loaded.Path);
    if (!Loaded.bExists)
    {
        return Loaded;
    }
    FString Text;
    if (!FFileHelper::LoadFileToString(Text, *Loaded.Path))
    {
        Loaded.bValid = false;
        Loaded.Errors.Add(TEXT("the file could not be read"));
        return Loaded;
    }
    Loaded.bValid = Parse(Text, Loaded.Manifest, Loaded.Errors);
    return Loaded;
}

TMap<FString, FValue> EngineDefaults()
{
    TMap<FString, FValue> Defaults;
    // The frame time: the project's fixed frame rate when it sets one, else the 60 frames a second the engine paces to.
    if (GEngine && GEngine->bUseFixedFrameRate && GEngine->FixedFrameRate > 0.f)
    {
        Defaults.Add(TEXT("frameTimeMs"), FValue{1000.0 / GEngine->FixedFrameRate, TEXT("default"),
                                           FString::Printf(TEXT("the project's fixed frame rate, %g frames a second"), GEngine->FixedFrameRate)});
    }
    else
    {
        Defaults.Add(TEXT("frameTimeMs"), FValue{1000.0 / 60.0, TEXT("default"), TEXT("60 frames a second")});
    }
    // Texture memory: the texture streaming pool, the engine's own budget for texture memory (0 means unlimited).
    if (const IConsoleVariable* Pool = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Streaming.PoolSize")))
    {
        if (Pool->GetInt() > 0)
        {
            Defaults.Add(TEXT("textureMemoryMB"), FValue{double(Pool->GetInt()), TEXT("default"), TEXT("r.Streaming.PoolSize")});
        }
    }
    // Texel density: no target, so each slot is judged against the median of those judged, four times either way.
    Defaults.Add(TEXT("texelTolerance"), FValue{4.0, TEXT("default"), TEXT("four times the reference either way")});
    return Defaults;
}

bool WriteProjectManifest(const FManifest& Manifest, FString& OutError)
{
    const FString Path = ProjectManifestPath();
    // A manifest that sets nothing says what no manifest says: the file goes, rather than an empty one lingering.
    if (Manifest.Budgets.Num() == 0 && Manifest.Platforms.Num() == 0 && Manifest.DefaultPlatform.IsEmpty())
    {
        if (IFileManager::Get().FileExists(*Path) && !IFileManager::Get().Delete(*Path, false, true, true))
        {
            OutError = FString::Printf(TEXT("Could not remove %s, which would now set nothing (is it read-only?)."), *Path);
            return false;
        }
        return true;
    }
    // Written whole beside the file, then moved over it: a manifest is never left half written.
    const FString Temp = Path + TEXT(".") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".tmp");
    if (!FFileHelper::SaveStringToFile(Serialize(Manifest), *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
    {
        OutError = FString::Printf(TEXT("Could not write %s."), *Temp);
        return false;
    }
    if (!IFileManager::Get().Move(*Path, *Temp, true, true))
    {
        IFileManager::Get().Delete(*Temp, false, true, true);
        OutError = FString::Printf(TEXT("Could not replace %s (is it read-only or checked in without a checkout?)."), *Path);
        return false;
    }
    return true;
}

bool ResolveForRequest(const TSharedPtr<FJsonObject>& Payload, FResolved& Out, FString& OutCode, FString& OutMessage)
{
    const FLoaded Loaded = LoadProjectManifest();
    if (!Loaded.bValid)
    {
        OutCode = TEXT("BUDGET_MANIFEST_INVALID");
        OutMessage = FString::Printf(TEXT("%s does not read as a budget manifest, so nothing is judged against it: %s. Fix the file, or "
                                          "rewrite it with system_control set_budgets replace true."),
                                     *Loaded.Path, *FString::Join(Loaded.Errors, TEXT("; ")));
        return false;
    }
    FString Platform;
    if (Payload.IsValid())
    {
        Payload->TryGetStringField(TEXT("platform"), Platform);
    }
    if (!Resolve(Loaded.Manifest, Platform.TrimStartAndEnd(), EngineDefaults(), Out, OutMessage))
    {
        OutCode = TEXT("PLATFORM_NOT_IN_MANIFEST");
        return false;
    }
    return true;
}
} // namespace McpBudgetManifest
