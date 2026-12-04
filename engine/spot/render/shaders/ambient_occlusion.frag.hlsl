// Ground-truth ambient occlusion: integrate the visible cosine-weighted horizon in view-space slices.
// Normalize by each slice's open horizon so tilted planes remain unoccluded with a finite sample count.
Texture2D<float> depth : register(t0, space2);
SamplerState depthSampler : register(s0, space2);

cbuffer Occlusion : register(b0, space3) {
    float4x4 inverseProjection;
    float4x4 projection;
    float4 viewSize;
    // World radius, intensity, projected pixels per world unit, orthographic flag.
    float4 params;
    // Slice count, steps per side, assumed occluder thickness, and pixels of depth per pixel drawn.
    float4 quality;
    // View-space direction to the selected sun, and contact ray length (zero disables it).
    float4 contactDirection;
    // Contact thickness and ray steps.
    float4 contactParams;
};

struct Input {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

static const float Pi = 3.14159265;

float3 GetViewPosition(int2 pixel) {
    const int2 at = clamp(pixel, int2(0, 0), int2(viewSize.xy) - 1);
    const float2 uv = (float2(at) + 0.5) * viewSize.zw;
    const float4 view = mul(inverseProjection,
                            float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth.Load(int3(at, 0)), 1.0));
    return view.xyz / view.w;
}

float3 GetNormal(int2 pixel, float3 position) {
    const float3 right = GetViewPosition(pixel + int2(1, 0)) - position;
    const float3 left = position - GetViewPosition(pixel - int2(1, 0));
    const float3 down = GetViewPosition(pixel + int2(0, 1)) - position;
    const float3 up = position - GetViewPosition(pixel - int2(0, 1));
    const float3 alongX = pixel.x + 1 >= (int)viewSize.x ? left :
                          pixel.x == 0 || abs(right.z) < abs(left.z) ? right : left;
    const float3 alongY = pixel.y + 1 >= (int)viewSize.y ? up :
                          pixel.y == 0 || abs(down.z) < abs(up.z) ? down : up;
    const float3 crossed = cross(alongY, alongX);
    return dot(crossed, crossed) > 1e-12 ? normalize(crossed) : float3(0.0, 0.0, 1.0);
}

float2 EncodeNormal(float3 n) {
    n /= abs(n.x) + abs(n.y) + abs(n.z);
    const float2 signs = float2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
    return (n.z >= 0.0 ? n.xy : (1.0 - abs(n.yx)) * signs) * 0.5 + 0.5;
}

float IntegrateSlice(float h0, float h1, float angle, float cosine, float magnitude) {
    return magnitude * 0.25 * (2.0 * cosine + 2.0 * (h0 + h1) * sin(angle) -
                               cos(2.0 * h0 - angle) - cos(2.0 * h1 - angle));
}

