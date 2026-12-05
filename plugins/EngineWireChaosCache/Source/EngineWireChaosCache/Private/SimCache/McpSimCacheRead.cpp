// Copyright (c) 2025 EngineWire Contributors
//
// A Chaos cache read as position series, and verify_sim_cache's checks on them: a cache that holds nothing, values that
// are not numbers, frames the recording dropped, and particles that moved faster than a body plausibly can (the
// solver exploded). Nothing in the cache is changed.

#include "SimCache/McpSimCache.h"

#if MCP_HAS_SIM_CACHE
#include "Algo/BinarySearch.h"
#include "Chaos/Adapters/CacheAdapter.h"
#include "Chaos/CacheCollection.h"
#include "Chaos/ChaosCache.h"
#include "Components/PrimitiveComponent.h"
#include "Features/IModularFeatures.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"

namespace McpSimCache
{
namespace
{
bool Finite(const FVector3f& Value) { return FMath::IsFinite(Value.X) && FMath::IsFinite(Value.Y) && FMath::IsFinite(Value.Z); }

// Steps between keys, top speed and stillness, over every series.
void Measure(FCache& Out)
{
	TArray<double> Steps;
	for (const FSeries& Series : Out.Series)
	{
		FBox Range(ForceInit);
		for (int32 Key = 0; Key < Series.Times.Num(); ++Key)
		{
			Range += Series.Positions[Key];
			// The engine keeps only the ends of a run of equal transforms (FParticleTransformTrack::Compress): a step
			// between two equal positions is a body at rest, not a frame the recording missed.
			if (Key == 0 || FVector::Dist(Series.Positions[Key], Series.Positions[Key - 1]) <= 1.0e-3)
			{
				continue;
			}
			const double Step = Series.Times[Key] - Series.Times[Key - 1];
			Steps.Add(Step);
			if (Step > Out.LongestStep)
			{
				Out.LongestStep = Step;
				Out.LongestStepAt = Series.Times[Key - 1];
			}
			const double Speed = Step > 1.0e-6 ? FVector::Dist(Series.Positions[Key], Series.Positions[Key - 1]) / Step : 0.0;
			if (FMath::IsFinite(Speed) && Speed > Out.TopSpeed)
			{
				Out.TopSpeed = Speed;
				Out.TopSpeedParticle = Series.Particle;
				Out.TopSpeedAt = Series.Times[Key];
			}
		}
		Out.Still += Series.Times.Num() && Range.GetSize().GetMax() <= 0.1 ? 1 : 0;
	}
	if (Steps.Num())
	{
		Steps.Sort();
		Out.MedianStep = Steps[Steps.Num() / 2];
	}
}

// The engine's cache adapter for Class: a direct one first, then one for a base class, lowest priority value first.
Chaos::FComponentCacheAdapter* AdapterFor(UClass* Class)
{
	Chaos::FComponentCacheAdapter* Best = nullptr;
	bool bBestDirect = false;
	for (Chaos::FComponentCacheAdapter* Adapter : IModularFeatures::Get().GetModularFeatureImplementations<Chaos::FComponentCacheAdapter>(Chaos::FComponentCacheAdapter::FeatureName))
	{
		const Chaos::FComponentCacheAdapter::SupportType Support = Adapter ? Adapter->SupportsComponentClass(Class) : Chaos::FComponentCacheAdapter::SupportType::None;
		const bool bDirect = Support == Chaos::FComponentCacheAdapter::SupportType::Direct;
		if (Support != Chaos::FComponentCacheAdapter::SupportType::None
			&& (!Best || (bDirect && !bBestDirect) || (bDirect == bBestDirect && Adapter->GetPriority() < Best->GetPriority())))
		{
			Best = Adapter;
			bBestDirect = bDirect;
		}
	}
	return Best;
}
} // namespace

FVector FSeries::At(double Time) const
{
	if (Times.IsEmpty())
	{
		return FVector::ZeroVector;
	}
	const int32 Upper = Algo::UpperBound(Times, static_cast<float>(Time));
	if (Upper <= 0 || Upper >= Times.Num())
	{
		return Positions[FMath::Clamp(Upper, 0, Times.Num() - 1)];
	}
	const double Span = Times[Upper] - Times[Upper - 1];
	return FMath::Lerp(Positions[Upper - 1], Positions[Upper], Span > 1.0e-9 ? (Time - Times[Upper - 1]) / Span : 0.0);
}

FCache Read(const UChaosCache& Cache)
{
	FCache Out;
	Out.Name = Cache.GetName();
	const UObject* Template = Cache.GetSpawnableTemplate().DuplicatedTemplate;
	Out.Component = Template ? Template->GetClass()->GetName() : FString();
	Out.Duration = Cache.RecordedDuration;
	Out.Frames = Cache.NumRecordedFrames;
	Out.TransformTracks = Cache.ParticleTracks.Num();
	for (int32 Track = 0; Track < Cache.ParticleTracks.Num(); ++Track)
	{
		const FParticleTransformTrack& Data = Cache.ParticleTracks[Track].TransformData;
		const int32 Particle = Cache.TrackToParticle.IsValidIndex(Track) ? Cache.TrackToParticle[Track] : Track;
		FSeries& Series = Out.Series.AddDefaulted_GetRef();
		Series.Particle = Particle;
		const TArray<FVector3f>& Pos = Data.RawTransformTrack.PosKeys;
		for (int32 Key = 0; Key < Data.KeyTimestamps.Num() && Pos.Num(); ++Key)
		{
			const FVector3f& At = Pos[FMath::Min(Key, Pos.Num() - 1)];
			const FQuat4f& Rot = Data.RawTransformTrack.RotKeys.Num() ? Data.RawTransformTrack.RotKeys[FMath::Min(Key, Data.RawTransformTrack.RotKeys.Num() - 1)] : FQuat4f::Identity;
			if ((!Finite(At) || !FMath::IsFinite(Rot.X + Rot.Y + Rot.Z + Rot.W)) && Out.NonFinite++ == 0)
			{
				Out.NonFiniteParticle = Particle;
			}
			Series.Times.Add(Data.KeyTimestamps[Key]);
			Series.Positions.Add(FVector(At));
		}
		Out.Keys += Data.KeyTimestamps.Num();
	}
	ReadChannels(Cache, Out);
	Measure(Out);
	return Out;
}

TOptional<bool> PlaysOn(UPrimitiveComponent& Component, UChaosCache& Cache)
{
	Chaos::FComponentCacheAdapter* Adapter = AdapterFor(Component.GetClass());
	return Adapter ? TOptional<bool>(Adapter->ValidForPlayback(&Component, &Cache)) : TOptional<bool>();
}

bool Cacheable(const UPrimitiveComponent& Component) { return AdapterFor(Component.GetClass()) != nullptr; }

UChaosCacheCollection* LoadCollection(const FString& Path)
{
	return Path.IsEmpty() ? nullptr : Cast<UChaosCacheCollection>(McpHandlerUtils::ResolveObjectFromPath(Path));
}

TArray<FCache> ReadAll(const UChaosCacheCollection& Collection, const FString& Only)
{
	TArray<FCache> Out;
	for (const UChaosCache* Cache : Collection.GetCaches())
	{
		if (Cache && (Only.IsEmpty() || Cache->GetName() == Only))
		{
			Out.Add(Read(*Cache));
		}
	}
	return Out;
}

TSharedPtr<FJsonObject> Verify(const FString& Collection, const TArray<FCache>& Caches, double MaxSpeedCmS)
{
	using McpFindings::Finding;
	TArray<TSharedPtr<FJsonValue>> Problems, Notes, Rows;
	TArray<FString> Empty, NonFinite, Dropped, Fast, Still, Short;
	for (const FCache& Cache : Caches)
	{
		const FString Name = Cache.Name;
		if (Cache.Frames == 0 || Cache.Keys == 0)
		{
			Empty.Add(Name);
		}
		if (Cache.NonFinite)
		{
			NonFinite.Add(FString::Printf(TEXT("%s particle %d (%d values)"), *Name, Cache.NonFiniteParticle, Cache.NonFinite));
		}
		if (Cache.MedianStep > 0.0 && Cache.LongestStep > 4.0 * Cache.MedianStep && Cache.LongestStep > Cache.MedianStep + 0.02)
		{
			Dropped.Add(FString::Printf(TEXT("%s: %.3f s without a frame at %.2f s (frames every %.3f s)"), *Name, Cache.LongestStep, Cache.LongestStepAt, Cache.MedianStep));
		}
		if (Cache.TopSpeed > MaxSpeedCmS)
		{
			Fast.Add(FString::Printf(TEXT("%s particle %d at %.0f cm/s, %.2f s in"), *Name, Cache.TopSpeedParticle, Cache.TopSpeed, Cache.TopSpeedAt));
		}
		if (Cache.Series.Num() && Cache.Still == Cache.Series.Num())
		{
			Still.Add(Name);
		}
		if (Cache.Keys && Cache.Duration < 0.25)
		{
			Short.Add(Name);
		}
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("cache"), Name);
		Row->SetStringField(TEXT("component"), Cache.Component);
		Row->SetNumberField(TEXT("durationSeconds"), McpFindings::Round(Cache.Duration, 0.001));
		Row->SetNumberField(TEXT("frames"), Cache.Frames);
		Row->SetNumberField(TEXT("particles"), Cache.Series.Num());
		Row->SetNumberField(TEXT("transformTracks"), Cache.TransformTracks);
		Row->SetNumberField(TEXT("channelParticles"), Cache.ChannelParticles);
		Row->SetNumberField(TEXT("keys"), static_cast<double>(Cache.Keys));
		Row->SetNumberField(TEXT("frameStepSeconds"), McpFindings::Round(Cache.MedianStep, 0.0001));
		Row->SetNumberField(TEXT("topSpeedCmS"), McpFindings::Round(Cache.TopSpeed, 1.0));
		Row->SetNumberField(TEXT("stillParticles"), Cache.Still);
		TArray<TSharedPtr<FJsonValue>> Channels;
		for (const FString& Channel : Cache.Channels)
		{
			Channels.Add(MakeShared<FJsonValueString>(Channel));
		}
		Row->SetArrayField(TEXT("channels"), Channels);
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	McpFindings::Finding(Problems, TEXT("empty"), Empty.Num(), TEXT("Caches that hold no frames: nothing was recorded, so playback has nothing to play."), Empty);
	McpFindings::Finding(Problems, TEXT("non_finite"), NonFinite.Num(), TEXT("Positions or rotations that are not numbers: the solver blew up while recording."), NonFinite);
	McpFindings::Finding(Problems, TEXT("dropped_frames"), Dropped.Num(), TEXT("Gaps far longer than the recording's frame step: playback interpolates straight across them."), Dropped);
	McpFindings::Finding(Problems, TEXT("explosion"), Fast.Num(), FString::Printf(TEXT("Particles faster than %.0f cm/s: an explosion or a teleport, not motion."), MaxSpeedCmS), Fast);
	McpFindings::Finding(Notes, TEXT("nothing_moved"), Still.Num(), TEXT("Caches in which no particle moved a millimetre: the component did not simulate, or rested throughout."), Still);
	McpFindings::Finding(Notes, TEXT("short"), Short.Num(), TEXT("Caches shorter than a quarter of a second."), Short);

	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Result->SetStringField(TEXT("collection"), Collection);
	Result->SetNumberField(TEXT("caches"), Caches.Num());
	Result->SetArrayField(TEXT("problems"), Problems);
	Result->SetArrayField(TEXT("notes"), Notes);
	Result->SetArrayField(TEXT("rows"), Rows);
	return Result;
}
} // namespace McpSimCache
#endif
