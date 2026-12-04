#pragma once

#include "spot/core/math/angles.h"
#include "spot/core/math/matrix.h"
#include "spot/core/math/quaternion.h"
#include "spot/core/math/vector.h"
#include "spot/render/pixel_perfect.h"

#include <cstdint>
#include <optional>

namespace Spot {

// A perspective view, or an orthographic one. With no rotation it looks down -Z with Y up, like the rest of the
// engine.
struct Camera3D {
    Vector3 position = {};
    Quaternion rotation = {};
    // Vertical, in radians.
    float fieldOfView = ToRadians(60.0f);
    float nearPlane = 0.1f;
    float farPlane = 1000.0f;
    // Sees along parallel lines, so things keep their size however far they are, as 2D games and technical views
    // show them; the field of view is then unused.
    bool orthographic = false;
    // Half the height of what an orthographic camera sees, in world units.
    float orthographicSize = 5.0f;
    // The layers whose meshes Renderer3D::DrawScene() draws for this camera, a bit per layer (see Entity::GetLayer()),
    // as first-person games hide the player's own body from its eyes.
    std::uint32_t cullingMask = 0xFFFFFFFFu;
    PixelPerfectSettings pixelPerfect = {};
    // Off-axis views, such as a mirror whose near plane is its surface.
    std::optional<Matrix4> projectionOverride;
    // Moves the projected image by a fraction of a pixel, +x right and +y down, which temporal antialiasing changes
    // every frame so that successive frames sample within each pixel. Applied over the override too.
    Vector2 jitter = {};

    // Turns the camera toward the target, keeping the up direction as close to up as it allows.
    void LookAt(Vector3 target, Vector3 up = {0.0f, 1.0f, 0.0f});

    Vector3 GetForward() const;
    Vector3 GetRight() const;
    Vector3 GetUp() const;

    Matrix4 GetView() const;
    // The view size only sets the aspect ratio, so it can be in pixels or points.
    Matrix4 GetProjection(Vector2 viewSize) const;
    // Without the jitter, as the image is meant to be seen once temporal antialiasing has resolved it.
    Matrix4 GetUnjitteredProjection(Vector2 viewSize) const;
    Matrix4 GetViewProjection(Vector2 viewSize) const;
};

} // namespace Spot
