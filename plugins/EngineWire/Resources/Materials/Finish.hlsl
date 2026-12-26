// The finish (process_asset finish): the body of M_Finish's one Custom node. McpFinishMaterial.cpp reads this file, wires what it reads and
// writes, and builds the material anew when a byte of it changes.
//   in:  Mask and Height (what mesh_masks bakes: r 1 open, g and b 0 at an edge and in a crack, rising evenly with the way from
//        there; 0 at the foot to 1 at the top; all 1 without vertex colours), Place (cm, the model's own space), Normal and Eye (world, toward the camera), Exposure (undoes the camera's), Color
//        WearColor DirtColor GlowColor, Metal Rough WearMetal Wear Dirt Grain GrainScale Vary Light
//   out: base colour as the result, OutMetal OutRough OutNormal OutOpen OutGlow
struct FCraft
{
	float Hash(float3 P) { P = frac(P * 0.1031); P += dot(P, P.zyx + 31.32); return frac((P.x + P.y) * P.z); }
	float Noise(float3 P)
	{
		float3 I = floor(P), F = frac(P);
		F = F * F * (3.0 - 2.0 * F);
		return lerp(lerp(lerp(Hash(I), Hash(I + float3(1, 0, 0)), F.x), lerp(Hash(I + float3(0, 1, 0)), Hash(I + float3(1, 1, 0)), F.x), F.y),
			lerp(lerp(Hash(I + float3(0, 0, 1)), Hash(I + float3(1, 0, 1)), F.x), lerp(Hash(I + float3(0, 1, 1)), Hash(I + float3(1, 1, 1)), F.x), F.y), F.z);
	}
	float3 Slope(float3 P)
	{
		const float E = 0.1;
		float A = Noise(P);
		return float3(Noise(P + float3(E, 0, 0)) - A, Noise(P + float3(0, E, 0)) - A, Noise(P + float3(0, 0, E)) - A) / E;
	}
};
FCraft C;
float3 P = Place * GrainScale;
float Coarse = C.Noise(P * 0.35 + 7.0), Fine = C.Noise(P * 4.1 + 3.0);
float Speckle = C.Noise(P) * 0.55 + Fine * 0.45;
float Open = pow(saturate(Mask.r), 1.3), Edge = 1.0 - saturate(Mask.g), Crack = 1.0 - saturate(Mask.b);
// Paint goes where hands and knocks reach: a fine line at the very rim, and beside it a breath of wear; dirt stays where no cloth reaches.
float Worn = saturate(smoothstep(0.87, 0.96, Edge + (Speckle - 0.5) * 0.12) + 0.3 * saturate((Edge - 0.76 + (Speckle - 0.5) * 0.4) * 3.0)) * Wear;
// It gathers at the foot too, and what stands on a floor is darker there.
float Foot = pow(1.0 - saturate(Height), 3.0);
float Dirty = saturate((1.0 - Open) * 1.5 - 0.12 + Crack * 0.35 + Foot * 0.3 + (Coarse - 0.5) * 0.35) * Dirt;
float3 Base = Color.rgb * lerp(1.0, 0.78 + 0.44 * Speckle, Grain) * lerp(1.0, 0.84 + 0.2 * saturate(Height), Dirt);
// Brighter or darker, warmer or cooler from place to place, so that two copies of one thing are never quite alike.
float3 World = LWCToFloat(GetWorldPosition(Parameters));
float Bright = (C.Noise(World * 0.0034 + 3.1) - 0.5) * 1.3 + (C.Noise(World * 0.0123 + 7.7) - 0.5) * 0.7, Warm = C.Noise(World * 0.0021 + 19.0) - 0.5;
Base *= saturate(1.0 + Vary * (Bright * float3(0.62, 0.5, 0.42) + Warm * float3(0.42, 0.02, -0.4))) * lerp(1.0, 1.12, Vary);
Base = lerp(Base, DirtColor.rgb, Dirty);
Base = lerp(Base, WearColor.rgb * (0.85 + 0.3 * Fine), Worn);
OutMetal = saturate(lerp(Metal * (1.0 - 0.7 * Dirty), WearMetal, Worn));
OutRough = clamp(Rough + (Speckle - 0.5) * 0.35 * Grain + Dirty * 0.3 - Worn * 0.12, 0.05, 1.0);
// The engine turns only a tangent space normal round on the back of a two-sided surface.
float Scale = max(0.0001, length(TransformLocalVectorToWorld(Parameters, float3(0.577, 0.577, 0.577)))); // the relief of a scaled actor stays as deep
float3 Relief = TransformLocalVectorToWorld(Parameters, C.Slope(P * 0.6) * 0.6 + C.Slope(P * 2.6) * 0.4) / Scale;
float3 Bent = normalize(Normal * Parameters.TwoSidedSign - 0.1 * Grain * Relief);
OutNormal = Bent;
OutOpen = Open;
// A studio's lamps and walls in the surface: a scene seldom gives a prop anything to reflect.
float3 R = reflect(-Eye, Bent);
float Soft = lerp(0.02, 0.45, OutRough);
float Key = smoothstep(0.82 - Soft, 0.88 + Soft, dot(R, normalize(float3(-0.45, 0.60, 0.66))));
float Fill = smoothstep(0.86 - Soft, 0.92 + Soft, dot(R, normalize(float3(0.78, 0.45, 0.32))));
float Back = smoothstep(0.82 - Soft, 0.94 + Soft, dot(R, normalize(float3(0.12, -0.86, 0.50))));
float Away = (R.z - 0.06) / (0.12 + Soft);
float Horizon = exp(-Away * Away);
float3 Studio = lerp(float3(0.05, 0.05, 0.07), float3(0.40, 0.48, 0.68), smoothstep(-0.3, 1.0, R.z));
Studio += Key * float3(2.2, 2.0, 1.7) + Fill * float3(0.7, 0.9, 1.4) + Back * float3(1.1, 0.8, 1.3) + Horizon * float3(0.42, 0.40, 0.46);
float3 F0 = lerp(float3(0.04, 0.04, 0.04), Base, OutMetal);
float Rim = pow(1.0 - saturate(dot(Bent, Eye)), 5.0);
OutGlow = Studio * (F0 + (1.0 - F0) * Rim * (1.0 - OutRough)) * Light * Exposure * lerp(0.2, 1.0, Open) * (1.0 - 0.5 * OutRough) + GlowColor.rgb;
return Base * lerp(1.0, Open, 0.6);
