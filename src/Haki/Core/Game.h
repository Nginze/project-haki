#include "Haki/Core/ProjectSettings.h"
#pragma once

#include "Haki/Debug/TelemetryOverlay.h"
#include "Haki/Platform/Window.h"
#include "Haki/Renderer/Font.h"
#include "Haki/Renderer/Renderer.h"
#include "Haki/Scene/SceneManager.h"
#if HAKI_ENABLE_IMGUI
#include "Haki/Debug/ImGuiManager.h"
#endif
#if HAKI_ENABLE_DEBUG_CAMERA
#include "Haki/Systems/CameraSystem.h"
#endif

#include <string>
#include <filesystem>
#include <memory>

namespace Haki
{

class AssetCatalog;
class NetworkManager;
class SceneSerializer;

class Game
{
public:
    // width/height set the initial window size only. The render resolution follows the window unless
    // RendererSettings::RenderHeight fixes it.
    Game(std::string title, unsigned int width, unsigned int height,
         std::filesystem::path sceneManifest = "Assets/Game/Project.json");
    ~Game();

    Game(const Game &) = delete;
    Game &operator=(const Game &) = delete;
    Game(Game &&) = delete;
    Game &operator=(Game &&) = delete;

    bool Run();

    SceneManager &GetSceneManager() { return sceneManager_; }
    // Renderer settings (e.g. GetRenderer().GetSettings().RenderHeight) can be set before Run().
    Renderer &GetRenderer() { return renderer_; }
    // Loaded from Assets/Engine/Fonts/Roboto-Medium.ttf during Run(); null if it could not be loaded.
    const Font *GetDefaultFont() const { return defaultFont_.IsValid() ? &defaultFont_ : nullptr; }
    const SceneManager &GetSceneManager() const { return sceneManager_; }

private:
    bool InitializeSystems();
    void ShutdownSystems();
    void PollShaderHotReload(double frameTime);
    void PollScriptHotReload(double frameTime);
    void ApplyProjectionOverride(SceneCameraOverride &view, DebugProjectionMode mode, bool modeChanged,
                                 bool freeLook);
    // Applies editor UI requests: playtest fullscreen, window size, simulation pause/step.
    void ApplyEditorRequests();
    // Updates and queues the telemetry HUD on the canvas (drawn with the next scene render).
    void QueueTelemetry(float frameSeconds);

    // The window is declared first so its OpenGL context is destroyed last.
    ProjectSettings projectSettings_;
    std::string savedSettings_, pendingSettings_;
    double settingsQuietTime_ = 0;
    void PersistProjectSettings(double frameTime, bool closing = false);
    Window window_;
    Renderer renderer_;
    Font defaultFont_;
    Font telemetryFont_; // JetBrains Mono for the telemetry HUD
    TelemetryOverlay telemetry_;
    float lastRenderMs_ = 0.0f; // CPU time of the previous frame's scene render
    float lastEditorMs_ = 0.0f; // CPU time of the previous frame's editor UI
#if HAKI_ENABLE_IMGUI
    ImGuiManager imguiManager_;
#endif
    SceneManager sceneManager_;
    // Engine networking (HTTP, UDP, WebSocket), published to Lua as `net`. Pumped once per fixed tick.
    std::unique_ptr<NetworkManager> network_;
#if HAKI_ENABLE_DEBUG_CAMERA
    CameraSystem debugCameraSystem_;
    bool freeLookActive_ = false;
#endif
    std::shared_ptr<AssetCatalog> assetCatalog_;
    std::shared_ptr<SceneSerializer> sceneSerializer_;
    std::filesystem::path sceneManifest_;
    double shaderReloadTimer_ = 0.0;
    double scriptReloadTimer_ = 0.0;
    bool initialized_ = false;
};

} // namespace Haki
