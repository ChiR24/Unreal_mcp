// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

class AActor;
class FJsonObject;
class ILiveLinkClient;
class UClass;
class UWorld;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// Live Link subjects and the level's bindings to them (manage_sequence verify_live_link, bind_live_link_subject). A
// binding is one controller of a Live Link controller component: it takes a subject's frames in a role and drives a
// component of its actor. What is read from the client and the level is gathered into the plain rows below, and the
// checks run on those rows, so they are the same whoever gathered them.
namespace McpLiveLink
{
struct FSubject
{
	FString Name;
	FString Role;              // short role name: Transform, Camera, Animation, ...
	FString Source;            // the source's type, empty for a virtual subject
	bool bEnabled = true;
	bool bHasData = false;     // the client holds a frame for it
	bool bSourceAlive = true;  // its source still reports itself valid
	TArray<FString> Roles;     // every role it can be read in
};

struct FBinding
{
	FString Actor;             // the actor's label
	FString Component;         // the Live Link controller component
	FString Subject;
	FString Role;              // the role the component reads the subject in
	FString Controller;        // the controller class driving Target, empty when the component has none
	FString Target;            // the driven component, empty when it is missing or of the wrong kind
	FString TargetPath;        // its path, to find two components driving one target
	bool bEvaluate = true;     // the component evaluates Live Link at all
	bool bUpdateInEditor = true;
	bool bFollowChecked = false;  // the target's transform was compared with the subject's latest frame
	double ErrorCm = 0.0;
	double ErrorDeg = 0.0;
};

// Short role name of a role class name (LiveLinkCameraRole -> Camera), and back.
FString ShortRole(const FString& ClassName);
FString RoleClassName(const FString& Short);

// The checks. Problems: unknown_subject, role_unsupported, disabled_subject, no_data, dead_source, no_controller,
// no_target, double_driven, not_following, missing_preset_subject. Notes: no_subjects, unbound_subject, not_evaluating,
// editor_update_off. One row per binding.
TSharedPtr<FJsonObject> Verify(const TArray<FSubject>& Subjects, const TArray<FBinding>& Bindings, const TArray<FString>& PresetSubjects, bool bPlaying);

// What the level and the client hold now (MCP_HAS_LIVELINK builds only). Bindings of one actor when Only is set; the
// follow check compares each transform target with its subject's latest frame where the controller runs.
ILiveLinkClient* Client();
UClass* FindRole(const FString& Short);
TArray<FSubject> GatherSubjects(ILiveLinkClient& Client);
TArray<FBinding> GatherBindings(ILiveLinkClient& Client, UWorld& World, const AActor* Only);

bool HandleVerifyLiveLink(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleBindLiveLinkSubject(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpLiveLink
