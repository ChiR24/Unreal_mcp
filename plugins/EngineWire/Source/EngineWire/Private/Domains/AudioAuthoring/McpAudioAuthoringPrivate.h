#pragma once

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"

#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/BridgeHelpers/Reflection/McpEnumName.h"
#include "EngineWireSubsystem.h"
#include "Safety/McpSafeOperations.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Misc/PackageName.h"

#include "Sound/SoundAttenuation.h"
#include "Sound/SoundClass.h"
#include "Sound/SoundConcurrency.h"
#include "Sound/SoundCue.h"
#include "Sound/SoundMix.h"
#include "Sound/SoundNode.h"
#include "Sound/SoundNodeAttenuation.h"
#include "Sound/SoundNodeBranch.h"
#include "Sound/SoundNodeConcatenator.h"
#include "Sound/SoundNodeDelay.h"
#include "Sound/SoundNodeLooping.h"
#include "Sound/SoundNodeMixer.h"
#include "Sound/SoundNodeModulator.h"
#include "Sound/SoundNodeRandom.h"
#include "Sound/SoundNodeSwitch.h"
#include "Sound/SoundNodeWavePlayer.h"
#include "Sound/SoundWave.h"

#include "SoundCueGraph/SoundCueGraphNode.h"
#include "SoundCueGraph/SoundCueGraphNode_Root.h"

#include "Factories/SoundAttenuationFactory.h"
#include "Factories/SoundCueFactoryNew.h"
#include "Factories/SoundMixFactory.h"

#include "Sound/DialogueVoice.h"
#include "Sound/DialogueWave.h"

#include "Factories/DialogueVoiceFactory.h"
#include "Factories/DialogueWaveFactory.h"

#include "Sound/SoundEffectSource.h"

#include "Sound/SoundSubmix.h"

#if __has_include("AudioMixerTypes.h")
#include "AudioMixerTypes.h"
#endif

#include "Sound/SoundEffectPreset.h"

#if __has_include("SourceEffects/SourceEffectEQ.h")
#include "SourceEffects/SourceEffectEQ.h"
#include "SourceEffects/SourceEffectChorus.h"
#include "SourceEffects/SourceEffectSimpleDelay.h"
#include "SourceEffects/SourceEffectFilter.h"
#include "SourceEffects/SourceEffectDynamicsProcessor.h"
#include "SourceEffects/SourceEffectBitCrusher.h"
#include "SourceEffects/SourceEffectPhaser.h"
#include "SourceEffects/SourceEffectWaveShaper.h"
#include "SourceEffects/SourceEffectPanner.h"
#include "SourceEffects/SourceEffectStereoDelay.h"
#include "SourceEffects/SourceEffectFoldbackDistortion.h"
#include "SourceEffects/SourceEffectRingModulation.h"
#include "SourceEffects/SourceEffectMidSideSpreader.h"
#include "SourceEffects/SourceEffectMotionFilter.h"
#include "SourceEffects/SourceEffectEnvelopeFollower.h"
#if __has_include("SourceEffects/SourceEffectConvolutionReverb.h")
#include "SourceEffects/SourceEffectConvolutionReverb.h"
#define MCP_HAS_SOURCE_EFFECT_CONVOLUTION_REVERB 1
#else
#define MCP_HAS_SOURCE_EFFECT_CONVOLUTION_REVERB 0
#endif
#define MCP_HAS_SOURCE_EFFECT_PRESETS 1
#else
#define MCP_HAS_SOURCE_EFFECT_CONVOLUTION_REVERB 0
#define MCP_HAS_SOURCE_EFFECT_PRESETS 0
#endif

#include "Sound/ReverbEffect.h"

#include "Core/Compatibility/McpMetaSoundCompat.h"

