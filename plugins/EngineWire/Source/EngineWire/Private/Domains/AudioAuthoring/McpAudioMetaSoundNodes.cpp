#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/AudioAuthoring/McpAudioAuthoringPrivate.h"

namespace McpAudioAuthoring
{
static FString BuildMetaSoundClassName(const FString& ActualNamespace, const FString& ActualName, const FString& ActualVariant)
{
	return ActualNamespace.IsEmpty()
		? ActualName
		: (ActualVariant.IsEmpty()
			? FString::Printf(TEXT("%s.%s"), *ActualNamespace, *ActualName)
			: FString::Printf(TEXT("%s.%s.%s"), *ActualNamespace, *ActualName, *ActualVariant));
}

#if MCP_HAS_METASOUND && MCP_HAS_METASOUND_FRONTEND
// nodeType shorthands: "alias[/alias]" -> UE.<Name>.<Variant>.
struct FMcpMetaSoundNodeAlias { const TCHAR* Aliases; const TCHAR* Name; const TCHAR* Variant; };
static const FMcpMetaSoundNodeAlias MetaSoundNodeAliases[] = {
	{TEXT("oscillator/sine"), TEXT("Sine"), TEXT("Audio")},
	{TEXT("gain"), TEXT("Multiply"), TEXT("Audio by Float")}, // a signal times a number: number by number took no signal
	{TEXT("multiply"), TEXT("Multiply"), TEXT("Float")},
	{TEXT("multiply_audio"), TEXT("Multiply"), TEXT("Audio")},
	{TEXT("add"), TEXT("Add"), TEXT("Float")},
	{TEXT("add_audio"), TEXT("Add"), TEXT("Audio")},
	{TEXT("waveplayer/wave_player"), TEXT("Wave Player"), TEXT("Mono")},
};
#endif

FMcpMetaSoundNodeClassRequest ResolveMetaSoundAddNodeClass(const TSharedPtr<FJsonObject>& Params)
{
	FMcpMetaSoundNodeClassRequest Request;
#if MCP_HAS_METASOUND && MCP_HAS_METASOUND_FRONTEND
	const FString NodeClassName = GetJsonStringField(Params, TEXT("nodeClassName"), TEXT(""));
	const FString NodeType = GetJsonStringField(Params, TEXT("nodeType"), TEXT(""));
	if (!NodeClassName.IsEmpty())
	{
		TArray<FString> Parts;
		NodeClassName.ParseIntoArray(Parts, TEXT("."));
		if (Parts.Num() == 3)
		{
			Request.Namespace = Parts[0];
			Request.Name = Parts[1];
			Request.Variant = Parts[2];
		}
		else if (Parts.Num() == 2)
		{
			Request.Namespace = Parts[0];
			Request.Name = Parts[1];
		}
		else
		{
			Request.Name = NodeClassName;
		}
	}
	else if (!NodeType.IsEmpty())
	{
		Request.Name = NodeType;
		for (const FMcpMetaSoundNodeAlias& Alias : MetaSoundNodeAliases)
		{
			TArray<FString> Spellings;
			FString(Alias.Aliases).ParseIntoArray(Spellings, TEXT("/"));
			if (Spellings.Contains(NodeType.ToLower()))
			{
				Request.Namespace = TEXT("UE");
				Request.Name = Alias.Name;
				Request.Variant = Alias.Variant;
				break;
			}
		}
	}
	Request.Requested = BuildMetaSoundClassName(Request.Namespace, Request.Name, Request.Variant);
#if MCP_HAS_METASOUND_SEARCH_ENGINE
	// Every spelling is resolved against the live node registry before the add,
	// case-insensitively: a bare or partial name ("Sine", "UE.Multiply") gets its
	// full Namespace.Name.Variant, and a wrong namespace guess
	// ("UE.AD Envelope.Audio" for "AD Envelope.AD Envelope.Audio" -- standard
	// nodes do not share one namespace) is retried by name and variant alone,
	// so the engine is never asked for a class it will log as unregistered.
	FMetasoundFrontendClassName Resolved;
	if (!Request.Name.IsEmpty())
	{
		Request.bInRegistry = ResolveMetaSoundNodeClassName(Request.Namespace, Request.Name, Request.Variant, Resolved, Request.Candidates) ||
			(!Request.Namespace.IsEmpty() &&
				ResolveMetaSoundNodeClassName(FString(), Request.Name, Request.Variant, Resolved, Request.Candidates));
		if (Request.bInRegistry)
		{
			Request.Namespace = Resolved.Namespace.ToString();
			Request.Name = Resolved.Name.ToString();
			Request.Variant = Resolved.Variant.ToString();
			Request.bResolvedByName = !BuildMetaSoundClassName(Request.Namespace, Request.Name, Request.Variant).Equals(Request.Requested);
			FindMetaSoundClassPins(Resolved, Request.Inputs, Request.Outputs);
		}
	}
#endif
#endif
	return Request;
}

TSharedPtr<FJsonObject> HandleMetaSoundNodeActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response)
{
	if (SubAction == TEXT("add_metasound_node"))
	{
#if MCP_HAS_METASOUND && MCP_HAS_METASOUND_FRONTEND
		FString AssetPath = NormalizeAudioPath(GetJsonStringField(Params, TEXT("assetPath"), TEXT("")));
		bool bSave = GetJsonBoolField(Params, TEXT("save"), true);

		if (AssetPath.IsEmpty())
		{
			return McpHandlerUtils::BuildErrorResponse(TEXT("MISSING_PATH"), TEXT("Asset path is required"));
		}

		TSharedPtr<FJsonObject> LoadError;
		UMetaSoundSource* MetaSound = LoadAudioAssetOrError<UMetaSoundSource>(Params, TEXT("ASSET_NOT_FOUND"), TEXT("MetaSound"), LoadError);
		if (!MetaSound) { return LoadError; }

		IMetaSoundDocumentInterface* DocInterface = Cast<IMetaSoundDocumentInterface>(MetaSound);
		if (!DocInterface)
		{
			return McpHandlerUtils::BuildErrorResponse(TEXT("INTERFACE_ERROR"), TEXT("MetaSound does not implement document interface"));
		}

		TScriptInterface<IMetaSoundDocumentInterface> ScriptInterface(MetaSound);
		MCP_METASOUND_BUILDER(Builder, ScriptInterface);

		const FMcpMetaSoundNodeClassRequest Request = ResolveMetaSoundAddNodeClass(Params);
		if (Request.Name.IsEmpty())
		{
			return McpHandlerUtils::BuildErrorResponse(TEXT("MISSING_NODE_TYPE"), TEXT("Node class name or type is required"));
		}
		if (Request.bResolvedByName)
		{
			Response->SetStringField(TEXT("nodeClassResolvedBy"), TEXT("registry-name-match"));
		}
		FMetasoundFrontendClassName ClassName = FMetasoundFrontendClassName(FName(*Request.Namespace), FName(*Request.Name), FName(*Request.Variant));
		// A class the registry does not hold (or holds more than once) goes straight to the candidates reply:
		// the builder logged each one as an engine error first, which the receipt then reported as a failure.
		// The class's own highest major version: version 1 was always asked for, and a node registered only at a later
		// major version (the Biquad Filter) was refused as "not found" while the reply listed that very class.
		int32 MajorVersion = 1;
#if MCP_HAS_METASOUND_SEARCH_ENGINE
		FMetasoundFrontendClass Highest;
		if (Request.bInRegistry && Metasound::Frontend::ISearchEngine::Get().FindClassWithHighestVersion(ClassName, Highest))
		{
			MajorVersion = Highest.Metadata.GetVersion().Major;
		}
#endif
		const FMetasoundFrontendNode* NewNode = Request.bInRegistry ? Builder.AddNodeByClassName(ClassName, MajorVersion, FGuid::NewGuid()) : nullptr;
		FString FullClassName = BuildMetaSoundClassName(Request.Namespace, Request.Name, Request.Variant);

		if (NewNode)
		{
			SaveAudioAsset(MetaSound, bSave);
			Response->SetStringField(TEXT("nodeId"), NewNode->GetID().ToString());
			Response->SetStringField(TEXT("nodeClassName"), FullClassName);
			Response->SetBoolField(TEXT("success"), true);
			Response->SetStringField(TEXT("message"), FString::Printf(TEXT("MetaSound node '%s' added"), *FullClassName));
			McpHandlerUtils::AddVerification(Response, MetaSound);
		}
		else
		{
			TArray<TSharedPtr<FJsonValue>> CandidateArray;
			FString CandidateText;
			for (int32 Index = 0; Index < Request.Candidates.Num() && Index < 10; ++Index)
			{
				CandidateArray.Add(MakeShared<FJsonValueString>(Request.Candidates[Index]));
				CandidateText += (Index > 0 ? TEXT(", ") : TEXT("")) + Request.Candidates[Index];
			}
			Response->SetBoolField(TEXT("success"), false);
			Response->SetStringField(TEXT("error"), FString::Printf(
				TEXT("Node class '%s' not found in MetaSound registry. nodeClassName is 'Namespace.Name.Variant' (e.g. UE.Sine.Audio)%s%s"),
				*FullClassName,
				CandidateText.IsEmpty() ? TEXT("") : TEXT("; matching classes: "),
				*CandidateText));
			Response->SetStringField(TEXT("code"), TEXT("NODE_CLASS_NOT_FOUND"));
			TArray<TSharedPtr<FJsonValue>> AcceptedArray;
			for (const FMcpMetaSoundNodeAlias& Alias : MetaSoundNodeAliases)
			{
				AcceptedArray.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("%s -> UE.%s.%s"), Alias.Aliases, Alias.Name, Alias.Variant)));
			}
			Response->SetArrayField(TEXT("acceptedNodeTypes"), AcceptedArray);
			Response->SetArrayField(TEXT("candidateNodeClasses"), CandidateArray);
		}

		MCP_METASOUND_FINISH(Builder);
		return Response;
#elif MCP_HAS_METASOUND
		FString AssetPath = NormalizeAudioPath(GetJsonStringField(Params, TEXT("assetPath"), TEXT("")));
		FString NodeType = GetJsonStringField(Params, TEXT("nodeType"), TEXT(""));
		Response->SetBoolField(TEXT("success"), false);
		Response->SetStringField(TEXT("error"), FString::Printf(TEXT("Cannot add MetaSound node '%s' - Frontend Builder not available"), *NodeType));
		Response->SetStringField(TEXT("code"), TEXT("METASOUND_FRONTEND_NOT_SUPPORTED"));
		Response->SetStringField(TEXT("requiredVersion"), TEXT("UE 5.3+"));
		return Response;
#else
		return McpHandlerUtils::BuildErrorResponse(TEXT("METASOUND_NOT_AVAILABLE"), TEXT("MetaSound support not available"));
#endif
	}

	if (SubAction == TEXT("connect_metasound_nodes"))
	{
		return HandleMetaSoundNodeConnect(Params, Response);
	}

	return nullptr;
}
}