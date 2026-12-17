// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpRigProfile.h"

#if MCP_HAS_RIGLOGIC
#include "DNA.h"
#include "DNAReader.h"
#include "Engine/SkeletalMesh.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Safety/McpSafeOperationsAssetDelete.h"
#include "Safety/McpSafeOperationsAssetSave.h"

namespace McpRig
{
namespace
{
/** The DNA asset at Path, loaded, or null. */
UDNA* LoadProfileDnaAsset(const FString& Path)
{
	return LoadObject<UDNA>(nullptr, *(Path + TEXT(".") + FPackageName::GetShortName(Path)), nullptr, LOAD_NoWarn | LOAD_Quiet);
}
} // namespace

bool CanReplaceDnaAsset(const FString& AssetPath, FString& Code, FString& Why)
{
	UDNA* Existing = LoadProfileDnaAsset(AssetPath);
	if (Existing && !Existing->GetDNAReader().IsValid())
	{
		Code = TEXT("ASSET_EXISTS");
		Why = FString::Printf(TEXT("%s is a DNA asset holding no DNA data, which a failed write could not give back; give another output path. Nothing was changed."), *AssetPath);
		return false;
	}
	return true;
}

UDNA* WriteProfileOutputs(const FProfileOutputs& Out, const TSharedPtr<IDNAReader>& Written, const TArray<uint8>& Bytes, bool& bOutReplaced, FString& Code, FString& Why)
{
	if (!CanReplaceDnaAsset(Out.AssetPath, Code, Why)) return nullptr;
	// What each step changes is kept first, to put back.
	UDNA* Asset = LoadProfileDnaAsset(Out.AssetPath);
	const bool bNew = Asset == nullptr;
	bOutReplaced = !bNew;
	TSharedPtr<IDNAReader> OldReader = Asset ? Asset->GetDNAReader() : nullptr;
	const FDNAConfig OldConfig = Asset ? Asset->DNAConfig : FDNAConfig();
	const bool bOldCooking = Asset ? Asset->bUseOptimizedCooking : true;
	TArray<uint8> OldBytes;
	const bool bHadFile = FPaths::FileExists(Out.FileAbs);
	bool bFileTouched = false, bAssetTouched = false, bAssetSaved = false;
	// Puts back what the steps before the failing one wrote.
	const auto Fail = [&](const FString& Message, const FString& ErrorCode) -> UDNA*
	{
		if (Out.Mesh && Out.bMeshIsNew) McpSafeOperations::McpDeleteAssetAndFile(Out.Mesh->GetOutermost()->GetName());
		if (bAssetTouched && bNew) McpSafeOperations::McpDeleteAssetAndFile(Out.AssetPath);
		if (bAssetTouched && !bNew)
		{
			Asset->SetDNAReader(OldReader, EDNACopyPolicy::Alias);
			Asset->DNAConfig = OldConfig;
			Asset->bUseOptimizedCooking = bOldCooking;
			if (bAssetSaved) McpSafeOperations::McpSafeAssetSave(Asset);
		}
		if (bFileTouched && bHadFile) FFileHelper::SaveArrayToFile(OldBytes, *Out.FileAbs);
		if (bFileTouched && !bHadFile) IFileManager::Get().Delete(*Out.FileAbs);
		Code = ErrorCode;
		Why = FString::Printf(TEXT("%s%s%s."), *Message, bFileTouched ? TEXT("; what this step had written was put back") : TEXT(""),
			Out.Mesh && !Out.bMeshIsNew ? TEXT("; the skeletal mesh rebuilt in the editor was not saved") : TEXT(""));
		return nullptr;
	};
	// The file first.
	if (bHadFile && !FFileHelper::LoadFileToArray(OldBytes, *Out.FileAbs))
		return Fail(FString::Printf(TEXT("%s is there and could not be read to keep"), *Out.FilePath), TEXT("WRITE_FAILED"));
	bFileTouched = true;
	if (!FFileHelper::SaveArrayToFile(Bytes, *Out.FileAbs)) return Fail(FString::Printf(TEXT("%s could not be written"), *Out.FilePath), TEXT("WRITE_FAILED"));
	// Then the DNA asset: the one there, replaced in place, or a new one.
	if (bNew)
	{
		FString MadeCode, MadeWhy;
		Asset = McpNewObjectInNewPackage<UDNA>(Out.AssetPath, FName(*FPackageName::GetShortName(Out.AssetPath)), MadeWhy, MadeCode);
		if (!Asset) return Fail(MadeWhy, MadeCode);
	}
	bAssetTouched = true;
	// The dedicated DNA asset cooks RigLogic's initialized state rather than the DNA to initialize it from. The asset is
	// saved here, so no undo step is opened for it: undo would not take back what is on disk.
	Asset->bUseOptimizedCooking = true;
	Asset->SetDNAReader(Written);
	Asset->MarkPackageDirty();
	if (!McpSafeOperations::McpSafeAssetSave(Asset)) return Fail(FString::Printf(TEXT("%s could not be saved"), *Out.AssetPath), TEXT("SAVE_FAILED"));
	bAssetSaved = true;
	// Last the mesh, built before this step began.
	if (Out.Mesh && !McpSafeOperations::McpSafeAssetSave(Out.Mesh))
		return Fail(FString::Printf(TEXT("%s could not be saved"), *Out.Mesh->GetOutermost()->GetName()), TEXT("SAVE_FAILED"));
	return Asset;
}
} // namespace McpRig
#endif
