// Copyright (c) 2025 EngineWire Contributors
//
// A Chaos cache's channels read as position series (McpSimCache.h): cloth and flesh record positions as channels, rich
// curves or, where the engine compresses them, compressed curves sampled at the rate they were compressed with.

#include "SimCache/McpSimCache.h"

#if MCP_HAS_SIM_CACHE
#include "Chaos/ChaosCache.h"

namespace McpSimCache
{
namespace
{
// The particle a channel curve was recorded for: the cache's own map where it has one, else the curve's index, as an
// engine without the map stores one curve per particle in particle order.
int32 ParticleOfCurve(const UChaosCache& Cache, int32 Curve)
{
#if MCP_HAS_SIM_CACHE_CHANNEL_CURVE_TO_PARTICLE
	return Cache.ChannelCurveToParticle.IsValidIndex(Curve) ? Cache.ChannelCurveToParticle[Curve] : Curve;
#else
	return Curve;
#endif
}

} // namespace

// Cloth and flesh keep positions as three channels with one curve per particle.
void ReadChannels(const UChaosCache& Cache, FCache& Out)
{
	const FRichCurves* X = Cache.ChannelsTracks.Find(TEXT("PositionX"));
	const FRichCurves* Y = Cache.ChannelsTracks.Find(TEXT("PositionY"));
	const FRichCurves* Z = Cache.ChannelsTracks.Find(TEXT("PositionZ"));
#if MCP_HAS_SIM_CACHE_COMPRESSED_CHANNELS
	const FCompressedRichCurves* CX = Cache.CompressedChannelsTracks.Find(TEXT("PositionX"));
	const FCompressedRichCurves* CY = Cache.CompressedChannelsTracks.Find(TEXT("PositionY"));
	const FCompressedRichCurves* CZ = Cache.CompressedChannelsTracks.Find(TEXT("PositionZ"));
	const int32 Curves = X && Y && Z ? X->RichCurves.Num() : (CX && CY && CZ ? CX->CompressedRichCurves.Num() : 0);
#else
	const int32 Curves = X && Y && Z ? X->RichCurves.Num() : 0;
#endif
	Out.ChannelParticles = Curves;
	for (int32 Curve = 0; Curve < Curves; ++Curve)
	{
		FSeries& Series = Out.Series.AddDefaulted_GetRef();
		Series.Particle = ParticleOfCurve(Cache, Curve);
		Series.bChannel = true;
		if (X && Y && Z && Y->RichCurves.IsValidIndex(Curve) && Z->RichCurves.IsValidIndex(Curve))
		{
			for (const FRichCurveKey& Key : X->RichCurves[Curve].GetConstRefOfKeys())
			{
				Series.Times.Add(Key.Time);
				Series.Positions.Add(FVector(Key.Value, Y->RichCurves[Curve].Eval(Key.Time), Z->RichCurves[Curve].Eval(Key.Time)));
			}
		}
#if MCP_HAS_SIM_CACHE_COMPRESSED_CHANNELS
		else if (CX && CY && CZ && CX->CompressedRichCurves.IsValidIndex(Curve) && CY->CompressedRichCurves.IsValidIndex(Curve) && CZ->CompressedRichCurves.IsValidIndex(Curve))
		{
			// Compressed curves keep no keys to read: sampled at the rate they were compressed with.
			const double Step = FMath::Max<double>(Cache.ChannelsCompressionSampleRate, 1.0 / 240.0);
			for (double Time = 0.0; Time <= Cache.RecordedDuration + 1.0e-4; Time += Step)
			{
				Series.Times.Add(Time);
				Series.Positions.Add(FVector(CX->CompressedRichCurves[Curve].Eval(Time), CY->CompressedRichCurves[Curve].Eval(Time),
					CZ->CompressedRichCurves[Curve].Eval(Time)));
			}
		}
#endif
	}
	for (const TPair<FName, FRichCurves>& Channel : Cache.ChannelsTracks)
	{
		Out.Channels.AddUnique(Channel.Key.ToString());
		for (int32 Curve = 0; Curve < Channel.Value.RichCurves.Num(); ++Curve)
		{
			for (const FRichCurveKey& Key : Channel.Value.RichCurves[Curve].GetConstRefOfKeys())
			{
				++Out.Keys;
				if (!FMath::IsFinite(Key.Value) && Out.NonFinite++ == 0)
				{
					Out.NonFiniteParticle = ParticleOfCurve(Cache, Curve);
				}
			}
		}
	}
#if MCP_HAS_SIM_CACHE_COMPRESSED_CHANNELS
	for (const TPair<FName, FCompressedRichCurves>& Channel : Cache.CompressedChannelsTracks)
	{
		Out.Channels.AddUnique(Channel.Key.ToString());
	}
#endif
}
} // namespace McpSimCache
#endif
