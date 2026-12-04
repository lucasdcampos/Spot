// A patch of terrain: the same grid of cells for every patch, placed and sized by its instance, raised by the heights.
// Vertices slide toward the next level's grid, every other one onto its neighbor, as the distance nears the level's
// range, so a patch meets its coarser neighbors without cracks; skirt vertices hang below the edges.
#include "surface_frame.hlsl"

cbuffer Terrain : register(b1, space1) {
    // The first sample's X and Z, then the heightmap's columns and rows.
    float4 placement;
    // The size of a cell along X and Z, then the cells of a patch along each side.
    float4 grid;
    // The camera levels of detail follow, in xyz.
    float4 lodCamera;
};

// The heights in the world, row after row.
StructuredBuffer<float> heights : register(t0, space0);

struct Input {
    // The vertex's cell coordinates, and 1 for a skirt's.
    float3 cell : TEXCOORD0;
    // The patch's first corner along X and Z, and its size along each.
    float4 node : TEXCOORD1;
    // The distances over which it slides to the next level, and how far its skirts hang.
    float4 morph : TEXCOORD2;
};

struct Output {
    float4 position : SV_Position;
    float3 worldPosition : TEXCOORD0;
};

float LoadHeight(int x, int z) {
    const int2 last = int2(placement.zw) - 1;
    const int2 at = clamp(int2(x, z), int2(0, 0), last);
    return heights[at.y * (int)placement.z + at.x];
}

// As the heightmap and physics interpolate it: each cell split from its first corner to the opposite one.
float SampleHeight(float2 position) {
    const float2 last = placement.zw - 1.0;
    const float2 at = clamp((position - placement.xy) / grid.xy, 0.0, last);
    const int2 cell = min(int2(at), int2(last) - 1);
    const float2 f = at - float2(cell);
    const float h00 = LoadHeight(cell.x, cell.y);
    const float h11 = LoadHeight(cell.x + 1, cell.y + 1);
    if (f.y >= f.x) {
        const float h01 = LoadHeight(cell.x, cell.y + 1);
        return h00 + f.y * (h01 - h00) + f.x * (h11 - h01);
    }
    const float h10 = LoadHeight(cell.x + 1, cell.y);
    return h00 + f.y * (h11 - h10) + f.x * (h10 - h00);
}

Output main(Input input) {
    const float cells = grid.z;
    const float2 local = input.cell.xy;
    float2 position = input.node.xy + local / cells * input.node.zw;
    const float distance = length(lodCamera.xyz - float3(position.x, SampleHeight(position), position.y));
    const float morph = saturate((distance - input.morph.x) / max(input.morph.y - input.morph.x, 1e-3));
    const float2 coarse = local - frac(local * 0.5) * 2.0 * morph;
    position = input.node.xy + coarse / cells * input.node.zw;
    const float height = SampleHeight(position) - input.cell.z * input.morph.z;

    Output output;
    output.worldPosition = float3(position.x, height, position.y);
    precise float4 clip = mul(viewProjection, float4(output.worldPosition, 1.0));
    output.position = clip;
    return output;
}
