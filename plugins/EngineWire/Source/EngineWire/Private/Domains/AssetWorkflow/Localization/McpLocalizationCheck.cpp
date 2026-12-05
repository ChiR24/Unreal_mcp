// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/Localization/McpLocalizationCheck.h"

#include "Algo/AnyOf.h"
#include "Foundation/Datalog/McpRuleSets.h"

namespace McpLocalizationCheck
{
TArray<FString> Markers(const FString& Text)
{
    TArray<FString> Out;
    for (int32 At = 0; At < Text.Len(); ++At)
    {
        const TCHAR C = Text[At];
        if (C == TEXT('`') && At + 1 < Text.Len())
        {
            ++At; // an escaped character (`{) is text
            continue;
        }
        if (C == TEXT('{'))
        {
            const int32 Close = Text.Find(TEXT("}"), ESearchCase::CaseSensitive, ESearchDir::FromStart, At);
            if (Close != INDEX_NONE)
            {
                Out.Add(Text.Mid(At, Close - At + 1)); // the argument's name (a plural form follows the brace, as text)
                At = Close;
            }
        }
        else if (C == TEXT('<'))
        {
            const int32 Close = Text.Find(TEXT(">"), ESearchCase::CaseSensitive, ESearchDir::FromStart, At);
            if (Close != INDEX_NONE)
            {
                FString Tag = Text.Mid(At, Close - At + 1);
                int32 Space = INDEX_NONE;
                if (Tag.FindChar(TEXT(' '), Space))
                {
                    Tag = Tag.Left(Space) + TEXT(">"); // attributes may be translated (<link id="...">)
                }
                Out.Add(Tag);
                At = Close;
            }
        }
    }
    Out.Sort();
    return Out;
}

namespace
{
McpDatalog::FFactSet FactsOf(const TArray<FSite>& Sites, const FLimits& Limits, TArray<TArray<FString>>& OutMarkers)
{
    using McpDatalog::FValue;
    McpDatalog::FFactSet Facts;
    const auto N = [](int64 V) { return FValue::Number(V); };
    const auto S = [](const FString& V) { return FValue::Symbol(V); };
    OutMarkers.SetNum(Sites.Num() * 2);
    for (int32 O = 0; O < Sites.Num(); ++O)
    {
        const FSite& Site = Sites[O];
        if (Site.Kind == FSite::EKind::Target)
        {
            Facts.Add(TEXT("target"), {N(O), N(Site.bNativeCulture), N(Site.bManifest)});
            continue;
        }
        if (Site.Kind == FSite::EKind::Culture)
        {
            Facts.Add(TEXT("culture"), {N(O), N(Site.bArchive), N(Site.LocRes)});
            continue;
        }
        Facts.Add(TEXT("text"), {N(O), S(Site.Source), S(Site.Made), S(Site.Shown), N(Site.bOptional)});
        if (Algo::AnyOf(Site.Source, [](TCHAR C) { return FChar::IsAlpha(C); }))
        {
            Facts.Add(TEXT("letters"), {N(O)});
        }
        for (int32 Side = 0; Side < 2; ++Side)
        {
            TArray<FString>& Found = OutMarkers[O * 2 + Side];
            Found = Markers(Side == 0 ? Site.Source : Site.Shown);
            for (int32 K = 0; K < Found.Num(); ++K)
            {
                Facts.Add(TEXT("marker"), {N(O), N(Side), N(K), S(Found[K])});
            }
        }
    }
    Facts.Add(TEXT("setting"), {S(TEXT("max_expansion")), FValue::Float(Limits.MaxExpansion)});
    Facts.Add(TEXT("setting"), {S(TEXT("max_chars")), FValue::Float(Limits.MaxChars)});
    return Facts;
}

// The markers of All (in its order) that the rules count as unmatched: of each key's occurrences, the last Unmatched.
FString Unmatched(const TArray<FString>& All, const TMap<FString, int32>& Counts)
{
    TMap<FString, int32> Seen, Total;
    for (const FString& Marker : All)
    {
        ++Total.FindOrAdd(Marker.ToLower());
    }
    TArray<FString> Out;
    for (const FString& Marker : All)
    {
        const FString Key = Marker.ToLower();
        const int32 At = Seen.FindOrAdd(Key)++;
        if (At >= Total[Key] - Counts.FindRef(Key))
        {
            Out.Add(Marker);
        }
    }
    return FString::Join(Out, TEXT(" "));
}

FString Detail(const FSite& Site, const FString& Kind, int32 Rank, const TArray<FString>& Want, const TArray<FString>& Have,
               const TMap<FString, int32>& Lost, const TMap<FString, int32>& Extra, const FLimits& Limits)
{
    if (Kind == TEXT("no_native_culture")) return TEXT("the target names no native culture, so nothing is translated from it");
    if (Kind == TEXT("not_gathered")) return FString::Printf(TEXT("no manifest at %s: gather the target's text first"), *Site.Path);
    if (Kind == TEXT("no_archive")) return FString::Printf(TEXT("no archive at %s: gather the target with this culture"), *Site.Path);
    if (Kind == TEXT("not_compiled")) return TEXT("no .locres: the game shows none of this culture's translations until the target is compiled");
    if (Kind == TEXT("locres_stale")) return TEXT("the .locres is older than the archive: the game shows the old translations until the target is compiled");
    if (Kind == TEXT("missing")) return TEXT("no translation");
    if (Kind == TEXT("stale")) return FString::Printf(TEXT("translated from \"%s\", which has changed since: the game shows the source"), *Site.MadeFrom.Left(120));
    if (Kind == TEXT("untranslated")) return TEXT("the same as the source");
    if (Kind == TEXT("arguments"))
    {
        FString Out;
        if (Lost.Num() > 0)
        {
            Out += FString::Printf(TEXT("missing %s"), *Unmatched(Want, Lost));
        }
        if (Extra.Num() > 0)
        {
            Out += FString::Printf(TEXT("%sunknown %s"), Out.IsEmpty() ? TEXT("") : TEXT("; "), *Unmatched(Have, Extra));
        }
        return Out;
    }
    const int32 SourceLen = Site.Source.Len(), Len = Site.Shown.Len();
    return Rank == 2 ? FString::Printf(TEXT("%d characters, over the cap of %d"), Len, Limits.MaxChars)
                     : FString::Printf(TEXT("%d characters, %.2fx the source's %d"), Len, double(Len) / SourceLen, SourceLen);
}
} // namespace

TArray<TArray<FFinding>> Judge(const TArray<FSite>& Sites, const FLimits& Limits, FString* OutError)
{
    using McpDatalog::FValue;
    TArray<TArray<FFinding>> Out;
    Out.SetNum(Sites.Num());
    TArray<TArray<FString>> Found;
    McpDatalog::FEngine Rules;
    FString Error;
    if (!McpRuleSets::Run(TEXT("localization"), FactsOf(Sites, Limits, Found), Rules, Error))
    {
        if (OutError)
        {
            *OutError = Error;
        }
        return Out;
    }
    TMap<int32, TMap<FString, int32>> Lost, Extra;
    for (const TArray<FValue>& Row : Rules.Rows(TEXT("lost")))
    {
        Lost.FindOrAdd(int32(Row[0].Int)).Add(Row[1].Text, int32(Row[2].Int));
    }
    for (const TArray<FValue>& Row : Rules.Rows(TEXT("extra")))
    {
        Extra.FindOrAdd(int32(Row[0].Int)).Add(Row[1].Text, int32(Row[2].Int));
    }
    const TMap<FString, int32> None;
    for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("finding")))
    {
        const int32 O = int32(Row[0].Int);
        const TMap<FString, int32>* L = Lost.Find(O);
        const TMap<FString, int32>* X = Extra.Find(O);
        Out[O].Add({Row[2].Text, Detail(Sites[O], Row[2].Text, int32(Row[1].Int), Found[O * 2], Found[O * 2 + 1], L ? *L : None, X ? *X : None, Limits)});
    }
    return Out;
}

TArray<FFinding> Check(const FString& Source, const FString& Translation, const FLimits& Limits)
{
    FSite Site;
    Site.Source = Source;
    Site.Made = Site.Shown = Translation;
    return Judge({Site}, Limits)[0];
}
} // namespace McpLocalizationCheck
