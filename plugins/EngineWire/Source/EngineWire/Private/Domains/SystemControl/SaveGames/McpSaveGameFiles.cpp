// Copyright (c) 2025 EngineWire Contributors
//
// audit_save_games' reading of a slot (McpSaveGameAudit.h): the header as FSaveGameHeader::Read reads it, and object
// references as FObjectAndNameAsStringProxyArchive loads them, each path read once more first so a miss can be named.

#include "Domains/SystemControl/SaveGames/McpSaveGameAudit.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Serialization/CustomVersion.h"
#include "UObject/SoftObjectPtr.h"

namespace McpSaveGameAudit
{
namespace
{
constexpr int32 SaveTag = 0x53415647; // "SAVG"
constexpr int32 AddedCustomVersions = 2;
constexpr int32 PackageFileSummaryVersionChange = 3;

// A soft path resolves when its package exists (an asset) or the object is loaded (a subobject of a loaded level).
bool Resolves(const FSoftObjectPath& Path)
{
    if (Path.IsNull() || Path.ResolveObject())
    {
        return true;
    }
    const FString Package = Path.GetLongPackageName();
    return FPackageName::IsScriptPackage(Package) ? FindObject<UObject>(nullptr, *Path.ToString()) != nullptr
                                                  : FPackageName::DoesPackageExist(Package);
}
} // namespace

bool ReadHeader(FArchive& Reader, FHeader& Out)
{
    int32 Tag = 0;
    Reader << Tag;
    Out.bTagged = Tag == SaveTag;
    if (!Out.bTagged)
    {
        Reader.Seek(0); // a save from before the header: version 1, the class name first
        Out.FileVersion = 1;
    }
    else
    {
        Reader << Out.FileVersion;
        if (Out.FileVersion >= PackageFileSummaryVersionChange)
        {
            Reader << Out.PackageVersion;
        }
        else
        {
            int32 Ue4Version = 0;
            Reader << Ue4Version;
            Out.PackageVersion = FPackageFileVersion::CreateUE4Version(Ue4Version);
        }
        Reader << Out.EngineVersion;
        Reader.SetUEVer(Out.PackageVersion);
        Reader.SetEngineVer(Out.EngineVersion);
        if (Out.FileVersion >= AddedCustomVersions)
        {
            int32 Format = 0;
            Reader << Format;
            FCustomVersionContainer Versions;
            Versions.Serialize(Reader, MCP_CUSTOM_VERSION_FORMAT(Format));
            Reader.SetCustomVersions(Versions);
        }
    }
    Reader << Out.ClassName;
    return !Reader.IsError();
}

FArchive& FScanArchive::operator<<(UObject*& Object)
{
    // Read as the proxy archive stores it (a path name), but resolved here: an empty reference is null, and a path whose
    // package is gone is a broken reference to report, not a load for the engine to warn about.
    FString Path;
    InnerArchive << Path;
    Object = nullptr;
    if (Path.IsEmpty() || Path == TEXT("None"))
    {
        return *this;
    }
    Object = FindObject<UObject>(nullptr, *Path);
    const FString Package = FPackageName::ObjectPathToPackageName(Path);
    FString File;
    const bool bExists = !FPackageName::IsScriptPackage(Package) && FPackageName::DoesPackageExist(Package, &File);
    // Something in a level (an actor the save names) resolves once the game loads that level: loading the whole map
    // here only to find it was a heavy load, so a level that exists is taken as holding it (not reported broken).
    if (!Object && bExists && FPaths::GetExtension(File, true) == FPackageName::GetMapPackageExtension())
    {
        return *this;
    }
    if (!Object && bExists)
    {
        Object = LoadObject<UObject>(nullptr, *Path, nullptr, LOAD_Quiet | LOAD_NoWarn);
    }
    if (!Object)
    {
        Broken.AddUnique(Path);
    }
    return *this;
}

FArchive& FScanArchive::operator<<(FSoftObjectPath& Value)
{
    FObjectAndNameAsStringProxyArchive::operator<<(Value);
    if (!Resolves(Value))
    {
        Broken.AddUnique(Value.ToString());
    }
    return *this;
}

FArchive& FScanArchive::operator<<(FSoftObjectPtr& Value)
{
    FObjectAndNameAsStringProxyArchive::operator<<(Value);
    if (!Resolves(Value.ToSoftObjectPath()))
    {
        Broken.AddUnique(Value.ToSoftObjectPath().ToString());
    }
    return *this;
}
} // namespace McpSaveGameAudit
