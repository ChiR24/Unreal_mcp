// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpRigSource.h"

#if MCP_HAS_RIGLOGIC
#include "DNA.h"
#include "DNAReader.h"
#include "DNAUtils.h"
#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPathsResolve.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"

namespace McpRig
{
bool ResolveSource(const TSharedPtr<FJsonObject>& Payload, FSource& Out, FString& Code, FString& Why)
{
	FString Archetype, File, Asset;
	Payload->TryGetStringField(TEXT("archetype"), Archetype);
	Payload->TryGetStringField(TEXT("dnaPath"), File);
	Payload->TryGetStringField(TEXT("dnaAssetPath"), Asset);
	if (int32(!Archetype.IsEmpty()) + int32(!File.IsEmpty()) + int32(!Asset.IsEmpty()) != 1)
	{
		Code = TEXT("INVALID_ARGUMENT");
		Why = TEXT("give exactly one of archetype (face, body, combined), dnaPath (a .dna file in the project) or dnaAssetPath (a DNA asset)");
		return false;
	}
	if (!Asset.IsEmpty())
	{
		UDNA* Dna = LoadObject<UDNA>(nullptr, *Asset, nullptr, LOAD_NoWarn | LOAD_Quiet);
		if (!Dna && !Asset.Contains(TEXT("."))) Dna = LoadObject<UDNA>(nullptr, *(Asset + TEXT(".") + FPaths::GetBaseFilename(Asset)), nullptr, LOAD_NoWarn | LOAD_Quiet);
		Out.Asset = Dna;
		Out.Reader = Dna ? Dna->GetDNAReader() : nullptr;
		Out.Name = FPaths::GetBaseFilename(Asset);
		Out.Origin = Dna ? Dna->GetPathName() : Asset;
		Code = TEXT("ASSET_NOT_FOUND");
		Why = FString::Printf(TEXT("no DNA asset with DNA data at %s"), *Asset);
		return Out.Reader.IsValid();
	}
	FString Path;
	if (!Archetype.IsEmpty())
	{
		static const TMap<FString, FString> Files = {{TEXT("face"), TEXT("SKM_Face.dna")}, {TEXT("body"), TEXT("SKM_Body.dna")}, {TEXT("combined"), TEXT("body_head_combined.dna")}};
		const FString* Leaf = Files.Find(Archetype.ToLower());
		if (!Leaf)
		{
			Code = TEXT("INVALID_ARGUMENT");
			Why = FString::Printf(TEXT("archetype '%s' is not face, body or combined"), *Archetype);
			return false;
		}
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("MetaHumanCoreTech"));
		const FString Base = Plugin.IsValid() ? Plugin->GetBaseDir() : FPaths::EnginePluginsDir() / TEXT("MetaHuman/MetaHumanCoreTechLib");
		Path = FPaths::ConvertRelativePathToFull(Base / TEXT("Content/ArchetypeDNA") / *Leaf);
		Out.Name = TEXT("MH_") + FPaths::GetBaseFilename(*Leaf);
	}
	else
	{
		FString Error;
		if (!McpResolveProjectFilePath(File, Path, Error))
		{
			Code = TEXT("SECURITY_VIOLATION");
			Why = Error;
			return false;
		}
		Out.Name = FPaths::GetBaseFilename(Path);
	}
	Out.Origin = Path;
	Out.File = FPaths::ConvertRelativePathToFull(Path);
	if (!FPaths::FileExists(Path))
	{
		Code = TEXT("FILE_NOT_FOUND");
		Why = FString::Printf(TEXT("no DNA file at %s"), *Path);
		return false;
	}
	Out.Reader = LoadDNAFromFile(Path, FDNAConfig::Source());
	Code = TEXT("READ_FAILED");
	Why = FString::Printf(TEXT("%s could not be read as DNA"), *Path);
	return Out.Reader.IsValid() && Out.Reader->GetJointCount() > 0;
}

void ReadGeometry(const IDNAReader& Reader, bool bBlendShapes, FGeometry& Out)
{
	Out = FGeometry();
	TMap<int32, int32> Read;
	for (int32 L = 0; L < Reader.GetLODCount(); ++L)
	{
		TArray<int32>& Meshes = Out.LodMeshes.AddDefaulted_GetRef();
		TSet<uint16>& Skin = Out.Skinning.AddDefaulted_GetRef();
		for (const uint16 M : Reader.GetMeshIndicesForLOD(uint16(L)))
		{
			if (Reader.GetVertexPositionCount(M) == 0) continue;
			int32* At = Read.Find(M);
			if (!At)
			{
				At = &Read.Add(M, Out.Meshes.Num());
				ReadMesh(Reader, M, bBlendShapes, Out.Meshes.AddDefaulted_GetRef());
			}
			Meshes.Add(*At);
			for (const TArray<TPair<uint16, float>>& V : Out.Meshes[*At].Skin)
				for (const TPair<uint16, float>& W : V) Skin.Add(W.Key);
		}
	}
}
} // namespace McpRig
#endif
