#ifndef SPOT_SPECULAR_FILTER_HLSL
#define SPOT_SPECULAR_FILTER_HLSL

// Screen-space normal variation broadens the microfacet distribution when a highlight is smaller than a pixel.
// Calculate before alpha clipping so neighboring helper invocations contribute the same derivatives.
float GetSpecularNormalVariance(float3 normal) {
    const float3 dx = ddx(normal);
    const float3 dy = ddy(normal);
    return dot(dx, dx) + dot(dy, dy);
}

float FilterSpecularRoughness(float roughness, float normalVariance, float mipVariance) {
    const float perceived = max(saturate(roughness), 0.05);
    const float alpha = perceived * perceived;
    const float kernel = min(0.3 * normalVariance + mipVariance, 0.2);
    return sqrt(sqrt(saturate(alpha * alpha + kernel)));
}

float FilterSpecularRoughness(float roughness, float normalVariance) {
    return FilterSpecularRoughness(roughness, normalVariance, 0.0);
}

#endif
