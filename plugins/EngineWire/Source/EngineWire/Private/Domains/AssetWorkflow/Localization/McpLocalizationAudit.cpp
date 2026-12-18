// Copyright (c) 2025 EngineWire Contributors
//
// manage_asset audit_localization (McpLocalizationCheck.h): each game localization target (Project Settings, Localization
// Dashboard) read the way the engine compiles it. FLocTextHelper loads the gathered manifest and each culture's archive;
// for every text and foreign culture, GetRuntimeText gives what the compiled .locres holds, which drops a translation
// made against a source that has changed since (stale) and so shows the source instead. A culture without an archive
// was never gathered for; one without a .locres, or with one older than its archive, shows no or old translations until
// the target is compiled again. Every target, culture and text read is a site, and rule set localization (Judge)
// judges them all at once.

#include "Domains/AssetWorkflow/Localization/McpLocalizationCheck.h"

#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "HAL/FileManager.h"
#include "LocTextHelper.h"
#include "LocalizationConfigurationScript.h"
#include "LocalizationSettings.h"
#include "LocalizationTargetTypes.h"
#include "Misc/Paths.h"

namespace McpLocalizationCheck
{
namespace
{
// A culture's counts, filled once its sites are judged.
struct FTally
{
    TSharedPtr<FJsonObject> Counts = MakeShared<FJsonObject>();
    TMap<FString, int32> Kinds;
    int32 Texts = INDEX_NONE; // INDEX_NONE: its archive did not load, so no texts were read
};

struct FAudit
{
    FLimits Limits;
    TArray<FString> Cultures; // empty: every foreign culture
    int32 MaxRows = 50;
    TArray<TSharedPtr<FJsonValue>> Rows;
    int32 Findings = 0;

    // The sites in the order they are read, and for each its target, culture, text key and culture's tally.
    struct FWhere
    {
        FString Target, Culture, Namespace, Key;
        int32 Tally = INDEX_NONE;
    };
    TArray<FSite> Sites;
    TArray<FWhere> Where;
    TArray<FTally> Tallies;

    void Add(const FWhere& At, const FSite& Site, const FFinding& Finding)
    {
        ++Findings;
        // mcp-cap: reported (findingCount and truncated: Findings counts every finding)
        if (Rows.Num() >= MaxRows)
        {
            return;
        }
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("target"), At.Target);
        Row->SetStringField(TEXT("culture"), At.Culture);
        Row->SetStringField(TEXT("kind"), Finding.Kind);
        Row->SetStringField(TEXT("detail"), Finding.Detail);
        if (!At.Key.IsEmpty())
        {
            Row->SetStringField(TEXT("namespace"), At.Namespace);
            Row->SetStringField(TEXT("key"), At.Key);
            Row->SetStringField(TEXT("source"), Site.Source.Left(200));
            Row->SetStringField(TEXT("translation"), Site.Shown.Left(200));
        }
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }

    void Read(FSite&& Site, FWhere&& At)
    {
        Sites.Add(MoveTemp(Site));
        Where.Add(MoveTemp(At));
    }

    TSharedPtr<FJsonObject> Target(const ULocalizationTarget& Target)
    {
        const FLocalizationTargetSettings& Settings = Target.Settings;
        TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
        Out->SetStringField(TEXT("target"), Settings.Name);
        FSite Site;
        Site.Kind = FSite::EKind::Target;
        if (!Settings.SupportedCulturesStatistics.IsValidIndex(Settings.NativeCultureIndex))
        {
            Site.bNativeCulture = false;
            Read(MoveTemp(Site), {Settings.Name});
            return Out;
        }
        const FString Native = Settings.SupportedCulturesStatistics[Settings.NativeCultureIndex].CultureName;
        TArray<FString> Foreign;
        for (const FCultureStatistics& Culture : Settings.SupportedCulturesStatistics)
        {
            if (Culture.CultureName != Native && (Cultures.Num() == 0 || Cultures.Contains(Culture.CultureName)))
            {
                Foreign.Add(Culture.CultureName);
            }
        }
        Out->SetStringField(TEXT("nativeCulture"), Native);
        FLocTextHelper Helper(LocalizationConfigurationScript::GetDataDirectory(&Target), LocalizationConfigurationScript::GetManifestFileName(&Target),
                              LocalizationConfigurationScript::GetArchiveFileName(&Target), Native, Foreign, nullptr);
        FText Error;
        Site.bManifest = Helper.LoadManifest(ELocTextHelperLoadFlags::Load, &Error);
        Site.Path = LocalizationConfigurationScript::GetManifestPath(&Target);
        Read(MoveTemp(Site), {Settings.Name});
        if (!Sites.Last().bManifest)
        {
            return Out;
        }
        const bool bNative = Helper.LoadArchive(Native, ELocTextHelperLoadFlags::Load, &Error);
        TSharedPtr<FJsonObject> PerCulture = MakeShared<FJsonObject>();
        for (const FString& Culture : Foreign)
        {
            const int32 Tally = Tallies.AddDefaulted();
            PerCulture->SetObjectField(Culture, Tallies[Tally].Counts);
            FSite Of;
            Of.Kind = FSite::EKind::Culture;
            Of.Path = LocalizationConfigurationScript::GetArchivePath(&Target, Culture);
            Of.bArchive = Helper.LoadArchive(Culture, ELocTextHelperLoadFlags::Load, &Error);
            const FDateTime LocRes = IFileManager::Get().GetTimeStamp(*LocalizationConfigurationScript::GetLocResPath(&Target, Culture));
            Of.LocRes = LocRes == FDateTime::MinValue() ? 0 : LocRes < IFileManager::Get().GetTimeStamp(*Of.Path) ? 1 : 2;
            const bool bArchive = Of.bArchive;
            Read(MoveTemp(Of), {Settings.Name, Culture, FString(), FString(), Tally});
            if (!bArchive)
            {
                continue;
            }
            Tallies[Tally].Texts = 0;
            Helper.EnumerateSourceTexts([&](TSharedRef<FManifestEntry> Entry)
            {
                for (const FManifestContext& Context : Entry->Contexts)
                {
                    ++Tallies[Tally].Texts;
                    const TSharedPtr<FArchiveEntry> NativeEntry = bNative ? Helper.FindTranslation(Native, Entry->Namespace, Context.Key, Context.KeyMetadataObj) : nullptr;
                    const TSharedPtr<FArchiveEntry> Made = Helper.FindTranslation(Culture, Entry->Namespace, Context.Key, Context.KeyMetadataObj);
                    FLocItem Shown;
                    Helper.GetRuntimeText(Culture, Entry->Namespace, Context.Key, Context.KeyMetadataObj, ELocTextExportSourceMethod::NativeText, Entry->Source, Shown, false);
                    FSite Text;
                    Text.Source = NativeEntry && !NativeEntry->Translation.Text.IsEmpty() ? NativeEntry->Translation.Text : Entry->Source.Text;
                    Text.Made = Made ? Made->Translation.Text : FString();
                    Text.MadeFrom = Made ? Made->Source.Text : FString();
                    Text.Shown = Shown.Text;
                    Text.bOptional = Context.bIsOptional;
                    Read(MoveTemp(Text), {Settings.Name, Culture, Entry->Namespace.GetString(), Context.Key.GetString(), Tally});
                }
                return true;
            }, true);
        }
        Out->SetObjectField(TEXT("cultures"), PerCulture);
        return Out;
    }

