// Copyright (c) 2025 EngineWire Contributors
//
// The checks on a project's replication under Iris, from what was read.

#include "Iris/McpIris.h"

#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"

namespace McpIris
{
TSharedPtr<FJsonObject> Verify(const FFacts& Facts)
{
	TArray<TSharedPtr<FJsonValue>> Problems, Notes;
	TArray<FString> IgnoredAt;
	for (const FIgnoredSerializer& Each : Facts.Ignored)
	{
		IgnoredAt.Add(FString::Printf(TEXT("%s.%s (%s)"), *Each.Class, *Each.Property, *Each.Struct));
	}
	McpFindings::Finding(Problems, TEXT("ignored_net_serialize"), Facts.Ignored.Num(),
		TEXT("Replicated through a struct with its own NetSerialize or NetDeltaSerialize and no Iris NetSerializer: Iris sends its properties one by one and never calls it, so what it packs, quantizes or sends beyond its properties is lost. Register a NetSerializer for the struct (UE_NET_IMPLEMENT_NAMED_STRUCT_NETSERIALIZER_INFO), or list it in SupportsStructNetSerializerList once its properties alone are right."),
		IgnoredAt);
	McpFindings::Finding(Problems, TEXT("replication_graph_unused"), Facts.bIrisEnabled && !Facts.ReplicationDriver.IsEmpty() ? 1 : 0,
		FString::Printf(TEXT("The game net driver names a replication driver (%s) and Iris is on: Iris filters and prioritises by itself and the Replication Graph's rules are not used. Move its rules to Iris filters and prioritizers, and clear ReplicationDriverClassName."), *Facts.ReplicationDriver),
		{Facts.ReplicationDriver});
	McpFindings::Finding(Problems, TEXT("iris_not_built"), !Facts.bIrisBuilt && Facts.bIrisEnabled ? 1 : 0,
		TEXT("net.Iris.UseIrisReplication is on but this target is built without Iris: the legacy replication runs. Build the target with Iris (bUseIris in its Target.cs)."));
	McpFindings::Finding(Problems, TEXT("iris_not_running"), Facts.bIrisEnabled && Facts.bGameNetDriver && Facts.bIrisRunningKnown && !Facts.bIrisRunning ? 1 : 0,
		TEXT("Iris is on, but the running game's net driver uses the legacy replication: the setting takes on net drivers made after it, so restart the session."));

	McpFindings::Finding(Notes, TEXT("iris_disabled"), !Facts.bIrisEnabled ? 1 : 0,
		TEXT("Iris is off (net.Iris.UseIrisReplication 0): the checks say what changes when it is turned on."));
	McpFindings::Finding(Notes, TEXT("push_model_off"), !Facts.bPushModel && Facts.ReplicatedProperties > 0 ? Facts.ReplicatedProperties : 0,
		FString::Printf(TEXT("Push model is off (net.IsPushModelEnabled 0): Iris compares all %d replicated properties for changes every update instead of only the ones marked dirty."), Facts.ReplicatedProperties));
	// With the default on, a class still off either turns the list off itself or has defaults made before the default
	// changed (a class's defaults take the variable once, when they are built), which hold until the editor restarts.
	McpFindings::Finding(Notes, TEXT("subobject_list_off"), Facts.SubObjectListOff.Num(),
		Facts.bDefaultSubObjectList
			? TEXT("Replicated classes whose defaults replicate subobjects through ReplicateSubobjects, not the registered subobject list Iris replicates from (bReplicateUsingRegisteredSubObjectList), although net.SubObjects.DefaultUseSubObjectReplicationList is on: the class turns it off itself, or its defaults were made before the variable was turned on and keep the old value until the editor restarts.")
			: TEXT("Replicated classes that replicate subobjects through ReplicateSubobjects, not the registered subobject list Iris replicates from (bReplicateUsingRegisteredSubObjectList; net.SubObjects.DefaultUseSubObjectReplicationList makes it the default, from the next editor start for classes already loaded)."),
		Facts.SubObjectListOff);
	McpFindings::Finding(Notes, TEXT("struct_check_unavailable"), !Facts.bStructCheck ? 1 : 0,
		TEXT("This engine's Iris has no NetSerializer registry to ask: structs with their own net serialization are not checked."));

	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	Out->SetBoolField(TEXT("irisBuilt"), Facts.bIrisBuilt);
	Out->SetBoolField(TEXT("irisEnabled"), Facts.bIrisEnabled);
	if (Facts.bGameNetDriver)
	{
		Out->SetBoolField(TEXT("irisRunning"), Facts.bIrisRunning);
	}
	Out->SetBoolField(TEXT("pushModel"), Facts.bPushModel);
	Out->SetStringField(TEXT("replicationDriver"), Facts.ReplicationDriver);
	Out->SetNumberField(TEXT("replicatedClasses"), Facts.ReplicatedClasses);
	Out->SetNumberField(TEXT("replicatedProperties"), Facts.ReplicatedProperties);
	TArray<TSharedPtr<FJsonValue>> Structs;
	for (const TPair<FString, FString>& Each : Facts.Asked)
	{
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("struct"), Each.Key);
		Row->SetStringField(TEXT("underIris"), Each.Value);
		Structs.Add(MakeShared<FJsonValueObject>(Row));
	}
	Out->SetArrayField(TEXT("structs"), Structs);
	return Out;
}
} // namespace McpIris
