// Copyright (c) 2025 EngineWire Contributors
//
// The Chaos cache manager calls record_sim_cache makes. Newer managers start, stop and observe from code; older ones
// evaluated from BeginPlay and kept FindOrAddObservedComponent protected, so there the entry it would add is added
// directly and the evaluation begun and ended through its public BeginEvaluate and EndEvaluate.

#include "SimCache/McpSimCache.h"

#if MCP_HAS_SIM_CACHE
#include "Chaos/CacheManagerActor.h"
#include "GeometryCollection/GeometryCollectionComponent.h"

namespace McpSimCache
{
#if MCP_HAS_CHAOS_CACHE_MANAGER_START_EXPORTED
void StartRecording(AChaosCacheManager& Manager) { Manager.Start(0.0f); }
void StopRecording(AChaosCacheManager& Manager) { Manager.Stop(); }  // closes the caches: the pending frames are written
#elif MCP_HAS_CHAOS_CACHE_MANAGER_START
// Start and Stop are UFUNCTIONs the module does not export here, so they are called as Blueprint would call them.
void StartRecording(AChaosCacheManager& Manager)
{
	struct FParams { float InStartTime = 0.0f; } Params;
	Manager.ProcessEvent(Manager.FindFunctionChecked(TEXT("Start")), &Params);
}
void StopRecording(AChaosCacheManager& Manager) { Manager.ProcessEvent(Manager.FindFunctionChecked(TEXT("Stop")), nullptr); }
#else
void StartRecording(AChaosCacheManager& Manager) { Manager.BeginEvaluate(); }
void StopRecording(AChaosCacheManager& Manager) { Manager.EndEvaluate(); }
#endif

// Component observed for recording, under Name in the collection.
void Observe(AChaosCacheManager& Manager, UPrimitiveComponent& Component, const FName Name)
{
#if MCP_HAS_CHAOS_CACHE_MANAGER_START
	Manager.FindOrAddObservedComponent(&Component, Name, true);
#else
	// The entry the manager's own (protected) FindOrAddObservedComponent adds, set up as Record mode sets it up.
	FObservedComponent& Entry = Manager.GetObservedComponents().AddDefaulted_GetRef();
	AActor* Owner = Component.GetOwner();
	Entry.SoftComponentRef.PathToComponent = Component.GetPathName(Owner);
	Entry.SoftComponentRef.OtherActor = Owner;
	Entry.CacheName = Name;
	Entry.bIsSimulating = Component.IsSimulatingPhysics();
#if MCP_HAS_CHAOS_OBSERVED_NOTIFY_BREAKS
	// A recording reads the breaks the proxy reports; the entry keeps the component's own setting to restore. Where the
	// entry has no such field (FeatureDetection.json CHAOS_OBSERVED_NOTIFY_BREAKS), the cache adapter reads the solver's
	// cluster breakings itself and the component is left as it is.
	if (UGeometryCollectionComponent* Geometry = Cast<UGeometryCollectionComponent>(&Component))
	{
		Entry.bHasNotifyBreaks = Geometry->bNotifyBreaks;
		Geometry->SetNotifyBreaks(true);
	}
#endif
#endif
}

} // namespace McpSimCache
#endif