float GetVisibility(int2 pixel, float3 position, float3 normal) {
    const float radius = params.x;
    const float projected = radius * params.z / (params.w > 0.5 ? 1.0 : max(-position.z, 1e-3));
    if (projected < 1.0 || params.y <= 0.0) {
        return 1.0;
    }
    const float3 viewer = params.w > 0.5 ? float3(0.0, 0.0, 1.0) : normalize(-position);
    const float noise = frac(52.9829189 * frac(dot(float2(pixel), float2(0.06711056, 0.00583715))));
    float visible = 0.0;
    float open = 0.0;
    for (int slice = 0; slice < (int)quality.x; ++slice) {
        const float phi = (float(slice) + noise) * Pi / quality.x;
        const float3 direction = float3(cos(phi), sin(phi), 0.0);
        const float3 ortho = normalize(direction - viewer * dot(direction, viewer));
        const float3 axis = normalize(cross(ortho, viewer));
        const float3 projectedNormal = normal - axis * dot(normal, axis);
        const float magnitude = length(projectedNormal);
        const float cosine = saturate(dot(projectedNormal, viewer) / max(magnitude, 1e-5));
        const float angle = (dot(ortho, projectedNormal) >= 0.0 ? 1.0 : -1.0) * acos(cosine);
        const float lowPlus = cos(angle + Pi * 0.5);
        const float lowMinus = cos(angle - Pi * 0.5);
        float horizonPlus = lowPlus;
        float horizonMinus = lowMinus;
        for (int step = 0; step < (int)quality.y; ++step) {
            const float along = (float(step) + 0.5) / quality.y;
            const float distance = max(1.0, along * along * min(projected, 128.0));
            [unroll] for (int side = -1; side <= 1; side += 2) {
                const int2 at = pixel + int2(round(float2(direction.x, -direction.y) * (distance * side)));
                if (any(at < 0) || any(at >= int2(viewSize.xy)) || depth.Load(int3(at, 0)) >= 1.0) {
                    continue;
                }
                const float3 delta = GetViewPosition(at) - position;
                const float lengthToSample = length(delta);
                // Reject points on/behind the receiving plane, including numerical error and depth silhouettes.
                if (lengthToSample < 1e-5 || dot(normal, delta) <= 0.005 * radius) {
                    continue;
                }
                const float falloff = saturate((radius - lengthToSample) / (radius * 0.6));
                const float thickness = saturate(quality.z / max(abs(delta.z), quality.z));
                const float cosineToSample = dot(delta / lengthToSample, viewer);
                if (side > 0) {
                    horizonPlus = max(horizonPlus, lerp(lowPlus, cosineToSample, falloff * thickness));
                } else {
                    horizonMinus = max(horizonMinus, lerp(lowMinus, cosineToSample, falloff * thickness));
                }
            }
        }
        visible += IntegrateSlice(-acos(clamp(horizonMinus, -1.0, 1.0)),
                                   acos(clamp(horizonPlus, -1.0, 1.0)), angle, cosine, magnitude);
        open += IntegrateSlice(angle - Pi * 0.5, angle + Pi * 0.5, angle, cosine, magnitude);
    }
    return open > 1e-5 ? pow(saturate(visible / open), params.y) : 1.0;
}

float GetContactVisibility(float3 position, float3 normal) {
    const float rayLength = contactDirection.w;
    if (rayLength <= 0.0 || dot(normal, contactDirection.xyz) <= 0.0) {
        return 1.0;
    }
    const float pixelWorldSize = (params.w > 0.5 ? 1.0 : max(-position.z, 1e-3)) / params.z;
    const float bias = max(0.001, pixelWorldSize * 0.25);
    const float3 start = position + normal * bias;
    for (int step = 0; step < (int)contactParams.y; ++step) {
        const float along = (float(step) + 0.5) / contactParams.y;
        const float3 ray = start + contactDirection.xyz * (rayLength * along);
        const float4 clip = mul(projection, float4(ray, 1.0));
        if (clip.w <= 0.0) {
            break;
        }
        const float2 uv = float2(clip.x, -clip.y) / clip.w * 0.5 + 0.5;
        if (any(uv <= 0.0) || any(uv >= 1.0)) {
            break;
        }
        const int2 at = int2(uv * viewSize.xy);
        if (depth.Load(int3(at, 0)) >= 1.0) {
            continue;
        }
        const float3 surface = GetViewPosition(at);
        const float behind = surface.z - ray.z;
        if (dot(normal, surface - position) > bias && behind > bias && behind < contactParams.x) {
            // Rays that nearly leave the screen or just graze the end fade instead of cutting off abruptly.
            const float border = min(min(uv.x, uv.y), min(1.0 - uv.x, 1.0 - uv.y));
            return 1.0 - saturate((1.0 - along) * 5.0) * saturate(border * 40.0);
        }
    }
    return 1.0;
}

float4 main(Input input) : SV_Target0 {
    // At half resolution, every other pixel of the depth stands for the four around it.
    const int2 pixel = min(int2(input.position.xy) * (int)quality.w, int2(viewSize.xy) - 1);
    if (depth.Load(int3(pixel, 0)) >= 1.0) {
        return float4(1.0, 0.5, 0.5, 1.0);
    }
    const float3 position = GetViewPosition(pixel);
    const float3 normal = GetNormal(pixel, position);
    return float4(GetVisibility(pixel, position, normal), EncodeNormal(normal), GetContactVisibility(position, normal));
}
