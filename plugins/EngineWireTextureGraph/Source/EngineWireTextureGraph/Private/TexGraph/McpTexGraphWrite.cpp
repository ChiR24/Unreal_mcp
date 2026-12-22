// Copyright (c) 2025 EngineWire Contributors

#include "TexGraph/McpTexGraphEngine.h"

#if MCP_HAS_TEXTURE_GRAPH
#include "AssetRegistry/AssetRegistryModule.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Misc/PackageName.h"
#include "ObjectTools.h"
#include "TG_Graph.h"
#include "Templates/UnrealTemplate.h"
#include "TextureGraph.h"
#include "UObject/Package.h"

namespace McpTexGraph
{
namespace
{
/** The whole write tried first on a graph no one sees: a texture graph in the transient package, never an asset, made
 *  and filled with undo off so nothing of it reaches a caller's open transaction. Every refusal the engine's own rules
 *  give (a pin a node lacks, a literal a pin refuses, two pins that do not connect) is so known before the target is
 *  touched. It is a UTextureGraph, not a bare UTG_Graph, because a node finds its asset as its outermost object (a
 *  subgraph node's dependency check casts it to one). */
bool TgTryOnScratch(const FCompiled& Compiled, const TMap<FString, UClass*>& Classes, const FString& Name, const FString& ExportFolder, FString& Code, FString& Why)
{
	TGuardValue<ITransaction*> NoUndo(GUndo, nullptr);
	UTextureGraph* Scratch = NewObject<UTextureGraph>(GetTransientPackage(), NAME_None, RF_Transient);
	Scratch->Construct(Name);
	FBuilt Ignored;
	const bool bWritten = Populate(*Scratch->Graph(), Compiled, Classes, Name, ExportFolder, Ignored, Code, Why);
	Scratch->MarkAsGarbage();
	return bWritten;
}
} // namespace

bool Build(const FCompiled& Compiled, const FString& AssetPath, UTextureGraph* Existing, const FString& ExportFolder, const TSharedPtr<FJsonObject>& Report, FBuilt& Out, FString& Code,
	FString& Why)
{
	const FString Name = FPackageName::GetShortName(AssetPath);
	TMap<FString, UClass*> Classes;
	if (!ResolveTypes(Compiled, Classes, Code, Why) || !TgTryOnScratch(Compiled, Classes, Name, ExportFolder, Code, Why))
	{
		Why += TEXT(". Nothing was written.");
		return false;
	}
	Out.bReplaced = Existing != nullptr;
	if (Existing)
	{
		// Inside a caller's open transaction this step is part of the caller's, and undoing it is the caller's to do.
		const bool bOwnStep = !(GEditor && GEditor->IsTransactionActive());
		bool bWritten = false;
		bool bUndone = false;
		{
			FMcpAssetEdit Edit(TEXT("Compile Texture Graph"), {Existing, Existing->Graph()}, Report);
			bWritten = Populate(*Existing->Graph(), Compiled, Classes, Name, ExportFolder, Out, Code, Why);
			// The scratch graph took the same write, so a refusal here is the target's own (a subgraph node naming the
			// graph it sits in): what was written is undone rather than kept part-built.
			if (!bWritten)
			{
				bUndone = bOwnStep && Edit.Transaction.IsRecordingUndo();
				Edit.Transaction.TakeBack();
			}
		}
		if (!bWritten)
		{
			Why += bUndone ? TEXT(". What was written to the graph was undone, so it is as it was.")
						   : TEXT(". The graph was changed in memory and not saved: undo the open transaction, or reload the graph, to restore it.");
			return false;
		}
		Existing->MarkPackageDirty();
		Out.Asset = Existing;
		return true;
	}
	UPackage* Package = McpCreatePackageForNewAsset(AssetPath, Why, Code);
	if (!Package) return false;
	UTextureGraph* Graph = NewObject<UTextureGraph>(Package, FName(*Name), RF_Public | RF_Standalone | RF_Transactional);
	Graph->Construct(Name);
	if (!Populate(*Graph->Graph(), Compiled, Classes, Name, ExportFolder, Out, Code, Why))
	{
		Discard(Graph);
		Why += TEXT(". The new graph was not kept.");
		return false;
	}
	Graph->MarkPackageDirty();
	Out.Asset = Graph;
	return true;
}

void Discard(UTextureGraph* Graph)
{
	UPackage* Package = Graph->GetOutermost();
	{
		// The editor's own delete closes any editor on the graph and tells the asset registry. Its veto (source control's)
		// is a message dialog, which the engine answers by itself only while unattended; the graph was never saved, so it
		// stops being an asset here either way.
		TGuardValue<bool> Unattended(GIsRunningUnattendedScript, true);
		if (!ObjectTools::DeleteSingleObject(Graph, /*bPerformReferenceCheck=*/false))
		{
			FAssetRegistryModule::AssetDeleted(Graph);
			Graph->ClearFlags(RF_Public | RF_Standalone);
		}
	}
	// A deleted object stays in memory under its name until it is collected, so it leaves its package, which is left
	// clean: nothing of the graph is saved, and the next call can make one at that path.
	Graph->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
	Graph->MarkAsGarbage();
	Package->SetDirtyFlag(false);
}
} // namespace McpTexGraph
#endif