    // Judges every site read, then lists the findings in reading order and counts them per culture.
    bool Finish(FString& OutError)
    {
        const TArray<TArray<FFinding>> Judged = Judge(Sites, Limits, &OutError);
        if (!OutError.IsEmpty())
        {
            return false;
        }
        for (int32 O = 0; O < Sites.Num(); ++O)
        {
            for (const FFinding& Finding : Judged[O])
            {
                Add(Where[O], Sites[O], Finding);
                if (Where[O].Tally != INDEX_NONE)
                {
                    ++Tallies[Where[O].Tally].Kinds.FindOrAdd(Finding.Kind);
                }
            }
        }
        for (FTally& Tally : Tallies)
        {
            for (const TPair<FString, int32>& Kind : Tally.Kinds)
            {
                Tally.Counts->SetNumberField(Kind.Key, Kind.Value);
            }
            if (Tally.Texts != INDEX_NONE)
            {
                Tally.Counts->SetNumberField(TEXT("texts"), Tally.Texts);
            }
        }
        return true;
    }
};
} // namespace

bool HandleAudit(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    FAudit Audit;
    double MaxRows = 50.0, MaxChars = 0.0;
    Payload->TryGetNumberField(TEXT("maxExpansion"), Audit.Limits.MaxExpansion);
    Payload->TryGetNumberField(TEXT("maxChars"), MaxChars);
    Payload->TryGetNumberField(TEXT("maxRows"), MaxRows);
    Payload->TryGetStringArrayField(TEXT("cultures"), Audit.Cultures);
    Audit.Limits.MaxChars = FMath::Max(int32(MaxChars), 0);
    Audit.MaxRows = FMath::Clamp(int32(MaxRows), 0, 1000);
    if (Audit.Limits.MaxExpansion <= 1.0)
    {
        Bridge->SendAutomationError(Socket, RequestId, TEXT("maxExpansion is how many times longer than its source a translation may be: above 1."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    FString Only;
    Payload->TryGetStringField(TEXT("target"), Only);
    const ULocalizationTargetSet* Set = ULocalizationSettings::GetGameTargetSet();
    TArray<TSharedPtr<FJsonValue>> Targets;
    TArray<FString> Names;
    for (const ULocalizationTarget* Target : Set ? Set->TargetObjects : TArray<TObjectPtr<ULocalizationTarget>>())
    {
        if (Target)
        {
            Names.Add(Target->Settings.Name);
            if (Only.IsEmpty() || Target->Settings.Name == Only)
            {
                Targets.Add(MakeShared<FJsonValueObject>(Audit.Target(*Target)));
            }
        }
    }
    if (!Only.IsEmpty() && Targets.Num() == 0)
    {
        Bridge->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No game localization target '%s'; the project has: %s."), *Only,
                                                                       Names.Num() > 0 ? *FString::Join(Names, TEXT(", ")) : TEXT("none")), TEXT("TARGET_NOT_FOUND"));
        return true;
    }
    FString Error;
    if (!Audit.Finish(Error))
    {
        Bridge->SendAutomationError(Socket, RequestId, Error, TEXT("INTERNAL_ERROR"));
        return true;
    }
    TSharedPtr<FJsonObject> Out = McpHandlerUtils::CreateResultObject();
    Out->SetArrayField(TEXT("targets"), Targets);
    Out->SetArrayField(TEXT("findings"), Audit.Rows);
    Out->SetNumberField(TEXT("findingCount"), Audit.Findings);
    Out->SetBoolField(TEXT("truncated"), Audit.Findings > Audit.Rows.Num());
    Bridge->SendAutomationResponse(Socket, RequestId, true, Targets.Num() == 0
        ? FString(TEXT("The project has no game localization target (Localization Dashboard)."))
        : FString::Printf(TEXT("%d finding(s) across %d localization target(s)."), Audit.Findings, Targets.Num()), Out);
    return true;
}
} // namespace McpLocalizationCheck
