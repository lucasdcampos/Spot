// A patch of water: the same grid of cells for every patch of a quadtree over the water's rectangle, placed and sized by
// its instance and raised by the sea's larger waves, which are Gerstner's: points that go round in circles, so crests
// gather and troughs spread. Vertices slide toward the next level's grid, every other one onto its neighbor, as the
// distance nears the level's range, so a patch meets its coarser neighbors without cracks, and waves too short for the
// cells of the patch fade out (their share of the slope goes to the roughness) so far water does not shimmer.
#include "surface_frame.hlsl"

#define WATER_LARGE_WAVES 24
// What the groups of a wave do to its height; the same as GroupGain and GroupFloor in water_waves.cpp.
#define WATER_GROUP_GAIN 1.58
#define WATER_GROUP_FLOOR 0.3

cbuffer Water : register(b1, space1) {
    // The rectangle's first corner along X and Z in the world, and its size along each of its two axes.
    float4 rectOrigin;
    // Its axes along X and Z in the world: the first's in xy and the second's in zw.
    float4 rectAxes;
    // The water's level, the cells along a patch, and the point the waves' positions are relative to.
    float4 levels;
    // Where the waves converge, when they do: the point along X and Z, how much wider along X than Z its ellipses are,
    // and 1 when they do.
    float4 radial;
    // Direction, wavenumber and amplitude of each wave; then the phase at the origin, how much it gathers, and the phases
    // of its two bands.
    float4 waveA[WATER_LARGE_WAVES];
    float4 waveB[WATER_LARGE_WAVES];
    // For waves that converge on a point, the two bands whose product sets where each wave is strong: their wavenumber
    // vectors along X and Z, the first's in xy and the second's in zw; and how far each moves the wave's crests.
    float4 waveC[WATER_LARGE_WAVES];
    float4 waveD[WATER_LARGE_WAVES];
};

struct Input {
    // The vertex's cell coordinates along the patch.
    float2 cell : TEXCOORD0;
    // The patch's first corner in the rectangle's own coordinates, and its size along each axis.
    float4 node : TEXCOORD1;
    // The distances over which it slides to the next level.
    float4 morph : TEXCOORD2;
};

struct Output {
    float4 position : SV_Position;
    float3 worldPosition : TEXCOORD0;
    // Where the point is at rest, and how steep the larger waves make the surface there.
    float4 detail : TEXCOORD1;
    // How gathered the surface is (1 for flat, under 0 where crests fold), and the slope variance the cells could not
    // resolve.
    float2 extra : TEXCOORD2;
};

Output main(Input input) {
    const float cells = levels.y;
    float2 local = input.cell;
    float2 along = input.node.xy + local / cells * input.node.zw;
    float2 clamped = clamp(along, 0.0, rectOrigin.zw);
    float2 rest = rectOrigin.xy + rectAxes.xy * clamped.x + rectAxes.zw * clamped.y;
    const float distance = length(lodView.xyz - float3(rest.x, levels.x, rest.y));
    const float morph = saturate((distance - input.morph.x) / max(input.morph.y - input.morph.x, 1e-3));
    local -= frac(local * 0.5) * 2.0 * morph;
    along = input.node.xy + local / cells * input.node.zw;
    clamped = clamp(along, 0.0, rectOrigin.zw);
    rest = rectOrigin.xy + rectAxes.xy * clamped.x + rectAxes.zw * clamped.y;
    const float cell = input.node.z / cells * (1.0 + morph);
    const float2 relative = rest - levels.zw;
    // Waves that go to a point: how far the vertex is from it in ellipses and which way that grows.
    const bool converging = radial.w > 0.5;
    const float2 delta = rest - radial.xy;
    const float2 ellipse = float2(delta.x / radial.z, delta.y);
    const float radius = max(length(ellipse), 1.0);
    const float2 gradientRadius = float2(ellipse.x / radial.z, ellipse.y) / radius;

    float height = 0.0;
    float2 offset = 0.0;
    float2 c = 0.0;
    float sxx = 0.0;
    float sxz = 0.0;
    float szz = 0.0;
    float lost = 0.0;
    [unroll] for (int i = 0; i < WATER_LARGE_WAVES; ++i) {
        const float4 a = waveA[i];
        const float4 b = waveB[i];
        const float waveLength = 6.2831853 / a.z;
        // The cells resolve a wave when it is a few cells long, and not at all when it is two.
        const float resolved = saturate((waveLength / cell - 2.0) * 0.5);
        const float ak = a.w * a.z;
        lost += ak * ak * (1.0 - resolved * resolved) * 0.5;
        // The way its phase grows, which is the way it goes, and the phase.
        float2 phaseDirection = a.xy;
        float theta = a.z * dot(a.xy, relative) + b.x;
        float gain = 1.0;
        if (converging) {
            // Its groups: two bands over the water, whose product is where the wave is strong, and whose sines bend its
            // crests off the way to the point. They are the CPU's, in WaterWaves::Sample().
            const float4 bands = waveC[i];
            const float2 meander = waveD[i].xy;
            float sineA;
            float cosineA;
            float sineB;
            float cosineB;
            sincos(dot(bands.xy, delta) + b.z, sineA, cosineA);
            sincos(dot(bands.zw, delta) + b.w, sineB, cosineB);
            const float groups = (0.5 + 0.5 * cosineA) * (0.5 + 0.5 * cosineB);
            gain = WATER_GROUP_GAIN * lerp(WATER_GROUP_FLOOR, 1.0, smoothstep(0.03, 0.5, groups));
            phaseDirection = -(gradientRadius + (meander.x * cosineA) * bands.xy + (meander.y * cosineB) * bands.zw);
            theta = -a.z * (radius + meander.x * sineA + meander.y * sineB) + b.x;
        }
        const float2 direction = phaseDirection / max(length(phaseDirection), 1e-4);
        float s;
        float k;
        sincos(theta, s, k);
        const float amplitude = a.w * resolved * gain;
        const float steep = amplitude * a.z;
        height += amplitude * s;
        offset += direction * (b.y * amplitude * k);
        c += phaseDirection * (steep * k);
        const float q = b.y * steep * s;
        sxx += q * direction.x * direction.x;
        sxz += q * direction.x * direction.y;
        szz += q * direction.y * direction.y;
    }
    const float gathering = (1.0 - sxx) * (1.0 - szz) - sxz * sxz;
    const float safe = max(gathering, 0.2);

    Output output;
    output.worldPosition = float3(rest.x + offset.x, levels.x + height, rest.y + offset.y);
    output.detail = float4(rest, (c.x * (1.0 - szz) + c.y * sxz) / safe, (c.y * (1.0 - sxx) + c.x * sxz) / safe);
    output.extra = float2(gathering, lost);
    precise float4 clip = mul(viewProjection, float4(output.worldPosition, 1.0));
    output.position = clip;
    return output;
}
