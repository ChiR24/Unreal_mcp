#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/AudioAuthoring/McpAudioAuthoringPrivate.h"

#if MCP_HAS_METASOUND && MCP_HAS_METASOUND_FRONTEND
#include "MetasoundFrontendDataTypeRegistry.h"
#endif

namespace McpAudioAuthoring
{
// add_metasound_input / add_metasound_output: one graph vertex of that direction.
static TSharedPtr<FJsonObject> AddMetaSoundGraphVertex(const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response, bool bInput)
{
#if MCP_HAS_METASOUND && MCP_HAS_METASOUND_FRONTEND
	const FString Kind = bInput ? TEXT("input") : TEXT("output");
	const FString AssetPath = NormalizeAudioPath(GetJsonStringField(Params, TEXT("assetPath"), TEXT("")));
	const FString VertexName = GetJsonStringField(Params, *(Kind + TEXT("Name")), TEXT(""));
	const FString VertexType = GetJsonStringField(Params, *(Kind + TEXT("Type")), bInput ? TEXT("Float") : TEXT("Audio"));
	const bool bSave = GetJsonBoolField(Params, TEXT("save"), true);

	if (AssetPath.IsEmpty()) { return McpHandlerUtils::BuildErrorResponse(TEXT("MISSING_PATH"), TEXT("Asset path is required")); }
	if (VertexName.IsEmpty())
	{
		return McpHandlerUtils::BuildErrorResponse(bInput ? TEXT("MISSING_INPUT_NAME") : TEXT("MISSING_OUTPUT_NAME"), FString::Printf(TEXT("%sName is required"), *Kind));
	}

	TSharedPtr<FJsonObject> LoadError;
	UMetaSoundSource* MetaSound = LoadAudioAssetOrError<UMetaSoundSource>(Params, TEXT("ASSET_NOT_FOUND"), TEXT("MetaSound"), LoadError);
	if (!MetaSound) { return LoadError; }

	if (!Metasound::Frontend::IDataTypeRegistry::Get().IsRegistered(FName(*VertexType)))
	{
		return McpHandlerUtils::BuildErrorResponse(bInput ? TEXT("INPUT_FAILED") : TEXT("OUTPUT_FAILED"), FString::Printf(
			TEXT("no MetaSound data type is called '%s': use Float, Int32, Bool, Time, Trigger, String, Audio, WaveAsset, or one of them with :Array"), *VertexType));
	}
	// Read before the input is made: one whose value does not fit was made with its type's own default, and a batch did not say so.
	const bool bDefault = bInput && Params->HasField(TEXT("defaultValue"));
	FMetasoundFrontendLiteral Default;
	FString DefaultError;
	if (bDefault && !MetaSoundLiteralFromParams(Params, VertexType, Default, DefaultError))
	{
		return McpHandlerUtils::BuildErrorResponse(TEXT("INVALID_VALUE"), FString::Printf(TEXT("'%s': %s"), *VertexName, *DefaultError));
	}

	TScriptInterface<IMetaSoundDocumentInterface> ScriptInterface(MetaSound);
	MCP_METASOUND_BUILDER(Builder, ScriptInterface);

	auto Describe = [&](FMetasoundFrontendClassVertex& Vertex)
	{
		Vertex.Name = FName(*VertexName);
		Vertex.TypeName = FName(*VertexType);
		Vertex.VertexID = FGuid::NewGuid();
		Vertex.NodeID = FGuid::NewGuid();
		Vertex.AccessType = EMetasoundFrontendVertexAccessType::Reference;
	};
	const FMetasoundFrontendNode* Node = nullptr;
	if (bInput)
	{
		FMetasoundFrontendClassInput ClassInput;
		Describe(ClassInput);
#if MCP_HAS_METASOUND_CLASS_INPUT_PAGE_DEFAULTS
		// The input needs a default for the default page before the builder adds it (it asserts otherwise): the data
		// type's own default, as the engine's MetaSound builder gives one; defaultValue below replaces it.
		FMetasoundFrontendLiteral TypeDefault;
		TypeDefault.SetFromLiteral(Metasound::Frontend::IDataTypeRegistry::Get().CreateDefaultLiteral(ClassInput.TypeName));
		ClassInput.InitDefault(MoveTemp(TypeDefault));
#endif
		Node = Builder.AddGraphInput(ClassInput);
		if (Node && bDefault) { Builder.SetGraphInputDefault(ClassInput.Name, Default); }
	}
	else
	{
		FMetasoundFrontendClassOutput ClassOutput;
		Describe(ClassOutput);
		Node = Builder.AddGraphOutput(ClassOutput);
	}

	if (Node)
	{
		SaveAudioAsset(MetaSound, bSave);
		Response->SetStringField(Kind + TEXT("Name"), VertexName);
		Response->SetStringField(Kind + TEXT("Type"), VertexType);
		Response->SetStringField(TEXT("nodeId"), Node->GetID().ToString());
		Response->SetBoolField(TEXT("success"), true);
		Response->SetStringField(TEXT("message"), FString::Printf(TEXT("MetaSound %s '%s' added"), *Kind, *VertexName));
		McpHandlerUtils::AddVerification(Response, MetaSound);
	}
	else
	{
		Response->SetBoolField(TEXT("success"), false);
		Response->SetStringField(TEXT("error"), FString::Printf(TEXT("Failed to add %s '%s' of type %s"), *Kind, *VertexName, *VertexType));
		Response->SetStringField(TEXT("code"), bInput ? TEXT("INPUT_FAILED") : TEXT("OUTPUT_FAILED"));
	}

	MCP_METASOUND_FINISH(Builder);
	return Response;
#else
	// Without the Frontend document builder (UE 5.3+) nothing can be added; this used to report success.
	return McpHandlerUtils::BuildErrorResponse(TEXT("METASOUND_NOT_AVAILABLE"), TEXT("Adding MetaSound graph inputs or outputs requires the MetaSound Frontend builder (UE 5.3+)"));
#endif
}

TSharedPtr<FJsonObject> HandleMetaSoundInterfaceActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response)
{
	if (SubAction == TEXT("add_metasound_input") || SubAction == TEXT("add_metasound_output"))
	{
		return AddMetaSoundGraphVertex(Params, Response, SubAction == TEXT("add_metasound_input"));
	}

	if (SubAction == TEXT("set_metasound_default"))
	{
		return HandleMetaSoundDefaultAction(Params, Response);
	}

	return nullptr;
}
}
