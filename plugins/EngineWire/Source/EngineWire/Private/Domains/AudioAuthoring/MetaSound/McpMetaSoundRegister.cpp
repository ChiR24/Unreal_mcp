#include "Domains/AudioAuthoring/MetaSound/McpMetaSoundRegister.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/AudioAuthoring/McpAudioAuthoringPrivate.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "UObject/UObjectGlobals.h"

namespace McpAudioAuthoring
{
namespace
{
FDelegateHandle GTransactedHandle;

// Told of an object once the undo or redo has put it back and its own PostEditUndo has run.
void OnObjectTransacted(UObject* Object, const FTransactionObjectEvent& Event)
{
	if (Event.GetEventType() == ETransactionObjectEventType::UndoRedo)
	{
		RegisterMetaSoundGraph(Object);
	}
}
}

void RegisterMetaSoundGraph(UObject* Asset)
{
#if MCP_HAS_METASOUND && MCP_HAS_METASOUND_FRONTEND && __has_include("MetasoundEditorSubsystem.h")
	UMetaSoundSource* MetaSound = Cast<UMetaSoundSource>(Asset);
	UMetaSoundEditorSubsystem* MetaSoundEditor = MetaSound && GEditor ? GEditor->GetEditorSubsystem<UMetaSoundEditorSubsystem>() : nullptr;
	if (!MetaSoundEditor)
	{
		return;
	}
#if MCP_HAS_METASOUND_INVALIDATE_DOCUMENT_CACHE && !MCP_HAS_METASOUND_FIND_BUILDER
	// 5.5+ edits through the engine's own builder for the MetaSound when there is
	// one (MCP_METASOUND_BUILDER), so its cached layout stays true. 5.4 cannot find
	// that builder, so the edit went through another and the cache must be dropped
	// before registering, or the register reads a layout the edit changed.
	if (Metasound::Frontend::IDocumentBuilderRegistry* Builders = Metasound::Frontend::IDocumentBuilderRegistry::Get())
	{
		Builders->InvalidateDocumentCache(CastChecked<IMetaSoundDocumentInterface>(MetaSound)->GetConstDocument().RootGraph.Metadata.GetClassName());
	}
#endif
	MetaSoundEditor->RegisterGraphWithFrontend(*MetaSound);
#endif
}

void WatchMetaSoundUndo(bool bWatch)
{
	FCoreUObjectDelegates::OnObjectTransacted.Remove(GTransactedHandle);
	GTransactedHandle = bWatch ? FCoreUObjectDelegates::OnObjectTransacted.AddStatic(&OnObjectTransacted) : FDelegateHandle();
}
}
