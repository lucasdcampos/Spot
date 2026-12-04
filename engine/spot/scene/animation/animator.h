#pragma once

#include "spot/animation/animation_data.h"
#include "spot/animation/animation_layer.h"
#include "spot/animation/animator_controller.h"
#include "spot/core/ids/asset_ref.h"
#include "spot/scene/component.h"
#include "spot/scene/scene_system.h"

#include <algorithm>
#include <array>
#include <memory>
#include <span>
#include <utility>
#include <vector>

namespace Spot {

enum class RootMotionMode { None, Transform, CharacterController };

class AimIK;
class BoneAttachment;
class SkinnedMeshRenderer;
class TwoBoneIK;

class Animator final : public Component {
public:
    void SetSkeleton(AssetRef<Skeleton> skeleton);
    const AssetRef<Skeleton>& GetSkeleton() const { return m_skeleton; }
    bool Play(AssetRef<AnimationClip> clip, bool loop = true);
    bool CrossFade(AssetRef<AnimationClip> clip, float duration, bool loop = true);
    bool SetController(AssetRef<AnimatorController> controller);
    const AssetRef<AnimatorController>& GetController() const { return m_controller; }
    const AnimatorControllerRuntime& GetControllerRuntime() const { return m_controllerRuntime; }
    bool SetFloat(std::string_view name, float value) { return m_controllerRuntime.SetFloat(name, value); }
    bool SetInt(std::string_view name, int value) { return m_controllerRuntime.SetInt(name, value); }
    bool SetBool(std::string_view name, bool value) { return m_controllerRuntime.SetBool(name, value); }
    bool SetTrigger(std::string_view name) { return m_controllerRuntime.SetTrigger(name); }
    bool ResetTrigger(std::string_view name) { return m_controllerRuntime.ResetTrigger(name); }
    void SetRootMotion(RootMotionMode mode);
    RootMotionMode GetRootMotion() const { return m_rootMotion; }
    bool SetRootMotionBone(std::string name);
    static constexpr std::size_t MaxLayers = 16;
    bool SetLayers(std::span<const AnimationLayer> layers);
    std::span<const AnimationLayer> GetLayers() const { return m_layers; }
    bool SetLayerWeight(std::string_view name, float weight);
    bool SetPose(std::span<const TransformComponents> pose);
    void BlendFromPose(std::span<const TransformComponents> pose, float duration, bool resume = true);
    void Stop() { m_playing = false; }
    bool IsPlaying() const { return m_playing; }
    void SetSpeed(float speed);
    float GetSpeed() const { return m_speed; }
    // Seconds between updates of the pose, 0 for every frame. The time in between adds up, so the animation keeps its
    // pace, root motion included; characters far from the camera can be animated less often for less work.
    void SetUpdateInterval(float seconds) { m_updateInterval = std::max(seconds, 0.0f); }
    float GetUpdateInterval() const { return m_updateInterval; }
    bool IsLooping() const { return m_loop; }
    void SetLooping(bool loop) { m_loop = loop; }
    float GetDuration() const { return m_playbackDuration; }
    float GetTime() const { return m_time; }
    const AssetRef<AnimationClip>& GetClip() const { return m_clip; }
    std::span<const TransformComponents> GetLocalPose() const { return m_local; }
    std::span<const Matrix4> GetModelPose() const { return m_model; }
    // Changes the evaluated pose until the next evaluation, as constraints do after animation: edit receives the
    // skeleton and the local and model poses, and leaves the model pose following the local one.
    template <typename F>
    bool EditPose(F&& edit) {
        if (!m_skeleton || m_model.size() != m_skeleton->bones.size() || m_local.size() != m_model.size()) {
            return false;
        }
        edit(*m_skeleton, std::span<TransformComponents>(m_local), std::span<Matrix4>(m_model));
        return true;
    }
    // Turns the pose with the AimIK constraints on it, parents first, then makes its TwoBoneIK ones reach, as the
    // animation system does after each update. Bone attachments follow the turned pose in between, for limbs to
    // reach what hangs on them.
    void ApplyConstraints();
    // The same for the constraints and attachments it has, found beforehand.
    void ApplyConstraints(std::span<AimIK* const> aims, std::span<TwoBoneIK* const> limbs,
                          std::span<BoneAttachment* const> attachments);
    // Preview and gameplay use the same evaluator; seeking produces no gameplay callbacks.
    void Seek(float time);
    void Simulate(float deltaTime);
    void Preview(float deltaTime);
    bool PreviewClip(AssetRef<AnimationClip> clip, float time);
    void RefreshRenderers();
    // The same for the renderers and attachments it drives, found beforehand.
    void RefreshRenderers(std::span<SkinnedMeshRenderer* const> renderers,
                          std::span<BoneAttachment* const> attachments);

protected:
    void OnEnable() override;
    void OnValidate() override;
    void Serialize(Archive& archive) override;

private:
    friend class AnimationSystem;
    // Simulate() in two halves: the first advances and poses the animator, touching nothing but its own state, so
    // several run at once; the second, true when the first says so, delivers root motion and events, in order.
    bool BeginSimulate(float deltaTime);
    void FinishSimulate();
    void Evaluate(float deltaTime);
    bool Accepts(const AssetRef<AnimationClip>& clip) const;
    // The clip as it plays on the skeleton: itself, or a copy retargeted from the rig it was made for (see
    // BindAnimationClip()); null when it cannot play on it.
    const AnimationClip* Bind(const AssetRef<AnimationClip>& clip) const;
    // Lets go of the clips bound for clips nothing else refers to any more.
    void ReleaseUnusedBindings();
    struct MotionStep {
        int state = -1;
        AssetRef<AnimationClip> clip;
        float from = 0, to = 0;
        bool loop = true, includeStart = false, fadeLoop = true;
        int fadeState = -1;
        AssetRef<AnimationClip> fadeClip;
        float fadeFrom = 0, fadeTo = 0, weight = 1;
    };
    void DeliverMotion(const MotionStep& step, float deltaTime);
    TransformComponents MotionDelta(int state, const AssetRef<AnimationClip>& clip, float from, float to, bool loop);
    void DispatchEvents(int state, const AssetRef<AnimationClip>& clip, float from, float to, bool loop,
                        bool includeStart);
    void ResizePose();
    void SampleState(int state, float time, std::span<TransformComponents> pose);
    // A blend tree's time is a place in its cycle, which lasts as long as the blend now says: when that changes, the
    // time moves with it, so the clips go on from where they are rather than jumping to another place in their cycle.
    void KeepTreePhase(int state, float& time, float& duration);
    struct LayerRuntime {
        float time = 0;
        bool emitStart = true;
        std::vector<float> mask;
        // What an additive clip made for another rig is measured from: that rig's rest as it plays on this skeleton,
        // whose own rest may lie otherwise, as a T-pose against hanging arms. Empty for the skeleton's bind pose.
        std::vector<TransformComponents> reference;
    };
    struct LayerEventStep {
        AssetRef<AnimationClip> clip;
        float from = 0, to = 0;
        bool loop = true, includeStart = false;
    };
    std::size_t AdvanceLayers(float deltaTime, std::span<LayerEventStep> events);
    void ApplyLayers();
    std::vector<AnimationLayer> m_layers;
    std::vector<LayerRuntime> m_layerRuntime;
    std::vector<TransformComponents> m_layerPose;
    std::vector<TransformComponents> m_layerReference;
    RootMotionMode m_rootMotion = RootMotionMode::None;
    float m_updateInterval = 0.0f;
    // Time since the pose was last updated, waiting for the update interval.
    float m_pendingTime = 0.0f;
    std::string m_rootBoneName;
    std::size_t m_rootBoneIndex = 0;
    bool m_emitStart = false;
    AssetRef<AnimatorController> m_controller;
    AnimatorControllerRuntime m_controllerRuntime;
    float m_fadeClipSpeed = 1;
    int m_fadeState = -1;
    float m_playbackDuration = 0;
    std::vector<TransformComponents> m_treeScratch;
    std::vector<const AnimationClip*> m_treeClips;
    // Each clip played, with what Bind() made of it; looked through on every evaluation, so a clip is bound once.
    mutable std::vector<std::pair<std::shared_ptr<const AnimationClip>, std::shared_ptr<const AnimationClip>>>
        m_boundClips;
    std::vector<float> m_blendWeights;
    AssetRef<Skeleton> m_skeleton;
    AssetRef<AnimationClip> m_clip;
    float m_speed = 1;
    bool m_loop = true;
    bool m_playing = true;
    bool m_autoPlay = true;
    float m_time = 0;
    float m_fadeTime = 0;
    float m_fadeDuration = 0;
    AssetRef<AnimationClip> m_fadeClip;
    float m_fadeClipTime = 0;
    bool m_fadeLoop = true;
    // How long the cycle of the blend tree playing, and of the one fading out, lasted when last looked at; 0 when no
    // time has been measured against it yet.
    float m_treeDuration = 0;
    float m_fadeTreeDuration = 0;
    std::vector<TransformComponents> m_local;
    std::vector<TransformComponents> m_fadeSource;
    std::vector<Matrix4> m_model;
    std::vector<Matrix4> m_palette;
    // What BeginSimulate() left for FinishSimulate().
    MotionStep m_pendingMotion;
    std::array<LayerEventStep, MaxLayers> m_pendingLayerEvents = {};
    std::size_t m_pendingLayerCount = 0;
    float m_pendingDelta = 0.0f;
};

class AnimationSystem final : public SceneSystem {
protected:
    void OnUpdate(float deltaTime) override;
    void OnLateUpdate(float deltaTime) override;
};

} // namespace Spot
