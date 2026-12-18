#include <thread>
#include <utility>

import helios.core;
import helios.ecs;
import helios.engine;
import helios.math;
import helios.physics;
import helios.gameplay;
import helios.opengl;
import helios.glfw;
import helios.imgui;

import helios.engine.bootstrap;

#include "../Namespaces.h"

helios::math::vec3f randomVec3f(const std::uint32_t seed) {

    auto rand = helios::core::common::Random(seed);

    return {rand.randomFloat(-1.0F, 1.0F), rand.randomFloat(-1.0F, 1.0F), rand.randomFloat(-1.0F, 1.0F)};
}

int main() {
    const auto& logger = helios::core::log::LogManager::loggerForScope("main");

    // ========================================
    // Constants
    // ========================================
    constexpr unsigned int SCREEN_WIDTH = 1280;
    constexpr unsigned int SCREEN_HEIGHT = 720;

    constexpr bool ENABLE_VSYNC = false;

    constexpr float WINDOW_ASPECT_RATIO_NUMER = 16.0F;
    constexpr float WINDOW_ASPECT_RATIO_DENOM = 9.0F;

    constexpr int OBJECT_COUNT = 143; // per axis
    constexpr std::size_t OBJECT_DISTANCE = 3;

    // ==========================================================
    // Infrastructure init / GameWorld / GameLoop / InputManager
    // ==========================================================
    // gameworld
    auto engineRuntime = helios::engine::bootstrap::bootstrapGameWorld();
    auto& gameWorld = engineRuntime->gameWorld;
    auto& gameLoop = engineRuntime->gameLoop;
    auto factory = helios::engine::factory::Factory<DefaultRenderHandles>(gameWorld.ecsWorld());

    // ========================================
    // Window, Scene, camera and Viewport Setup
    // ========================================
    auto mainWindow = factory.createWindow<WindowHandle>(
        "helios - ECS Rendering Demo", SCREEN_WIDTH, SCREEN_HEIGHT
        )
        .enforceAspectRatio(WINDOW_ASPECT_RATIO_NUMER, WINDOW_ASPECT_RATIO_DENOM)
        .enableVSync(ENABLE_VSYNC);


    auto renderTarget = factory.from(mainWindow);
    auto renderScene = factory.createScene();
    auto cameraTop = renderScene.addPerspectiveCamera(
            radians(90.0F),
            WINDOW_ASPECT_RATIO_NUMER / (.5f * WINDOW_ASPECT_RATIO_DENOM)
        )
        .setPosition<Local>({0.0F, 0.0F, -50.0F});

    renderScene.addPerspectiveCamera(
            radians(90.0F),
            WINDOW_ASPECT_RATIO_NUMER / (.5f * WINDOW_ASPECT_RATIO_DENOM)
        )
        .setPosition<Local>({0.0F, 0.0F, -50.0F});

    auto cameraBottom = renderScene.addPerspectiveCamera(
            radians(90.0F),
            WINDOW_ASPECT_RATIO_NUMER / (.5f * WINDOW_ASPECT_RATIO_DENOM)
        )
        .setPosition<Local>({0.0F, 0.0F, -110.0F});

    auto viewportTop = renderTarget.addViewport(
            {0.0F, .5f, 1.0F, 0.5F}
        )
        .setBackgroundColor(Colors::LightGray)
        .render(renderScene)
        .with(cameraTop);

    renderTarget.addViewport(
            {0.0F, .0f, 1.0F, 0.5F}
        )
        .setBackgroundColor(Colors::Gray)
        .render(renderScene)
        .with(cameraBottom);


    // +-----------------------
    // | Non-Instanced Rendering
    // +-----------------------
    factory.create<GameObjectHandle>()
           .withMesh<Cube>()
           .withMaterial({.color = Colors::Blue})
           .inScene(renderScene)
           .makeRenderable();

    // +-----------------------
    // | Instanced Rendering
    // +-----------------------
    auto CubeMaterial = gameWorld.add<MaterialHandle>();
    CubeMaterial.add<ColorComponent>(helios::engine::rendering::common::types::Colors::Red);

    auto CubeMaterialOverride = gameWorld.add<MaterialHandle>();
    CubeMaterialOverride.add<ColorComponent>(helios::engine::rendering::common::types::Colors::White);

    for (int x = -OBJECT_COUNT / 2; x < OBJECT_COUNT / 2; x += OBJECT_DISTANCE) {
        for (int y = -OBJECT_COUNT / 2; y < OBJECT_COUNT / 2; y += OBJECT_DISTANCE) {
            factory.create<GameObjectHandle>()
                .setPosition<Local>({static_cast<float>(x), static_cast<float>(y), 0.0F})
                .setVelocity<Intent>(randomVec3f(x * y).withZ(0.0F).normalize())
                .withMesh<Triangle>()
                .withMaterial(CubeMaterial)
                .withMotion()
                .inScene(renderScene)
                .makeRenderable(true);
        }
    }

    auto windowScene = factory.createScene();
    auto windowCamera = windowScene.addPerspectiveCamera(
           radians(90.0F),
           WINDOW_ASPECT_RATIO_NUMER / WINDOW_ASPECT_RATIO_DENOM
       )
       .setPosition<Local>({0.0F, 0.0F, -50.0F});
    mainWindow.addViewport(
            {0.0F, 0.0F, 1.0F, 1.0F}
        )
        .setBackgroundColor(Colors::Black)
        .render(windowScene)
        .with(windowCamera);
    factory.create<GameObjectHandle>()
               .withMesh<Quad>()
               .withMaterial({.color = Colors::Blue})
               .withTexture(renderTarget)
               .inScene(windowScene)
               .makeRenderable();

    // ----------------------------------------
    // ImGui and Debug Tooling
    // ----------------------------------------
    auto imguiBackend = ImGuiGlfwOpenGLBackend(mainWindow.handle(), gameWorld.ecsWorld());
    auto imguiOverlay = ImGuiOverlay::forBackend(&imguiBackend);
    auto fpsMetrics = FpsMetrics();
    auto framePacer = FramePacer();
    framePacer.setTargetFps(0.0F);
    FrameTiming frameTiming{};

    auto* imguiRuntimeContext = new ImGuiRuntimeContext<DefaultRenderHandles>();

    auto* menu = new MainMenuWidget();
    auto* fpsWidget = new FpsWidget(&fpsMetrics, &framePacer);
    auto* logWidget = new LogWidget();
    auto* objectBrowserWidget = new EcsBrowserWidget<DefaultRenderHandles>(*imguiRuntimeContext);

    auto* cameraWidget = new CameraWidget<DefaultRenderHandles>(*imguiRuntimeContext);

    imguiOverlay.addWidget(menu);
    imguiOverlay.addWidget(fpsWidget);
    imguiOverlay.addWidget(logWidget);
    imguiOverlay.addWidget(objectBrowserWidget);
    imguiOverlay.addWidget(cameraWidget);

    // ----------------------------------------
    // Logger Configuration
    // ----------------------------------------
    LogManager::getInstance().enableLogging(true);
    //LogManager::getInstance().enableSink<ImGuiLogSink>(logWidget);

    // ========================================
    // Initialization of GameWorld and Game Loop
    // ========================================


    // painting function
    auto enableMemberMaterialOverride = [&](EntityManager<GameObjectHandle>& entityManager,
                                            auto memberContexts,
                                            const bool enable) {
        auto* renderPrototypeSet =
            entityManager.sparseSet<DefaultRenderPrototypeComponent>();

        auto handle = enable ? CubeMaterialOverride.handle() : CubeMaterial.handle();
        for (const auto member : memberContexts) {
            if (!entityManager.isValid(member.memberHandle)) {
                continue;
            }

            if (auto* rpc = renderPrototypeSet->get(member.memberHandle.entityId());
                rpc->instanceBufferLayoutHandle().isValid()) {
                rpc->setMaterialHandle(handle);
            }
        }
    };


    // ----------------------------------------
    // GameLoop Config
    // ----------------------------------------
    gameLoop.scheduler()
        // PRE
        .beginSchedule(GameWorld::sessionState(EngineState::Any))
            .add<EngineFlowSystem>()
        .endWith<EngineStateManager>()

        .beginSchedule(GameWorld::sessionState(EngineState::Booting))
            .add<PlatformInitSystem>()
        .endWith<DefaultGLFWPlatformManager>()

        .beginSchedule(GameWorld::sessionState(EngineState::Booted | EngineState::Running))
            .add<
                Sequential<
                    PollEventsSystem,
                    DefaultAssignRenderTargetIdSystem,
                    WindowCreateSystem<WindowHandle>
                >
            >()
        .endWith<Sequential<
            DefaultGLFWPlatformManager,
            DefaultRenderTargetManager
        >>()

        .beginSchedule(GameWorld::sessionState(EngineState::Warmup))
            .add<
                Sequential<
                    MeshUploadSystem<MeshHandle>,
                    ShaderCompileSystem<ShaderHandle>,
                    DefaultWarmupDoneSystem
                >
            >()
        .endWith<
            Sequential<
                DefaultMeshUploadManager,
                DefaultShaderCompileManager,
                EngineStateManager
            >
        >()

        // MAIN
        .beginSchedule(GameWorld::sessionState(EngineState::Running))

            .add(
                // replacement for systems that compute the local velocity from intended velocity,
                // such as component systems
                [&](Query<
                    GameObjectHandle,
                    ReadSet<Velocity3DComponent<Intent>, Velocity3DComponent<Local>>,
                    WriteSet<Velocity3DComponent<Local>>,
                    Filter<
                        IsActive,
                        AnyDirty<Active, Velocity3DComponent<Intent>>
                    >
                > query) {
                    for (auto [entity, intendedVelocity, localVelocity ] : query) {
                         entity.track<Velocity3DComponent<Local>>()
                            ->setValue(intendedVelocity->value());
                    }
                }
            )

            .add<
                Sequential<
                    YawPitchRollUpdateSystem<CameraHandle>,
                    WorldTransformSystem<CameraHandle>,
                    PerspectiveCameraUpdateSystem<CameraHandle>
                >,
                Sequential<
                    MotionIntegrationSystem<GameObjectHandle>,
                    WorldTransformSystem<GameObjectHandle>,
                    WorldBoundsUpdateSystem<GameObjectHandle>
                >
            >()

            // this will produce render commands after scenes have been culled according to
            // their active viewports
            .add(
                DefaultSceneMemberVisibilitySystem<
                    GameObjectHandle, AABBCullingStrategy<GameObjectHandle>
                >(AABBCullingStrategy<GameObjectHandle>())
            )
            .add(
                [&](EntityManager<GameObjectHandle>& entityManager,
                    DefaultSceneMemberVisibilityRegistry<GameObjectHandle>& visibilityRegistry,
                    ThreadPool& threadPool) {
                    const auto viewport = viewportTop.handle();

                    threadPool.runAndWait(2, [&](const std::size_t threadIndex) {
                        if (threadIndex == 0) {
                            enableMemberMaterialOverride(
                                entityManager, visibilityRegistry.culledMembers(viewport), threadIndex == 0
                            );
                        } else if (threadIndex == 1) {
                            enableMemberMaterialOverride(
                                entityManager, visibilityRegistry.visibleMembers(viewport), false
                            );
                        }
                    });
                }
            )
            // consume the scenemember-registry
            .add<DefaultSceneRenderSystem<GameObjectHandle>>()
        .endWith<DefaultRenderManager>()

        // POST
        // Clear, bufferswapping
        .beginSchedule(GameWorld::sessionState(EngineState::Running))
            .add(
                Sequential(
                    GLFWWindowCloseSystem<WindowHandle>(),
                    ClearAllDirtySetsSystem(),
                    ImGuiOverlayRenderSystem(imguiOverlay),
                    SwapBuffersSystem<WindowHandle>()
                )
            )
        .endSchedule()

        .beginSchedule(GameWorld::sessionState(EngineState::Running))
        .startWith<DefaultGLFWPlatformManager>()
            .add(WindowBasedShutdownSystem<WindowHandle>())
        .endWith<DefaultGLFWPlatformManager>()

        .beginSchedule(GameWorld::sessionState(EngineState::Shutdown))
            .add<DestroySessionSystem>()
        .endSchedule();


    gameWorld.init();
    gameLoop.init();

    gameWorld.session().template setStateFrom<EngineState>(StateTransitionContext<EngineState>(
        EngineState::Undefined, EngineState::Booting, EngineStateTransitionId::BootRequest
    ));

    while (gameLoop.isRunning()) {

        framePacer.beginFrame();

        // Game Logic Update
        const GamepadState gamepadState = GamepadState();
        const auto inputSnapshot = InputSnapshot(gamepadState);

        gameLoop.update(frameTiming, inputSnapshot);

        frameTiming = framePacer.sync();
        fpsMetrics.addFrame(frameTiming);
    }


    logger.info("Engine is now in State {0}", std::to_underlying(gameWorld.session().state<EngineState>()));

    return 0;
}

