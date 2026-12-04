#include "mesh_input.hlsl"
#include "surface_lighting.hlsl"
#include "material_detail.hlsl"

// The material's textures, in the surface's own slots, white where it has none.
#define baseColorTexture surfaceTexture0
#define baseColorSampler surfaceSampler0
#define metallicRoughnessTexture surfaceTexture1
#define metallicRoughnessSampler surfaceSampler1
#define normalTexture surfaceTexture2
#define normalSampler surfaceSampler2
#define occlusionTexture surfaceTexture3
#define occlusionSampler surfaceSampler3
#define emissiveTexture surfaceTexture4
#define emissiveSampler surfaceSampler4

cbuffer Material : register(b1, space3) {
    float4 baseColor;
    // Light the surface gives off itself.
    float4 emissive;
    float metallic;
    float roughness;
    // 0 when there is no normal map.
    float normalScale;
    float occlusionStrength;
    // 1 for double-sided materials.
    float doubleSided;
    // Positive to project the textures from world space, or the mesh's (see TextureSpace), repeating every this many
    // units, instead of using the UVs.
    float worldTextureSize;
    // 0 for opaque, 1 for cutout and 2 for transparent surfaces, and the alpha below which cutout pixels are dropped.
    float alphaMode;
    float alphaCutoff;
    // Alpha of the ORM texture stores sqrt(normal variance) when x is 1.
    float4 mipFiltering;
    // Light through the thin surface in x (double-sided only), the lacquer layer in y, its roughness in z, and the
    // slow world-space albedo variation in w.
    float4 surfaceLayer;
    // The finer world-projected normal sample's strength in x and its world size in y (0 for a quarter of the base
    // world texture size), and in z how much light from all around is kept from the inside of a crown.
    float4 detailNormal;
};

// The tangent frame the world-projected textures use, laid onto the surface: the projection's axes, turned to the
// world and made perpendicular to the normal again.
void GetWorldTangentFrame(float3 normal, MeshFragmentInput input, out float3 tangent, out float3 bitangent) {
    const float3 facing = abs(input.textureNormal);
    if (facing.x >= facing.y && facing.x >= facing.z) {
        tangent = float3(0.0, 0.0, 1.0);
        bitangent = float3(0.0, 1.0, 0.0);
    } else if (facing.y >= facing.z) {
        tangent = float3(1.0, 0.0, 0.0);
        bitangent = float3(0.0, 0.0, -1.0);
    } else {
        tangent = float3(1.0, 0.0, 0.0);
        bitangent = float3(0.0, 1.0, 0.0);
    }
    // Turned from the projection's axes to the world's, then laid onto the surface, which they lean out of on
    // slopes.
    const float3x3 axes = float3x3(input.textureAxisX, input.textureAxisY, input.textureAxisZ);
    tangent = mul(tangent, axes);
    bitangent = mul(bitangent, axes);
    AlignDetailFrame(normal, tangent, bitangent);
}

// Tilts the normal as the normal map says, in the tangent space of the surface: along the mesh's tangents, or for
// projected textures along the axes GetWorldUv() lays them out on, with the bitangent toward lower v as on meshes.
float3 ApplyNormalMap(float3 normal, float4 tangent, float2 uv, float2 uvDx, float2 uvDy, MeshFragmentInput input) {
    if (normalScale <= 0.0) {
        return normal;
    }
    float3 t;
    float3 b;
    if (worldTextureSize > 0.0) {
        GetWorldTangentFrame(normal, input, t, b);
    } else {
        if (dot(tangent.xyz, tangent.xyz) < 1e-8) {
            return normal;
        }
        // Interpolation bends the tangent away from the normal, so it is made perpendicular again.
        t = normalize(tangent.xyz - normal * dot(normal, tangent.xyz));
        b = cross(normal, t) * (tangent.w < 0.0 ? -1.0 : 1.0);
    }
    float3 mapped = normalTexture.SampleGrad(normalSampler, uv, uvDx, uvDy).xyz * 2.0 - 1.0;
    mapped.xy *= normalScale;
    return normalize(t * mapped.x + b * mapped.y + normal * mapped.z);
}

// Tilts the normal a little more by a second, finer sample of the normal map, world-projected like the base one,
// which keeps close views of terrain detailed. It fades out where a pixel covers more than a few of its repeats,
// past which it would shimmer.
float3 ApplyDetailNormal(float3 normal, MeshFragmentInput input, out float variance) {
    variance = 0.0;
    const float size = detailNormal.y > 0.0 ? detailNormal.y : worldTextureSize * 0.25;
    const float2 detailUv = GetWorldUv(input.texturePosition, normalize(input.textureNormal), size);
    const float2 dx = ddx(detailUv);
    const float2 dy = ddy(detailUv);
    const float fade = GetDetailNormalFade(dx, dy);
    if (fade <= 0.0) {
        return normal;
    }
    float3 t;
    float3 b;
    GetWorldTangentFrame(normal, input, t, b);
    const float3 mapped = normalTexture.SampleGrad(normalSampler, detailUv, dx, dy).xyz * 2.0 - 1.0;
    const float strength = detailNormal.x * fade;
    const float encodedVariance = metallicRoughnessTexture.SampleGrad(metallicRoughnessSampler, detailUv, dx, dy).a;
    variance = encodedVariance * encodedVariance * mipFiltering.x * strength * strength;
    return normalize(normal + (t * mapped.x + b * mapped.y) * strength);
}