// A document builder over a MetaSound: the one the engine already holds for it
// (a play, a register or an open MetaSound editor made it), else the call's own,
// which 5.5+ opens for edits and must FinishBuilding(). A second builder beside
// the engine's logged "prior builder is still active" and left the engine's
// cache stale, so the next register indexed past the edited arrays and crashed.
#define MCP_METASOUND_BUILDER(Name, Document) TOptional<FMetaSoundFrontendDocumentBuilder> Name##Own; \
	FMetaSoundFrontendDocumentBuilder& Name = McpAudioAuthoring::McpMetaSoundBuilder(Document, Name##Own)
#if MCP_HAS_METASOUND_FRONTEND_V2
#define MCP_METASOUND_FINISH(Name) if (Name##Own.IsSet()) { Name.FinishBuilding(); }
#else
#define MCP_METASOUND_FINISH(Name)
#endif
// A MetaSound class's interface: GetDefaultInterface() where the engine has it, else its Interface member.
#if MCP_HAS_METASOUND_DEFAULT_INTERFACE
#define MCP_METASOUND_CLASS_INTERFACE(Class) (Class).GetDefaultInterface()
#else
#define MCP_METASOUND_CLASS_INTERFACE(Class) (Class).Interface
#endif

#if MCP_HAS_METASOUND_FRONTEND && __has_include("MetasoundFrontendSearchEngine.h")
#include "MetasoundFrontendSearchEngine.h"
#define MCP_HAS_METASOUND_SEARCH_ENGINE 1
#else
#define MCP_HAS_METASOUND_SEARCH_ENGINE 0
#endif

#if __has_include("MetasoundFactory.h")
#include "MetasoundFactory.h"
#endif

#if __has_include("MetasoundEditorSubsystem.h")
#include "MetasoundEditorSubsystem.h"
#endif

namespace McpAudioAuthoring
{
#if MCP_HAS_METASOUND_FRONTEND
inline FMetaSoundFrontendDocumentBuilder& McpMetaSoundBuilder(const TScriptInterface<IMetaSoundDocumentInterface>& Document, TOptional<FMetaSoundFrontendDocumentBuilder>& Own)
{
#if MCP_HAS_METASOUND_FRONTEND_V2
	if (Metasound::Frontend::IDocumentBuilderRegistry* Builders = Metasound::Frontend::IDocumentBuilderRegistry::Get())
	{
		if (FMetaSoundFrontendDocumentBuilder* Existing = Builders->FindBuilder(Document)) { return *Existing; }
	}
	return Own.Emplace(Document, nullptr, true);
#else
	return Own.Emplace(Document);
#endif
}
#endif
FString NormalizeAudioPath(const FString& Path, bool bForLoad = true);
bool BuildAudioCreationPath(const FString& Directory, const FString& Name, FString& OutPackagePath, FString& OutError);
bool SaveAudioAsset(UObject* Asset, bool bShouldSave);
/** The T a package or object path names (normalized here); null when nothing of that class is there. */
template <typename T>
T* LoadAudioAsset(const FString& Path) { return LoadObject<T>(nullptr, *NormalizeAudioPath(Path)); }
/** The T the payload's assetPath names; null with OutError <Code>, "Could not load <Kind>: <the normalized path>". */
template <typename T>
T* LoadAudioAssetOrError(const TSharedPtr<FJsonObject>& Params, const TCHAR* Code, const TCHAR* Kind, TSharedPtr<FJsonObject>& OutError)
{
	const FString AssetPath = NormalizeAudioPath(GetJsonStringField(Params, TEXT("assetPath"), TEXT("")));
	T* Asset = LoadObject<T>(nullptr, *AssetPath);
	if (!Asset) { OutError = McpHandlerUtils::BuildErrorResponse(Code, FString::Printf(TEXT("Could not load %s: %s"), Kind, *AssetPath)); }
	return Asset;
}
#if MCP_HAS_SOURCE_EFFECT_PRESETS
// The preset class an effectType names (eq, chorus, delay ...), or null for a type this cannot make.
UClass* SourceEffectPresetClass(const FString& EffectType);
USoundEffectSourcePreset* CreateSourceEffectPresetByType(const FString& EffectType, UObject* Outer);
#endif
TSharedPtr<FJsonObject> HandleSoundCueAssetActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleSoundCueNodeActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleSoundCueDopplerAction(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleMetaSoundAssetActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleMetaSoundNodeActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleMetaSoundNodeConnect(const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
// remove_metasound_node, disconnect_metasound_nodes (MetaSound/...MetaSoundGraphEdit.cpp) and get_metasound_graph (...GraphRead.cpp).
TSharedPtr<FJsonObject> HandleMetaSoundGraphEditActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleMetaSoundGraphReadAction(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
// list_metasound_nodes (MetaSound/...MetaSoundNodeSearch.cpp), routed by HandleMetaSoundGraphReadAction.
TSharedPtr<FJsonObject> ListMetaSoundNodeClasses(const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
#if MCP_HAS_METASOUND_SEARCH_ENGINE
bool ResolveMetaSoundNodeClassName(
	const FString& Namespace,
	const FString& Name,
	const FString& Variant,
	FMetasoundFrontendClassName& OutClassName,
	TArray<FString>& OutCandidates);
/** The default input and output pins of a registered node class, "Name (Type)". */
void FindMetaSoundClassPins(const FMetasoundFrontendClassName& ClassName, TArray<FString>& OutInputs, TArray<FString>& OutOutputs);
#endif
/** The class an add_node names (nodeClassName "Namespace.Name.Variant" or a nodeType shorthand), resolved against the
 *  live registry where the engine has a search engine. Name is empty when it names none; Requested is the spelling. */
struct FMcpMetaSoundNodeClassRequest
{
	FString Namespace, Name, Variant, Requested;
	TArray<FString> Candidates;
	/** The registry class's default pins, "Name (Type)" as connect lists them; empty where the engine has no search engine. */
	TArray<FString> Inputs, Outputs;
	bool bInRegistry = true;
	bool bResolvedByName = false;
};
FMcpMetaSoundNodeClassRequest ResolveMetaSoundAddNodeClass(const TSharedPtr<FJsonObject>& Params);
TSharedPtr<FJsonObject> HandleMetaSoundInterfaceActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleMetaSoundDefaultAction(const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
#if MCP_HAS_METASOUND && MCP_HAS_METASOUND_FRONTEND
/** `defaultValue` converted to TypeName (e.g. "Float", "Int32:Array"), else the legacy floatValue, intValue, boolValue or stringValue. */
bool MetaSoundLiteralFromParams(const TSharedPtr<FJsonObject>& Params, const FString& TypeName, FMetasoundFrontendLiteral& Out, FString& OutError);
#endif
TSharedPtr<FJsonObject> HandleMetaSoundBatchAction(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleSoundClassActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleSoundMixActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleSoundMixEqActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleAttenuationActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
/** The distance model a name gives: Linear, Logarithmic, Inverse or NaturalSound, case ignored; false for any other
 *  name (the enum's LogReverse and Custom too). */
inline bool ParseAttenuationDistanceModel(const FString& Name, EAttenuationDistanceModel& Out)
{
	static const TPair<const TCHAR*, EAttenuationDistanceModel> Models[] = {
		{TEXT("Linear"), EAttenuationDistanceModel::Linear}, {TEXT("Logarithmic"), EAttenuationDistanceModel::Logarithmic},
		{TEXT("Inverse"), EAttenuationDistanceModel::Inverse}, {TEXT("NaturalSound"), EAttenuationDistanceModel::NaturalSound}};
	for (const TPair<const TCHAR*, EAttenuationDistanceModel>& Model : Models)
	{
		if (Name.Equals(Model.Key, ESearchCase::IgnoreCase))
		{
			Out = Model.Value;
			return true;
		}
	}
	return false;
}
/** innerRadius as the shape reads its extents: a Box half-size on every axis, a Capsule radius (Y) with a half height
 *  (X) of at least that, a Sphere or Cone radius (X). Writing X alone left a Box or Capsule flat. */
inline void SetAttenuationInnerRadius(FBaseAttenuationSettings& Settings, double Radius)
{
	FVector& Extents = Settings.AttenuationShapeExtents;
	if (Settings.AttenuationShape == EAttenuationShape::Box) { Extents = FVector(Radius); }
	else if (Settings.AttenuationShape == EAttenuationShape::Capsule) { Extents.Y = Radius; Extents.X = FMath::Max(Extents.X, Radius); }
	else { Extents.X = Radius; }
}
/** extent {x, y, z}: a Box shape's half-size on each axis, where innerRadius gives all three one size (a hall is no
 *  cube). Out is set when extent was sent; false with OutError for another shape or a missing or non-positive axis. */
inline bool ReadAttenuationBoxExtent(const TSharedPtr<FJsonObject>& Params, bool bBox, TOptional<FVector>& Out, FString& OutError)
{
	const TSharedPtr<FJsonObject>* Extent = nullptr;
	if (!Params->TryGetObjectField(TEXT("extent"), Extent)) { return true; }
	FVector Size;
	if (!bBox || !(*Extent)->TryGetNumberField(TEXT("x"), Size.X) || !(*Extent)->TryGetNumberField(TEXT("y"), Size.Y) ||
		!(*Extent)->TryGetNumberField(TEXT("z"), Size.Z) || Size.GetMin() <= 0.0)
	{
		OutError = bBox ? TEXT("extent takes x, y and z, each a half-size above 0 cm")
		                : TEXT("extent sizes a Box shape; innerRadius sizes a sphere, capsule or cone");
		return false;
	}
	Out = Size;
	return true;
}
/** Writes the box size ReadAttenuationBoxExtent read, after SetAttenuationInnerRadius; nothing when none was sent. */
inline void ApplyAttenuationBoxExtent(FBaseAttenuationSettings& Settings, const TOptional<FVector>& Extent)
{
	if (Extent.IsSet()) { Settings.AttenuationShapeExtents = Extent.GetValue(); }
}
/** A Box shape's half-size per axis in a reply, as extent. */
inline void AddAttenuationBoxExtent(const TSharedPtr<FJsonObject>& Response, const FBaseAttenuationSettings& Settings)
{
	if (Settings.AttenuationShape == EAttenuationShape::Box)
	{
		Response->SetObjectField(TEXT("extent"), McpHandlerUtils::VectorToJson(Settings.AttenuationShapeExtents));
	}
}
/** The innerRadius SetAttenuationInnerRadius wrote, read from the axis the shape keeps it on. */
inline double GetAttenuationInnerRadius(const FBaseAttenuationSettings& Settings)
{
	return Settings.AttenuationShape == EAttenuationShape::Capsule ? Settings.AttenuationShapeExtents.Y : Settings.AttenuationShapeExtents.X;
}
TSharedPtr<FJsonObject> HandleDialogueActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleEffectActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
TSharedPtr<FJsonObject> HandleAudioInfoActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
// measure_loudness and normalize_loudness: EBU R128 loudness of Sound Waves, and their Volume set to a target (McpAudioLoudness).
TSharedPtr<FJsonObject> HandleLoudnessActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
// set_sound_volume (McpAudioVolume.cpp): a sound's Volume set or changed by changeDb, in one undo step.
TSharedPtr<FJsonObject> SetSoundVolume(const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
// set_subtitles: a Sound Wave's subtitle cues, shown in the game while it plays (McpAudioSubtitles).
TSharedPtr<FJsonObject> HandleSubtitleActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
// set_sound_looping: Sound Waves made to loop or to play once (McpAudioLooping).
TSharedPtr<FJsonObject> HandleLoopingActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response);
}

