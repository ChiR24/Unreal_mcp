// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Music/McpMusicGraphParts.h"

#if MCP_HAS_GRAPH_IR_METASOUND
#include "Domains/Audio/McpMetaSoundWriter.h"
#include "Editor.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/MetasoundFrontendSourceInterface.h"
#include "Interfaces/MetasoundOutputFormatInterfaces.h"
#include "MetasoundGenerator.h"
#include "Sound/SoundGenerator.h"
#include "Sound/SoundWave.h"

namespace McpMusicGraph
{
// The source made a looping stereo one: the output format becomes stereo and the one-shot interface (On Finished)
// goes.
bool MakeLoopingStereo(FMetaSoundFrontendDocumentBuilder& Builder, TScriptInterface<IMetaSoundDocumentInterface>& Document, UMetaSoundSource& Sound, FString& OutError)
{
    const Metasound::Engine::FOutputAudioFormatInfoMap& Formats = Metasound::Engine::GetOutputAudioFormatInfo();
    const Metasound::Engine::FOutputAudioFormatInfo* Stereo = Formats.Find(EMetaSoundOutputAudioFormat::Stereo);
    const FMetasoundFrontendDocument& Doc = Document->GetConstDocument();
    TArray<FMetasoundFrontendVersion> Remove, Add;
    for (const auto& Pair : Formats)
    {
        if (Pair.Key != EMetaSoundOutputAudioFormat::Stereo && Doc.Interfaces.Contains(Pair.Value.InterfaceVersion))
        {
            Remove.Add(Pair.Value.InterfaceVersion);
        }
    }
    if (Doc.Interfaces.Contains(Metasound::Frontend::SourceOneShotInterface::GetVersion()))
    {
        Remove.Add(Metasound::Frontend::SourceOneShotInterface::GetVersion());
    }
    if (Stereo && !Doc.Interfaces.Contains(Stereo->InterfaceVersion))
    {
        Add.Add(Stereo->InterfaceVersion);
    }
    if (Remove.Num() || Add.Num())
    {
        Metasound::Frontend::FModifyInterfaceOptions Options(Remove, Add);
        if (!Builder.ModifyInterfaces(MoveTemp(Options)))
        {
            OutError = TEXT("The MetaSound's interfaces could not be made a looping stereo source.");
            return false;
        }
    }
    Sound.OutputFormat = EMetaSoundOutputAudioFormat::Stereo;
    return true;
}

// A stem's looping stereo Wave Player, started by On Play on its first downbeat and looping its whole bars. Times
// sit half a frame in, so the reader's truncation lands on the frame meant.
FGuid AddStemPlayer(FMcpMetaSoundWriter& W, const McpMusicScore::FStem& Stem, double SR, const FVector2D& At, const FGuid& PlayId, FName PlayPin)
{
    const float StartS = float((Stem.StartFrame + 0.5) / SR);
    const FGuid Wave = W.Add(TEXT("UE"), TEXT("Wave Player"), TEXT("Stereo"), At);
    const bool bOk = Wave.IsValid() && W.Default(Wave, TEXT("Wave Asset"), static_cast<UObject*>(Stem.Wave)) && W.Default(Wave, TEXT("Start Time"), StartS) &&
                     W.Default(Wave, TEXT("Loop"), true) && W.Default(Wave, TEXT("Loop Start"), StartS) && W.Default(Wave, TEXT("Loop Duration"), float(Stem.LoopFrames / SR)) &&
                     W.Default(Wave, TEXT("Maintain Audio Sync"), true) && W.Connect(PlayId, PlayPin, Wave, TEXT("Play"));
    return bOk ? Wave : FGuid();
}

void Register(UMetaSoundSource& Sound)
{
    Sound.ConformObjectToDocument();
#if __has_include("MetasoundEditorSubsystem.h")
    if (UMetaSoundEditorSubsystem* Editor = GEditor ? GEditor->GetEditorSubsystem<UMetaSoundEditorSubsystem>() : nullptr)
    {
        Editor->RegisterGraphWithFrontend(Sound);
    }
#endif
}
} // namespace McpMusicGraph
#endif
