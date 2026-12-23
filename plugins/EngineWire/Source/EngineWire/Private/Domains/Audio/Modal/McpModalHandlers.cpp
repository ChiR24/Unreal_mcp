// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_EIGEN_HEADERS

// compile_impact_sound and audit_impact_sound: what a static mesh made of a material sounds like when struck, from the
// vibration modes of the mesh itself (McpModalFem on McpModalVoxels), written as a MetaSound bank of the engine's own
// band passes (McpModalGraph) and judged from the MetaSound played offline through the engine's generator, from the core
// ticker (McpModalCompile).

#include "Domains/Audio/McpAudioPrivate.h"
#include "Domains/Audio/Modal/McpAudioGuards.h"
#include "Domains/Audio/Modal/McpModalSteps.h"
#include "Domains/Audio/Modal/McpModalFem.h"
#include "Domains/Audio/Modal/McpModalGraph.h"
#include "Domains/Audio/Modal/McpModalMeasure.h"
#include "Domains/Audio/Modal/McpModalSynth.h"
#include "Domains/Audio/Modal/McpModalVoxels.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

namespace McpAudioHandlers
{
namespace
{
using namespace McpModalSteps;

// A call whose modes a worker solves, up to half a minute on a mesh of many voxels: the editor goes on meanwhile.
struct FSolving
{
    TWeakObjectPtr<UEngineWireSubsystem> Self;
    FString RequestId, Action;
    TSharedPtr<FMcpBridgeWebSocket> Socket;
    bool bCompile = false;
    FInputs In;
    FDerived Derived;
    bool bDerived = false;
    FString Error;
};

// The modes are in: the sound written or found, and played.
void Solved(UEngineWireSubsystem* Self, FSolving& Call)
{
    const FString& RequestId = Call.RequestId;
    const TSharedPtr<FMcpBridgeWebSocket>& Socket = Call.Socket;
    const FInputs& In = Call.In;
    FString Error = Call.Error;
    if (!Call.bDerived)
    {
        Self->SendAutomationError(Socket, RequestId, Error, TEXT("SOLVE_FAILED"));
        return;
    }
#if MCP_HAS_MODAL_GRAPH
    // Played from the core ticker and answered once it has played (McpModalCompile.cpp): the game thread is not held.
    if (Call.bCompile)
    {
        Compile(Self, RequestId, Socket, Call.Action, In, MoveTemp(Call.Derived));
        return;
    }
    const FString Name = FPackageName::GetShortName(In.AssetPath);
    UMetaSoundSource* Sound = LoadObject<UMetaSoundSource>(nullptr, *(In.AssetPath + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
    if (!Sound)
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No MetaSound source at %s."), *In.AssetPath), TEXT("ASSET_NOT_FOUND"));
        return;
    }
    // What the audit plays must be the caller's to read: the source a redirector at assetPath leads to, and every
    // Sound Wave its graph plays.
    if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Sound))
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The MetaSound at %s is outside this caller's paths. Nothing was played."), *In.AssetPath), TEXT("PATH_NOT_PERMITTED"));
        return;
    }
    if (!McpAudioGuards::PermitsPlaying(McpModalGraph::Job(*Sound, RenderRate, PlayedSeconds(Call.Derived.Bank)), Error))
    {
        Self->SendAutomationError(Socket, RequestId, Error, TEXT("PATH_NOT_PERMITTED"));
        return;
    }
    Audit(Self, RequestId, Socket, Call.Action, *Sound, In, MoveTemp(Call.Derived));
    return;
#else
    // The modes are solved on every version; the bank is written with the document builder of UE 5.5 and later.
    const FString Message = FString::Printf(TEXT("%s (%s): %d modes solved; writing and playing the MetaSound bank needs the MetaSound document builder of UE 5.5 or later."),
                                            *In.SourceName, *In.Material.Name, Call.Derived.Fem.Modes.Num());
    Self->SendAutomationResponse(Socket, RequestId, false, Message, Report(In, Call.Derived, nullptr), TEXT("NOT_SUPPORTED_IN_VERSION"));
#endif
}
} // namespace

bool HandleModalActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload,
                        TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const bool bCompile = Lower == TEXT("compile_impact_sound");
    if (!bCompile && Lower != TEXT("audit_impact_sound"))
    {
        return false;
    }
    UWorld* World = McpAudioEditorWorldOrReply(Self, Socket, RequestId);
    if (!World)
    {
        return true;
    }
    FInputs In;
    FString Error, Code;
    if (!ReadInputs(World, Payload, In, Error, Code))
    {
        Self->SendAutomationError(Socket, RequestId, Error, Code);
        return true;
    }
    In.Source = McpModalVoxels::Read(In.Mesh, In.Scale, Error);
    if (!In.Source)
    {
        Self->SendAutomationError(Socket, RequestId, Error, TEXT("SOLVE_FAILED"));
        return true;
    }
    In.Mesh = nullptr;
    const TSharedRef<FSolving, ESPMode::ThreadSafe> Call = MakeShared<FSolving, ESPMode::ThreadSafe>();
    Call->Self = Self;
    Call->RequestId = RequestId;
    Call->Action = TEXT("manage_audio ") + Lower;
    Call->Socket = Socket;
    Call->bCompile = bCompile;
    Call->In = MoveTemp(In);
    McpAudioOnWorkerThenGame(Call, [](FSolving& Each) { Each.bDerived = Derive(Each.In, Each.Derived, Each.Error); },
        [](const TSharedRef<FSolving, ESPMode::ThreadSafe>& Each)
        { McpAudioLatentReply(Each->Self, Each->RequestId, Each->Action, [Each](UEngineWireSubsystem& Owner) { Solved(&Owner, *Each); }); });
    return true;
}
} // namespace McpAudioHandlers

#else
#include "Domains/Audio/McpAudioPrivate.h"

namespace McpAudioHandlers
{
// The modal solver's Eigen umbrella headers ship with UE 5.5 and later; a build without them reads the actions
// unavailable (their records' availability.compiled) and is answered here.
bool HandleModalActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload,
                        TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    if (Lower != TEXT("compile_impact_sound") && Lower != TEXT("audit_impact_sound"))
    {
        return false;
    }
    Self->SendAutomationError(Socket, RequestId,
        FString::Printf(TEXT("%s needs the Eigen headers an engine of UE 5.5 or later ships; this build has none. Nothing was done."), *Lower),
        TEXT("NOT_SUPPORTED_IN_VERSION"));
    return true;
}
} // namespace McpAudioHandlers
#endif
