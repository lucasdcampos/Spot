// How the passes that draw instances cull them. Shaders including it declare first the view's cullPlanes[6] and
// lodView, where the camera that picks levels of detail is and how it sizes things.

// Whether the sphere may show in the view; the instances of a culled batch that do not are drawn as nothing.
bool IsInView(float4 bounds) {
    [unroll] for (int i = 0; i < 6; ++i) {
        if (dot(cullPlanes[i].xyz, bounds.xyz) + cullPlanes[i].w < -bounds.w) {
            return false;
        }
    }
    return true;
}

// Whether the instance shows at its screen size: the level of detail it is of is in skin.zw, which world instances
// keep no skin in. The size is the radius times w over the distance, or times -w for orthographic cameras.
bool InSizeRange(float4 bounds, uint4 skin) {
    const float distance = length(bounds.xyz - lodView.xyz);
    const float size = lodView.w < 0.0 ? bounds.w * -lodView.w
                                       : (distance <= bounds.w ? 1.0 : bounds.w * lodView.w / distance);
    return size >= asfloat(skin.z) && size < asfloat(skin.w);
}
