#pragma once

#include "spot/scene/component.h"
#include "spot/scene/ui/ui_layout.h"

namespace Spot {

class Canvas final : public Component {
public:
    UiCanvasSettings settings;

protected:
    void Serialize(Archive& archive) override { settings.Serialize(archive); }
};

class UiRect final : public Component {
public:
    UiRectLayout layout;

protected:
    void Serialize(Archive& archive) override { layout.Serialize(archive); }
};

// Fades its entity's UI and all of it below together, as a panel coming in or going out: what draws there draws with
// its alpha multiplied by the opacity, and by that of every group above it. It does not stop what it fades from
// taking the pointer.
class UiGroup final : public Component {
public:
    float opacity = 1.0f;

protected:
    void Serialize(Archive& archive) override;
};

} // namespace Spot
