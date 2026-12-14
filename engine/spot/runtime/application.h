#pragma once

#include "spot/assets/asset_manager.h"
#include "spot/core/time/time.h"
#include "spot/graphics/graphics_device.h"
#include "spot/platform/event.h"
#include "spot/platform/input_action.h"
#include "spot/platform/input_state.h"
#include "spot/platform/window.h"
#include "spot/runtime/game_settings.h"
#include "spot/runtime/module.h"
#include "spot/scene/scene.h"

#include <concepts>
#include <filesystem>
#include <functional>
#include <memory>
#include <typeindex>
#include <utility>
#include <vector>

namespace Spot {

class EngineConsole;

class LogSink;

struct AssetConfig {
    // Relative paths resolve against the executable directory; defaults to GameSettings::importDirectory or "imported".
    std::filesystem::path importDirectory = {};
};

struct ApplicationConfig {
    std::optional<GameSettings> game = std::nullopt;
    WindowConfig window = {};
    GraphicsConfig graphics = {};
    AssetConfig assets = {};
    // Previous run's log is rotated to "<stem>.previous<ext>". Defaults to "game.log" beside the executable for games.
    std::filesystem::path logFile = {};
    std::filesystem::path crashReportDirectory = {};
    std::filesystem::path userDataDirectory = {};
    bool showCrashMessage = false;
    // 0 means unlimited.
    int maxFrameRate = 0;
    bool asynchronousSceneLoading = false;
};

class Application {
public:
    explicit Application(ApplicationConfig config = {});
    virtual ~Application();

    // Valid only while Run() is executing.
    static Application& Get();
    static Application* TryGet();

    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    int Run();
    void Quit();
    // Overridden by hosts like the editor to stop play mode without closing the host.
    virtual void QuitGame() { Quit(); }

    bool IsRunning() const { return m_running; }

    // Must be called before Run(); one module per type.
    template <std::derived_from<Module> T, typename... Args>
    T& AddModule(Args&&... args) {
        auto module = std::make_unique<T>(std::forward<Args>(args)...);
        T& added = *module;
        AddModule(typeid(T), std::move(module));
        return added;
    }
    Module& AddModule(std::unique_ptr<Module> module);
    template <std::derived_from<Module> T>
    T* GetModule() const {
        return static_cast<T*>(FindModule(typeid(T)));
    }
    const GameSettings* GetGameSettings() const { return m_config.game ? &*m_config.game : nullptr; }
    RenderingSettings GetRenderingSettings() const;
    void SetRenderingSettings(RenderingSettings rendering);
    std::uint64_t GetRenderingRevision() const { return m_renderingRevision; }
    const DisplayAdjustments& GetDisplayAdjustments() const { return m_displayAdjustments; }
    void SetDisplayAdjustments(const DisplayAdjustments& adjustments) { m_displayAdjustments = adjustments; }
    std::uint64_t GetGameSettingsRevision() const { return m_gameSettingsRevision; }

    int GetMaxFrameRate() const { return m_config.maxFrameRate; }
    void SetMaxFrameRate(int maxFrameRate);

    // Valid only while Run() is executing (and when graphics are enabled for GetGraphicsDevice()).
    Window& GetWindow();
    GraphicsDevice& GetGraphicsDevice();
    bool HasGraphicsDevice() const { return m_graphics != nullptr; }
    AssetManager& GetAssets();
    InputActionMap& GetInputActions() { return m_actions; }
    bool SaveInputRebinds();
    std::filesystem::path GetUserDataDirectory();
    static constexpr std::string_view InputRebindsFileName = "input_rebinds.json";
    const InputState& GetInputState() const { return m_input; }
    InputState& GetInputState() { return m_input; }

    // Queues a scene swap for the start of the next frame (null unloads); later requests replace earlier ones.
    void LoadScene(std::unique_ptr<Scene> scene);
    // Loads assets on workers and warms GPU resources within a frame budget before swapping.
    // prepare runs before activation (false rejects); completed runs after the first rendered frames (or false on failure).
    void LoadSceneAsync(AssetId scene, std::function<bool(Scene&)> prepare = {},
                        std::function<void(bool)> completed = {});
    void CancelSceneLoad();
    bool IsSceneLoading() const { return m_sceneLoad != nullptr; }
    bool IsSceneInitializing() const;
    float GetSceneLoadProgress() const;
    bool UsesAsyncSceneLoading() const { return m_config.asynchronousSceneLoading; }

    template <std::derived_from<Scene> T, typename... Args>
    T& LoadScene(Args&&... args) {
        auto scene = std::make_unique<T>(std::forward<Args>(args)...);
        T& loaded = *scene;
        LoadScene(std::move(scene));
        return loaded;
    }

    // Overridden by hosts (e.g. the editor) to filter events before they reach the active scene.
    virtual bool DeliversToScenes(const Event& /*event*/) { return true; }

    Scene* GetScene() const { return m_scene.get(); }

protected:
    virtual void OnStart() {}
    virtual void OnEvent(const Event&) {}
    virtual void OnUpdate(float /*deltaTime*/) {}
    virtual void OnRender(RenderContext&) {}
    virtual void OnStop() {}
    // Returning false cancels closing (e.g. to prompt for unsaved changes).
    virtual bool OnCloseRequested() { return true; }

    void SetGameSettings(std::optional<GameSettings> game);
    void DispatchEvent(const Event& event);

private:
    void AddModule(std::type_index type, std::unique_ptr<Module> module);
    Module* FindModule(std::type_index type) const;
    std::optional<RenderingSettings> m_runtimeRendering;
    std::uint64_t m_renderingRevision = 1;
    DisplayAdjustments m_displayAdjustments;
    std::uint64_t m_gameSettingsRevision = 1;
    std::unique_ptr<EngineConsole> m_engineConsole;
    void StartLog();
    void StopLog();
    WindowConfig GetWindowConfig() const;
    bool StartWindow();
    bool StartGraphics();
    void StartAssets();
    void StartInput();
    void StartModules();
    void RunFrame();
    void Stop();
    void ApplySceneChanges();
    void AdvanceSceneLoad();
    void RemoveScene();
    bool LoadStartupScene();

    // In the source, with what reads it: game code linking the shared library on Windows would otherwise have its own
    // copy, which nothing sets, as exporting all symbols does not export data.
    static Application* s_running;

    ApplicationConfig m_config;
    std::vector<std::pair<std::type_index, std::unique_ptr<Module>>> m_modules;
    std::shared_ptr<LogSink> m_logFile;
    std::unique_ptr<Window> m_window;
    std::unique_ptr<GraphicsDevice> m_graphics;
    std::unique_ptr<AssetManager> m_assets;
    std::unique_ptr<Scene> m_scene;
    std::unique_ptr<Scene> m_pendingScene;
    struct SceneLoad;
    std::shared_ptr<SceneLoad> m_sceneLoad;
    bool m_sceneChangePending = false;
    InputState m_input;
    InputActionMap m_actions;
    std::filesystem::path m_userDataDirectory;
    FrameClock m_clock;
    FrameLimiter m_limiter;
    bool m_running = false;
    bool m_failed = false;
    bool m_cursorLocked = false;
};

} // namespace Spot