float4 main(MeshFragmentInput input) : SV_Target0 {
    const float3 surfaceNormal = normalize(input.normal);
    const float2 uv = GetMeshUv(input, worldTextureSize);
    // Preserve derivatives before alpha clipping so surviving leaf edges use the same normal-map mip levels.
    const float2 uvDx = ddx(uv);
    const float2 uvDy = ddy(uv);
    float4 albedo = baseColorTexture.Sample(baseColorSampler, uv) * baseColor;
    if (surfaceLayer.w > 0.0) {
        // A slow world-space shift of the albedo, about every eight texture repeats, breaks up tiled patterns.
        albedo.rgb = saturate(albedo.rgb * GetMaterialMacroVariation(input.worldPosition, worldTextureSize, surfaceLayer.w));
    }
    float3 normal = ApplyNormalMap(surfaceNormal, input.tangent, uv, uvDx, uvDy, input);
    float detailVariance = 0.0;
    if (detailNormal.x > 0.0 && worldTextureSize > 0.0 && normalScale > 0.0) {
        normal = ApplyDetailNormal(normal, input, detailVariance);
    }
    const float normalVariance = GetSpecularNormalVariance(normal);
    if (alphaMode > 0.5 && alphaMode < 1.5 && albedo.a < alphaCutoff) {
        discard;
    }
    const float4 metallicRoughness = metallicRoughnessTexture.SampleGrad(metallicRoughnessSampler, uv, uvDx, uvDy);
    const float enabledNormalScale = max(normalScale, 0.0);
    const float mipVariance = metallicRoughness.a * metallicRoughness.a * mipFiltering.x * enabledNormalScale * enabledNormalScale + detailVariance;
    const float metalness = saturate(metallic * metallicRoughness.b);
    float occlusion = lerp(1.0, occlusionTexture.Sample(occlusionSampler, uv).r, occlusionStrength);
    if (detailNormal.z > 0.0) {
        // The leaves around the middle of a crown take most of the light from all around before it gets there.
        const float crown = saturate(length(input.worldPosition - input.bounds.xyz) / max(input.bounds.w, 1e-3));
        occlusion *= lerp(1.0 - detailNormal.z, 1.0, smoothstep(0.2, 1.0, crown));
    }
    const float3 emitted = emissive.rgb * emissiveTexture.Sample(emissiveSampler, uv).rgb;
    if (alphaMode < 1.5) {
        return float4(ShadeOpaqueSurface(input.worldPosition, normal, surfaceNormal, input.position.xy, albedo.rgb,
                                         metalness, roughness * metallicRoughness.g, occlusion, emitted,
                                         doubleSided > 0.5, normalVariance, mipVariance, surfaceLayer.x, surfaceLayer.y,
                                         surfaceLayer.z),
                      1.0);
    }

    SurfacePoint surface;
    surface.position = input.worldPosition;
    surface.normal = normal;
    surface.pixel = input.position.xy;
    surface.doubleSided = doubleSided > 0.5;
    surface.roughness = FilterSpecularRoughness(roughness * metallicRoughness.g, normalVariance, mipVariance);
    surface.reflectance = lerp(float3(0.04, 0.04, 0.04), albedo.rgb, metalness);
    const float filteredCoatRoughness = FilterSpecularRoughness(surfaceLayer.z, normalVariance, mipVariance);
    const SurfaceLight light = LightSurface(surface, surfaceLayer.x, surfaceLayer.y, filteredCoatRoughness, false);
    SurfacePoint coatSurface = surface;
    coatSurface.roughness = filteredCoatRoughness;
    const float3 scattered = albedo.rgb * (1.0 - metalness);
    const float fog = GetFogAmount(input.worldPosition - fogCamera.xyz);
    // Premultiplied: what the surface scatters covers what is behind it as much as its alpha says, while what it
    // reflects and gives off is added at full strength. Fog covers it all, as much as the surface is there.
    const float3 scatteredLight =
        scattered * (light.diffuse + light.surroundings * GetDiffuseOcclusion(occlusion, scattered));
    const float3 reflectedLight = light.reflectedSurroundings * light.environmentReflectance *
                                      GetReflectionOcclusion(surface, surfaceNormal, occlusion) +
                                  light.highlights + light.clearcoatHighlights +
                                  light.clearcoatSurroundings * GetReflectionOcclusion(coatSurface, surfaceNormal, occlusion) + emitted;
    const float3 premultiplied = scatteredLight * albedo.a + reflectedLight;
    const float3 fogLight = GetFogColor(normalize(input.worldPosition - fogCamera.xyz));
    return float4(lerp(premultiplied, fogLight * albedo.a, fog), albedo.a);
}
