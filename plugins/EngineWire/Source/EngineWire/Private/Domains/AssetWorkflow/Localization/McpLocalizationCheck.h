// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// One localized string against its source (Domains/AssetWorkflow/Localization): what breaks a game in another language.
// - missing: no translation (the source shows instead),
// - untranslated: the translation is the source word for word, though the source has letters to translate,
// - arguments: the FText format arguments ({0}, {Name}, {Count}|plural(...)) or rich text tags (<Bold>...</>) differ,
//   so the game prints a raw brace or drops a value,
// - too_long: the translation is more than MaxExpansion times the source's length (in characters, over 8 of them), or
//   longer than MaxChars when that is set: it overflows the box the source was laid out in.
namespace McpLocalizationCheck
{
struct FLimits
{
    double MaxExpansion = 1.4;
    int32 MaxChars = 0; // 0: no fixed cap
};

struct FFinding
{
    FString Kind;   // missing, untranslated, arguments, too_long
    FString Detail; // what differs
};

/** The format arguments and rich text tags of Text, as written ({0}, {Name}, <Bold>), sorted. */
TArray<FString> Markers(const FString& Text);

/** One place audit_localization reads, in its order: a target, a culture of the target, or one gathered text in that
 *  culture. */
struct FSite
{
    enum class EKind : uint8 { Target, Culture, Text };
    EKind Kind = EKind::Text;
    bool bNativeCulture = true; // Target: it names its native culture
    bool bManifest = true;      // Target: its gathered manifest loads
    bool bArchive = true;       // Culture: its archive loads
    int32 LocRes = 2;           // Culture: 0 no .locres, 1 older than the archive, 2 current
    FString Path;               // Target: its manifest; Culture: its archive
    FString Source;             // Text: the native text
    FString Made;               // Text: the translation made for it; empty: none
    FString MadeFrom;           // Text: the source that translation was made from
    FString Shown;              // Text: what the compiled game shows
    bool bOptional = false;     // Text: its context is optional, so no translation is no finding
};

/** Each site's findings, judged by rule set localization (engine E5, Resources/Rules/localization.dl); none, with
 *  OutError, when it does not load. */
TArray<TArray<FFinding>> Judge(const TArray<FSite>& Sites, const FLimits& Limits, FString* OutError = nullptr);

/** One translation judged against its source, as Judge judges a text the game shows as translated. */
TArray<FFinding> Check(const FString& Source, const FString& Translation, const FLimits& Limits);

/** manage_asset audit_localization (McpLocalizationAudit.cpp): every game localization target's gathered texts in each
 *  foreign culture, as the game would show them (the engine's runtime text: a translation of an older source is dropped),
 *  judged by Check, plus stale (translated against a source since changed), and per culture no_archive, not_compiled
 *  and locres_stale. Parameters: target, cultures, maxExpansion, maxChars, maxRows. */
bool HandleAudit(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpLocalizationCheck
