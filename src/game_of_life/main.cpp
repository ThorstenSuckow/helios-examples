
#include <algorithm>
#include <cassert>
#include <thread>
#include <utility>

import helios.ecs;
import helios.engine;
import helios.math;
import helios.physics;
import helios.opengl;
import helios.glfw;
import helios.imgui;

#include "Namespaces.h"

template <typename TOwnerHandle>
struct CellAliveComponent {
};

template <typename TOwnerHandle>
struct CellDeadComponent {
};

template <typename TOwnerHandle>
struct CellNeighborComponent {


    std::array<helios::ecs::types::EntityId, 8> neighbors = {};

    explicit CellNeighborComponent(const std::array<EntityId, 8>& n) : neighbors(n) {}

    CellNeighborComponent() {
        std::fill(neighbors.begin(), neighbors.end(), EntityId{});
    }
};

int main() {
    auto& logger = helios::engine::util::log::LogManager::loggerForScope("main");

    // ========================================
    // Constants
    // ========================================
    constexpr unsigned int SCREEN_WIDTH = 1280;
    constexpr unsigned int SCREEN_HEIGHT = 720;

    constexpr float WINDOW_ASPECT_RATIO_NUMER = 16.0F;
    constexpr float WINDOW_ASPECT_RATIO_DENOM = 9.0F;

    constexpr bool ENABLE_VSYNC = false;

    constexpr int GRID_WIDTH = 750;
    constexpr int GRID_HEIGHT = 750;
    constexpr int CELL_COUNT = GRID_WIDTH * GRID_HEIGHT;

    constexpr uint32_t SEED = 1234;

    auto RAND = helios::engine::util::Random(SEED);

    std::vector<GameObjectHandle> CELLS(CELL_COUNT);

    auto toWrappedPosition = [&](int x, int y) -> unsigned int {
        x = ((x % GRID_WIDTH) + GRID_WIDTH) % GRID_WIDTH;
        y = ((y % GRID_HEIGHT) + GRID_HEIGHT) % GRID_HEIGHT;

        return (y * GRID_WIDTH) + x;
    };

    auto toGridXY = [&](const int position) -> std::pair<int, int> {
        const int x = position % GRID_WIDTH;
        const int y = position / GRID_WIDTH;
        return {x, y};
    };

    // ==========================================================
    // Infrastructure init / GameWorld / GameLoop / InputManager
    // ==========================================================

    auto maxWorker = std::max(1U, std::thread::hardware_concurrency() - 1);
    JobSystem jobSystem(maxWorker);

    // gameworld
    auto [gameWorldPtr, gameLoopPtr] = bootstrapGameWorld(jobSystem);
    auto& gameWorld = *gameWorldPtr;
    auto& gameLoop = *gameLoopPtr;

    // Renderbackend
    auto renderBackend = OpenGLBackend(gameWorld.engineWorld());

    // register additional managers
    gameWorld.registerManager<helios::engine::rendering::RenderManager<OpenGLBackend, GameObjectHandle>>(renderBackend);

    gameWorld
        .registerManager<GLFWPlatformManager<OpenGLBackend, WindowHandle, EngineCommandBuffer, PlatformCommandBuffer>>(
            renderBackend, gameWorld.platformWorld(), gameWorld.resourceRegistry().commandBufferRegistry()
        );

    SceneMemberVisibilityRegistry<GameObjectHandle, Instanced> sceneMemberVisibilityRegistry{};

    gameWorld.registerManager<OpenGLMeshUploadManager<MeshHandle>>(gameWorld.renderResourceWorld());
    gameWorld
        .registerManager<OpenGLShaderCompileManager<ShaderHandle, OpenGLUniformLocationCacheStrategy<ShaderHandle>>>(
            gameWorld.renderResourceWorld(), OpenGLUniformLocationCacheStrategy<ShaderHandle>()
        );

    // ========================================
    // Window Setup
    // ========================================
    auto MainWindow = gameWorld.add<WindowHandle>(WindowId("MainWindow"));
    MainWindow.add<WindowCreateRequestComponent>(WindowConfig{
        "helios - Game of Life",
        {SCREEN_WIDTH, SCREEN_HEIGHT},
        WINDOW_ASPECT_RATIO_NUMER,
        WINDOW_ASPECT_RATIO_DENOM,
        ENABLE_VSYNC
    });

    // ========================================
    // Scene and Viewport Setup
    // ========================================

    auto MainRenderTarget = gameWorld.add<RenderTargetHandle>(RenderTargetId{"MainRenderTarget"});
    MainRenderTarget.add<OpenGLRenderTargetIdComponent<RenderTargetHandle>>(0);
    MainRenderTarget.trackDirty<Size2DComponent<RenderTargetHandle>>();
    MainRenderTarget.add<ClearComponent>(ClearFlags::Color);
    MainRenderTarget.add<ColorComponent>(helios::engine::rendering::common::types::Colors::Black);

    auto CellViewport = gameWorld.add<ViewportHandle>(ViewportId{"CellViewport"});
    CellViewport.add<DebugNameComponent<ViewportHandle>>("CellViewport");
    CellViewport.add<ClearComponent>(ClearFlags::Color);
    CellViewport.add<ColorComponent>(helios::engine::rendering::common::types::Colors::Black);
    // RenderTarget : Viewport (1:N)
    CellViewport.add<RenderTargetBindingComponent>(MainRenderTarget);
    CellViewport.add<RectComponent>(helios::math::vec4f{0.0f, 0.0f, 1.0f, 1.0f});

    auto MainScene = gameWorld.add<SceneHandle>(SceneId("MainScene"));
    MainWindow.add<RenderTargetBindingComponent>(MainRenderTarget);

    // Viewport : Scene (N:1)
    CellViewport.add<SceneBindingComponent>(MainScene);

    auto CellCamera = gameWorld.add<CameraHandle>(CameraId("CellCamera"));
    CellCamera.add<DebugNameComponent<CameraHandle>>("CellCamera");

    CellCamera.trackDirty<PerspectiveCameraComponent>(
        helios::math::radians(90.0f), WINDOW_ASPECT_RATIO_NUMER / WINDOW_ASPECT_RATIO_DENOM
    );
    CellCamera.trackDirty<ProjectionMatrixComponent>();
    CellCamera.trackDirty<ViewMatrixComponent>();
    CellCamera.trackDirty<YawPitchRollComponent>();
    CellCamera.trackDirty<Rotation3DComponent<Local>>();
    CellCamera.trackDirty<TransformComponent<World>>(1.0f);
    CellCamera.trackDirty<Position3DComponent<Local>>(GRID_WIDTH / 2.0f, GRID_HEIGHT / 2.0f, -120.0f);

    CellCamera.add<SceneMemberComponent>(MainScene);
    CellViewport.add<CameraBindingComponent>(CellCamera);

    // ========================================
    // Rendering Management setup
    // ========================================

    // shader, mesh, material for cell
    auto CellShader = gameWorld.add<ShaderHandle>(ShaderId("CellShader"));
    CellShader.add<ShaderSourceComponent>("./resources/cell.vert", "./resources/cell.frag");
    CellShader.add<UniformMappingsComponent<UniformScope::Pass>>(
        UniformMapping{UniformSemantics::ProjectionMatrix, "projectionMatrix"},
        UniformMapping{UniformSemantics::ViewMatrix, "viewMatrix"}
    );
    CellShader.add<UniformMappingsComponent<UniformScope::Material>>(
        UniformMapping{UniformSemantics::MaterialBaseColor, "color"}
    );
    CellShader.add<UniformMappingsComponent<UniformScope::Draw>>(
        UniformMapping{UniformSemantics::ModelMatrix, "modelMatrix"}
    );

    auto CellMesh = gameWorld.add<MeshHandle>(MeshId("CellMesh"));
    CellMesh.add<MeshDataComponent>(Triangle::meshData());
    CellMesh.add<MeshUploadRequestComponent>();
    CellMesh.add<VertexAttributeLayoutComponent<PerVertex>>(
        VertexAttributeLayout{
            VertexAttribute{VertexAttributeSemantics::Position, VertexAttributeType::Vec3f},
            0,
            sizeof(Vertex),
            offsetof(Vertex, position),
            0
        }

    );
    CellMesh.add<VertexAttributeLayoutComponent<PerInstance>>(VertexAttributeLayout{
        VertexAttribute{VertexAttributeSemantics::InstancedModelMatrix, VertexAttributeType::Mat4f},
        4,
        sizeof(InstanceData),
        offsetof(InstanceData, modelMatrix),
        1
    });

    auto CellMaterial = gameWorld.add<MaterialHandle>(MaterialId("CellMaterial"));
    CellMaterial.add<ColorComponent>(helios::engine::rendering::common::types::Colors::Gray);

    // ========================================
    // Entity Setup
    // ========================================
    // cells
    auto makeCell = [&](const int position) -> GameObject {
        const auto [x, y] = toGridXY(position);

        auto cell = gameWorld.add<GameObjectHandle>(GameObjectId{}, false);
        cell.add<SceneMemberComponent>(MainScene);

        cell.trackDirty<BoundsComponent<Local>>(Triangle::boundsData());
        cell.trackDirty<BoundsComponent<World>>();
        cell.trackDirty<Rotation3DComponent<Local>>();
        cell.trackDirty<Position3DComponent<Local>>(
            static_cast<float>(x), static_cast<float>(y), 0.0f
        );
        cell.trackDirty<Position3DComponent<World>>(0.0f, 0.0f, 0.0f);
        cell.trackDirty<TransformComponent<World>>(1.0f);

        cell.add<RenderPrototypeComponent<Instanced>>(
            CellShader.handle(), CellMaterial.handle(), CellMesh.handle()
        );

        cell.add<CellNeighborComponent<GameObjectHandle>>();

        return cell;
    };

    for (int position = 0; position < CELL_COUNT; position++) {
        const bool isAlive = RAND.randomInt(0, 10) == 1;
        auto cell = makeCell(position);

        if (isAlive) {
            cell.add<CellAliveComponent<GameObjectHandle>>();
            cell.remove<CellDeadComponent<GameObjectHandle>>();
        } else {
            cell.add<CellDeadComponent<GameObjectHandle>>();
            cell.remove<CellAliveComponent<GameObjectHandle>>();
        }

        CELLS[position] = cell.handle();
    }

    for (int position = 0; position < CELL_COUNT; position++) {
        auto go = gameWorld.find(CELLS[position]);

        auto& neighbors = go->get<CellNeighborComponent<GameObjectHandle>>()->neighbors;

        auto [x, y] = toGridXY(position);

        int neighborIdx = 0;
        for (int i = x - 1; i <= x + 1; i++) {
            for (int j = y - 1; j <= y + 1; j++) {
                if (i == x && j == y) {
                    continue;
                }
                neighbors[neighborIdx++] = CELLS[toWrappedPosition(i, j)].entityId;
            }
        }
    }

    // ----------------------------------------
    // ImGui and Debug Tooling
    // ----------------------------------------
    auto imguiBackend = ImGuiGlfwOpenGLBackend(MainWindow.handle(), gameWorld.platformWorld());
    auto imguiOverlay = ImGuiOverlay::forBackend(&imguiBackend);
    auto fpsMetrics = FpsMetrics();
    auto framePacer = FramePacer();
    framePacer.setTargetFps(0.0F);
    FrameTiming frameTiming{};

    auto menu = new MainMenuWidget();
    auto fpsWidget = new FpsWidget(&fpsMetrics, &framePacer);
    auto logWidget = new LogWidget();

    auto cameraWidget = new CameraWidget(gameWorld);

    imguiOverlay.addWidget(menu);
    imguiOverlay.addWidget(fpsWidget);
    imguiOverlay.addWidget(logWidget);
    imguiOverlay.addWidget(cameraWidget);

    // ----------------------------------------
    // Logger Configuration
    // ----------------------------------------
    LogManager::getInstance().enableLogging(false);
    LogManager::getInstance().enableSink<ImGuiLogSink>(logWidget);

    // ========================================
    // Initialization of GameWorld and Game Loop
    // ========================================
    float DELTA_TIME = 0.0F;

    // ----------------------------------------
    // GameLoop Config
    // ----------------------------------------
    gameLoop
        .phase(PhaseType::Pre)

        .beginPass<EngineState>(EngineState::Any)
        .addSystem<EngineFlowSystem<EngineCommandBuffer>>()
        .flush<EngineStateManager>()
        .endPass()

        .beginPass<EngineState>(EngineState::Booting)
        .addSystem<PlatformInitSystem<PlatformCommandBuffer>>()
        .flush<GLFWPlatformManager<OpenGLBackend, WindowHandle, EngineCommandBuffer, PlatformCommandBuffer>>()
        .endPass()

        .beginPass<EngineState>(EngineState::Booted | EngineState::Running)
        .addSystem<PollEventsSystem<PlatformCommandBuffer>>()
        .addSystem<WindowCreateSystem<WindowHandle, PlatformCommandBuffer>>()
        .flush<GLFWPlatformManager<OpenGLBackend, WindowHandle, EngineCommandBuffer, PlatformCommandBuffer>>()
        .endPass()

        .beginPass<EngineState>(EngineState::Warmup)
        .addSystem<MeshUploadSystem<MeshHandle, RenderCommandBuffer>>()
        .addSystem<ShaderCompileSystem<ShaderHandle, RenderCommandBuffer>>()
        .addSystem<WarmupDoneSystem<ShaderHandle, EngineCommandBuffer>>()

        .flush<
            OpenGLMeshUploadManager<MeshHandle>,
            OpenGLShaderCompileManager<ShaderHandle, OpenGLUniformLocationCacheStrategy<ShaderHandle>>,
            EngineStateManager
        >()
        .endPass();

    gameLoop.phase(PhaseType::Main)
        .beginPass(EngineState::Running)
        .addParallelSystems(
            Lambda<GameObject, EntityMutationCommandBuffer<GameObjectEntityManager>>(
                [](UpdateContext& updateContext, EntityMutationCommandBuffer<GameObjectEntityManager>& buffer) {
                    const auto* storage =
                        updateContext.sparseSet<GameObjectHandle, CellAliveComponent<GameObjectHandle>>();

                    for (auto [entity, neighbor, aliveCmp] : updateContext.view<
                                                             GameObjectHandle,
                                                             CellNeighborComponent<GameObjectHandle>,
                                                             CellAliveComponent<GameObjectHandle>
                         >()) {
                        int alive = 0;
                        for (int i = 0; i < 8; i++) {
                            alive += storage->contains(neighbor->neighbors[i]);
                        }
                        if (alive < 2 || alive > 3) {
                            entity.deferRemove<CellAliveComponent<GameObjectHandle>>(buffer);
                            entity.deferAdd<CellDeadComponent<GameObjectHandle>>(buffer);
                            entity.deferSetInactive(buffer);
                        }
                    }
                }
            ),
            Lambda<GameObject, EntityMutationCommandBuffer<GameObjectEntityManager>>(
                [](UpdateContext& updateContext, EntityMutationCommandBuffer<GameObjectEntityManager>& buffer) {
                    const auto* storage =
                        updateContext.sparseSet<GameObjectHandle, CellAliveComponent<GameObjectHandle>>();

                    for (auto [entity, neighbor, deadCmp] : updateContext.view<
                                                            GameObjectHandle,
                                                            CellNeighborComponent<GameObjectHandle>,
                                                            CellDeadComponent<GameObjectHandle>
                         >()) {
                        int alive = 0;
                        for (int i = 0; i < 8; i++) {
                            alive += storage->contains(neighbor->neighbors[i]);
                        }
                        if (alive == 3) {
                            entity.deferRemove<CellDeadComponent<GameObjectHandle>>(buffer);
                            entity.deferAdd<CellAliveComponent<GameObjectHandle>>(buffer);
                            entity.deferSetActive(buffer);
                        }
                    }
                }
            )
        )
        .flushParallel<EntityMutationManager<GameObjectEntityManager>>()
        .endPass();

    gameLoop
        .phase(PhaseType::Post)

        .beginPass(EngineState::Running)

        .addParallelSystems<
            Serial<
                YawPitchRollUpdateSystem<CameraHandle>,
                WorldTransformSystem<CameraHandle>,
                PerspectiveCameraUpdateSystem<CameraHandle>
            >,
            Serial<WorldTransformSystem<GameObjectHandle>, WorldBoundsUpdateSystem<GameObjectHandle>>
        >()

        // this will produce render commands after scenes have been culled according to
        // their active viewports
        .addSystem<SceneMemberVisibilitySystem<GameObjectHandle, Instanced, AABBCullingStrategy<GameObjectHandle>>>(
            AABBCullingStrategy<GameObjectHandle>(), sceneMemberVisibilityRegistry
        )

        .addSystem<SceneRenderSystem<GameObjectHandle, Instanced, RenderCommandBuffer>>(sceneMemberVisibilityRegistry)
        .flush<RenderManager<OpenGLBackend, GameObjectHandle>>() // buffer -> manager
        .endPass()

        // Clear, bufferswapping
        .beginPass<EngineState>(EngineState::Running)
        .addSystem<GLFWWindowCloseSystem<WindowHandle, PlatformCommandBuffer>>()
        .addSystem<WindowBasedShutdownSystem<WindowHandle, PlatformCommandBuffer>>()
        .addSystem<ClearAllDirtySetsSystem>()
        .addSystem<ImGuiOverlayRenderSystem>(imguiOverlay)
        .addSystem<SwapBuffersSystem<WindowHandle, PlatformCommandBuffer>>()
        .flush<GLFWPlatformManager<OpenGLBackend, WindowHandle, EngineCommandBuffer, PlatformCommandBuffer>>()
        .endPass()

        .beginPass<EngineState>(EngineState::Shutdown)
        .addSystem<DestroySessionSystem>()
        .endPass();

    gameLoop.init(gameWorld.init());

    while (gameLoop.isRunning(gameWorld)) {

        framePacer.beginFrame();

        // app->eventManager().dispatchAll();
        // inputManager.poll(0.0f);

        // Game Logic Update
        const GamepadState gamepadState = GamepadState(); // = {};//inputManager->gamepadState(Gamepad::ONE);
        const auto inputSnapshot = InputSnapshot(gamepadState);

        // const auto viewportSnapshots = renderTargetsRegistry.viewportSnapshots();

        // Frame Synchronization is now done via GLFWSwapBuffersSystems
        gameLoop.update(gameWorld, DELTA_TIME, inputSnapshot); // inputSnapshot, viewportSnapshots);;

        frameTiming = framePacer.sync();
        fpsMetrics.addFrame(frameTiming);
        DELTA_TIME = frameTiming.totalFrameTime;
    }

    logger.info("Engine is now in State {0}", std::to_underlying(gameWorld.session().state<EngineState>()));

    return 0;
}