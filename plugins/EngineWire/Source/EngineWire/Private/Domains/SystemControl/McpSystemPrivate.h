#pragma once

#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"

class FAutomationTestInfo;
class FJsonObject;
class FJsonValue;
class FMcpBridgeWebSocket;
class IImageWrapper;
class IMcpGameFeaturesProvider;
class IPlugin;
class UEngineWireSubsystem;
struct FModuleContextInfo;
struct FPluginDescriptor;
struct FProjectDescriptor;
namespace McpPackageJobs { struct FJob; }

namespace McpSystemControlHandlers {

using FSystemControlSocket = TSharedPtr<FMcpBridgeWebSocket>;

// The material usage flags an asset's meshes need and their materials lack: a Nanite static mesh's slots, a
// skeletal mesh's, and a Blueprint's or a placed actor's mesh components (Nanite, instanced, spline or skeletal). Each as {material,
// usage, property (the flag to set true on the material), unsaved (set in the editor, not on disk), component
// (Blueprints and actors)}. The editor sets a missing flag only when it draws the mesh outside play, so a mesh only ever spawned
// in play renders the default material there and in a cooked game. McpSystemMaterialUsage.cpp.
TArray<TSharedPtr<FJsonValue>> McpMissingMaterialUsage(UObject* Asset);
// Starts or stops recording the usage flags the editor sets on 5.8 material instances, which the engine's own record
// of flags awaiting a save leaves out. The subsystem's lifetime; nothing on earlier engines.
void McpWatchMaterialUsage(bool bWatch);
// Saves Descriptor as the project file, reads it back, then has the editor load it (the editor keeps its own copy of
// the file and writes that copy back on its next plugin change). The read-back comes first: LoadProjectFile opens a
// modal dialog for a file that does not load. False with OutError when the save or the read-back fails.
// Plugins/McpPluginProjectRefs.cpp.
bool McpSaveProjectDescriptor(FProjectDescriptor& Descriptor, FString& OutError);
// The running editor and the direct .uproject reference are different observations, not a prediction of dependencies.
void McpDescribePluginState(const IPlugin& Plugin, FJsonObject& Row);
// Writes the project's reference to PluginName as enabled for Targets (every target when empty), adding the reference
// when the project file has none, then reloads the project: the editor keeps its own copy of the file and writes that
// copy back on its next plugin change. The engine's SetPluginEnabled cannot do this: it drops a reference that matches
// the plugin's default state whatever targets it lists. Plugins/McpPluginProjectRefs.cpp.
bool McpWritePluginReference(const FString& PluginName, const TArray<EBuildTargetType>& Targets, bool& bOutChanged,
                             FString& OutError);
// EngineWire's bridge plugins switched with a plugin, and the bridges an enable left off, each with the plugins it needs
// that this engine install does not have.
struct FMcpBridgeSwitch
{
	TArray<FString> Switched;
	TArray<TPair<FString, TArray<FString>>> LeftOff;
};
// EngineWire's bridge plugins (Public/McpActionPack.h) switched in the project file along with PluginName: enabling a
// plugin enables the bridges it leads, disabling one disables every bridge that needs it. A bridge that needs a plugin
// this engine install does not have stays off (LeftOff): the engine refuses to open a project that enables it. Saves the
// project file, with OutError set when a switch or the save failed. Plugins/McpPluginProjectRefs.cpp.
FMcpBridgeSwitch McpSwitchPluginBridges(const FString& PluginName, bool bEnable, FString& OutError);
// The plugins a bridge's descriptor needs (enabled and not optional), EngineWire aside, that the plugin manager has not
// discovered. Plugins/McpPluginProjectRefs.cpp.
TArray<FString> McpBridgeMissingPlugins(const FPluginDescriptor& Bridge);
// The bridge switch in an enable_plugin or disable_plugin reply (bridgePlugins, bridgesLeftOff); answers the message's
// ending. Plugins/McpPluginProjectRefs.cpp.
FString McpNoteBridges(FJsonObject& Result, const FMcpBridgeSwitch& Bridges);
// Why disabling PluginName would not hold: the plugins that load at the next start and list it (EngineWire's bridges
// aside, which are switched with it), since the engine turns on what a loading plugin lists whatever the project file
// says. Empty when the disable holds. Plugins/McpPluginProjectRefs.cpp.
FString McpPluginKeptOnBy(const FString& PluginName);
// Whether a plugin loaded now lists PluginName, which the engine then turns on whatever the project file says (EngineWire's
// bridges included). Plugins/McpPluginProjectRefs.cpp.
bool McpPluginOnForAnother(const FString& PluginName);
// A project file reference to an enabled Plugin whose platforms or marketplace link differ from the plugin's own (one
// written by hand) is what the editor's "Project file is out of date" prompt asks to update at every start: it is
// given the plugin's own two fields, as that prompt's Update does, and saved (bOutRefreshed). False with OutError when the save fails.
// Plugins/McpPluginProjectRefs.cpp.
bool McpRefreshPluginReference(const IPlugin& Plugin, bool& bOutRefreshed, FString& OutError);

bool HandleValidateAssets(UEngineWireSubsystem* Self,
                          const FString& RequestId,
                          const TSharedPtr<FJsonObject>& Payload,
                          FSystemControlSocket RequestingSocket);
bool HandleRunUbt(UEngineWireSubsystem* Self,
                  const FString& RequestId,
                  const TSharedPtr<FJsonObject>& Payload,
                  FSystemControlSocket RequestingSocket);
bool HandleRunTests(UEngineWireSubsystem* Self,
                    const FString& RequestId,
                    const TSharedPtr<FJsonObject>& Payload,
                    FSystemControlSocket RequestingSocket);
// Whether FullName is one of EngineWire's own tests, which run_tests starts only in an editor that opted in.
bool McpRequiresIsolatedHost(const FString& FullName, bool bOptedIn);
// The tests a run takes: the first Cap of those matching Filter, and how many matched. Returns how many of EngineWire's own
// it left out, as a normal editor does: they change what all of it shares.
int32 McpPickTests(const TArray<FAutomationTestInfo>& Available, const FString& Filter, int32 Cap, bool bOptedIn,
                   TArray<FAutomationTestInfo>& OutTests, int32& OutMatched);
bool HandlePackageProject(UEngineWireSubsystem* Self,
                          const FString& RequestId,
                          const TSharedPtr<FJsonObject>& Payload,
                          FSystemControlSocket RequestingSocket);
// package_project executableName: Source/<Name>.Target.cs, a copy of the project's own game target under the new
// name, made when the project has no target of that name. False with OutError and OutCode when it cannot be had.
bool McpEnsureGameTarget(const FString& Name, FString& OutFile, bool& bOutCreated, FString& OutError,
                         FString& OutCode);
bool HandlePackageStatus(UEngineWireSubsystem* Self,
                         const FString& RequestId,
                         const TSharedPtr<FJsonObject>& Payload,
                         FSystemControlSocket RequestingSocket);
// system_control remove_build_output: deletes one folder of build output under the project's Saved or Packaged folder.
bool HandleRemoveBuildOutput(UEngineWireSubsystem* Self,
                             const FString& RequestId,
                             const TSharedPtr<FJsonObject>& Payload,
                             FSystemControlSocket RequestingSocket);
bool HandleLaunchBuild(UEngineWireSubsystem* Self,
                       const FString& RequestId,
                       const TSharedPtr<FJsonObject>& Payload,
                       FSystemControlSocket RequestingSocket);
// Adds a launch_build job's game-log evidence to a package_status reply.
void AppendLaunchStatus(const McpPackageJobs::FJob& Job, const TSharedPtr<FJsonObject>& Result);
// The pipeline state recordings (*.rec.upipelinecache) a logPso run of a packaged game wrote under the archive.
TArray<FString> FindPsoRecordings(const FString& ArchiveDir);
bool HandleBundlePipelineCache(UEngineWireSubsystem* Self, const FString& RequestId,
                               const TSharedPtr<FJsonObject>& Payload, FSystemControlSocket RequestingSocket);
bool HandleExecutePython(UEngineWireSubsystem* Self,
                         const FString& RequestId,
                         const TSharedPtr<FJsonObject>& Payload,
                         FSystemControlSocket RequestingSocket);
// list_output_files / delete_output_file: the files the MCP itself writes
// (screenshots, snapshots), and nothing outside those folders.
bool HandleListOutputFiles(UEngineWireSubsystem* Self,
                           const FString& RequestId,
                           const TSharedPtr<FJsonObject>& Payload,
                           FSystemControlSocket RequestingSocket);
bool HandleDeleteOutputFile(UEngineWireSubsystem* Self,
                            const FString& RequestId,
                            const TSharedPtr<FJsonObject>& Payload,
                            FSystemControlSocket RequestingSocket);
// read_output_file: one of those files handed back, a picture as an image, a text file as text and a JSON file as its value.
bool HandleReadOutputFile(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                          FSystemControlSocket RequestingSocket);
// The same with paths, a film or a region, for a caller that may read them: a numbered sheet (Pictures/McpPictureSheet.cpp).
bool HandleReadPictureSheet(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                            FSystemControlSocket RequestingSocket);
// Its sheet: Paths fitted into Box ("WxH", empty for the default) as pictures, imageBase64, mimeType, width, height and, for
// what was left out, warnings on Resp. False with why in OutMessage and OutCode when none can be shown. Labels stand in place of
// the files' names; Region (x, y, width, height, in pixels, or in parts of the picture where none is over 1) is all that is shown.
bool MakePictureSheet(const TArray<FString>& Paths, const FString& Box, const TSharedPtr<FJsonObject>& Resp, FString& OutMessage,
                      FString& OutCode, const TArray<FString>& Labels = {}, const TArray<double>& Region = {});
// A recorded film: its pictures, the second each came on the screen, and how long it lasts. Pictures/McpFilm.cpp.
struct FMcpFilm
{
	TArray<FString> Files;
	TArray<double> Starts;
	double Seconds = 0.0;
	/** The picture on the screen at Second; past the film's end its last. */
	int32 At(double Second) const;
};
// Path as a film: the folder it was recorded to, or its mp4 beside that. False for anything else, and while it still records.
bool McpOpenFilm(FString Path, FMcpFilm& Out);
// Read from one handle after checking its size, for a file already checked by ResolveOutputFile.
bool ReadOutputBytes(const FString& Full, int64 Limit, TArray<uint8>& Bytes, int64& Size);
// A picture's pixels as 8-bit BGRA. An EXR (bFloat) holds scene light: it is clamped to 0..1 and sRGB-encoded for display.
bool DecodePicture(IImageWrapper& Wrapper, bool bFloat, FIntPoint Size, TArray<FColor>& Out);
// Path (trimmed, forward slashes) as a file under one of the output roots: its absolute path and root, or false with
// INVALID_ARGUMENT, PATH_OUTSIDE_OUTPUT_ROOTS or FILE_NOT_FOUND and the reason. bToRead: Saved/Imports too, where a caller
// puts files of its own.
bool ResolveOutputFile(FString& Path, FString& OutFull, FString& OutRootFull, FString& OutErrorCode, FString& OutError, bool bToRead = false);
// list_save_games / edit_save_game: the game's SaveGame slots (Saved/SaveGames), loaded as the game loads them.
bool HandleListSaveGames(UEngineWireSubsystem* Self,
                         const FString& RequestId,
                         const TSharedPtr<FJsonObject>& Payload,
                         FSystemControlSocket RequestingSocket);
bool HandleEditSaveGame(UEngineWireSubsystem* Self,
                        const FString& RequestId,
                        const TSharedPtr<FJsonObject>& Payload,
                        FSystemControlSocket RequestingSocket);
bool HandleManagePlugins(UEngineWireSubsystem* Self,
                         const FString& RequestId,
                         const FString& SubAction,
                         const TSharedPtr<FJsonObject>& Payload,
                         FSystemControlSocket RequestingSocket);
// get_plugin_info: one plugin's descriptor, modules, dependencies and dependents (Plugins/McpPluginInfo.cpp).
bool HandlePluginInfo(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                      FSystemControlSocket RequestingSocket);
// create_plugin and remove_plugin: a content-only plugin made, or one taken out of the project (Plugins/McpPluginCreate.cpp).
bool HandleCreatePlugin(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                        FSystemControlSocket RequestingSocket);
bool HandleRemovePlugin(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                        FSystemControlSocket RequestingSocket);
// The game feature adapter (module EngineWireGameFeatures) where the project enables the GameFeatures plugin, else null.
IMcpGameFeaturesProvider* GameFeaturesProvider();
// The refusal when no adapter answered: GAME_FEATURES_DISABLED, GAME_FEATURES_UNAVAILABLE where this build has no adapter
// module, ENGINE_VERSION_UNSUPPORTED on 5.0; Tail is appended.
void SendGameFeaturesMissing(UEngineWireSubsystem* Self, const FString& RequestId, FSystemControlSocket RequestingSocket,
                             const TCHAR* Tail);
// list_game_features and set_game_feature_active, through the game feature adapter module (Plugins/McpGameFeatures.cpp).
bool HandleGameFeatures(UEngineWireSubsystem* Self, const FString& RequestId, const FString& SubAction,
                        const TSharedPtr<FJsonObject>& Payload, FSystemControlSocket RequestingSocket);
// create_cpp_class: a header and .cpp from a parent class in a project module, the editor's New C++ Class.
bool HandleCreateCppClass(UEngineWireSubsystem* Self,
                          const FString& RequestId,
                          const TSharedPtr<FJsonObject>& Payload,
                          FSystemControlSocket RequestingSocket);
// remove_cpp_class: a project module's class files deleted once nothing uses the class (McpSystemCppClassRemove.cpp).
bool HandleRemoveCppClass(UEngineWireSubsystem* Self,
                          const FString& RequestId,
                          const TSharedPtr<FJsonObject>& Payload,
                          FSystemControlSocket RequestingSocket);
// edit_cpp_class: text edits to a project class's header and .cpp, then the editor's own compile (McpSystemCppClassEdit.cpp).
bool HandleEditCppClass(UEngineWireSubsystem* Self,
                        const FString& RequestId,
                        const TSharedPtr<FJsonObject>& Payload,
                        FSystemControlSocket RequestingSocket);
// The files of a project class named by className (and moduleName), for remove and edit (McpSystemCppClassFind.cpp).
struct FMcpClassFiles {
  FString ModuleName;
  FString BaseName;
  TArray<FString> Headers;
  TArray<FString> Cpps;
};
bool McpFindClassFiles(const TSharedPtr<FJsonObject>& Payload, FMcpClassFiles& Out, FString& OutError, FString& OutCode);
// list_cpp_classes and read_cpp_class: the project's own C++ source read (CppSource/McpCppSourceList.cpp, McpCppSourceRead.cpp).
bool HandleListCppClasses(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                          FSystemControlSocket RequestingSocket);
bool HandleReadCppClass(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                        FSystemControlSocket RequestingSocket);
// Whether Text ends most of its lines with \r\n: read_cpp_class reports it, and edit_cpp_class writes a find and its
// replacement that way into such a file.
bool McpUsesCrlf(const FString& Text);
// Shared by both: a C++ identifier (letters, digits, _, not leading with a digit, at most 64); the project module of
// that name (or, with none asked for, the one named after the project, else its first runtime module); their names.
bool McpIsCppIdentifier(const FString& Name);
const FModuleContextInfo* McpFindProjectModule(const FString& Wanted);
FString McpProjectModuleNames();

}
