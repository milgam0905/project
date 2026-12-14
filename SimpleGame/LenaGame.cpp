#include "stdafx.h"
#include "LenaGame.h"
#include "LenaWorld.h"
#include "ArcanaWorld.h"
#include "UiText.h"
#include "RenderAssets.h"
#include "WorldGeometry.h"
#include "ResourceSprites.h"
#include <algorithm>
#include <cmath>
#include <cctype>
#include <iterator>
#include <chrono>
#include <initializer_list>

namespace
{
    using Point = RenderPoint;
    using Color = RenderColor;

    const wchar_t* const ControlGuide[] = {
        L"W A S D    이동",
        L"Space / 좌클릭    바람으로 조약돌 투척 (마나 2 / 탄약 5발)",
        L"NPC 우클릭    공격 대상 지정 / 빈 땅 우클릭    지정 해제",
        L"E    대화 · 조사 · 흡수 / 바위·조약돌 옆에서 5발 보충",
        L"F    파이어볼 (화염 습득 후 / 마나 10) / V    식량 먹기",
        L"비전투·마나 미사용 5초 뒤 자동 회복 (차오를수록 가속) / J    퀘스트 (Q/E 페이지)",
        L"H    일시정지 / K    저장 / L    불러오기 / R    새 게임"};

    const wchar_t* const OpeningStory[] = {
        L"북부 숲, 마을에서 조금 떨어진 재가 된 집.",
        L"불탄 집에 남은 유품을 살펴보고 세르딘과 브란을 만나세요.",
        L"마법 적성은 혈통으로, 효율은 자연의 이해로.",
        L"평민도 지식을 전할 수 있습니다."};

    Color C(float r, float g, float b, float a = 1)
    {
        return {r, g, b, a};
    }

    void Box(float x, float y, float w, float h, Color color)
    {
        RenderQueue::EnableTexture(false);
        RenderQueue::Color(color.r, color.g, color.b, color.a);
        RenderQueue::Begin(GL_QUADS);
        RenderQueue::Vertex(x, y);
        RenderQueue::Vertex(x + w, y);
        RenderQueue::Vertex(x + w, y + h);
        RenderQueue::Vertex(x, y + h);
        RenderQueue::End();
    }

    std::wstring SavePath(bool arcanaMode)
    {
        const std::wstring name = arcanaMode ? L"arcana-save-v4.txt" : L"lena-save-v1.txt";
        wchar_t root[MAX_PATH];
        DWORD count = GetEnvironmentVariableW(L"LOCALAPPDATA", root, MAX_PATH);
        if (!count || count >= MAX_PATH)
        {
            return name;
        }
        std::wstring directory = std::wstring(root) + L"\\SimpleGame";
        CreateDirectoryW(directory.c_str(), nullptr);
        return directory + L"\\" + name;
    }
} // namespace

struct LenaGame::Impl
{
    Renderer renderer{1280, 800};
    UiText text;
    Lena::World world;
    ResourceSprites resources;
    bool keys[256]{};
    bool help = true, quit = false;
    enum class OpeningPage
    {
        Controls,
        Story,
        Complete
    };
    OpeningPage openingPage = OpeningPage::Controls;
    bool questOpen = false;
    size_t questPage = 0;
    float time = 0;
    Point camera = WorldGeometry::Project(world.canal);
    GLuint grass = 0, dirt = 0, stone = 0;
    std::vector<Point> lake;

    struct GroundPatch
    {
        std::array<Point, 4> corners;
        GLuint texture;
        Color color;
    };

    std::vector<GroundPatch> groundPatches;
    RenderQueue::StaticMesh minimapMesh;
    std::wstring savePath;
    WorldMonitor::Snapshot monitorSnapshot;
    size_t monitorCursor = 0;
    bool monitorReady = false;
    std::chrono::steady_clock::time_point monitorStarted;

    bool Paused() const
    {
        return help || questOpen || world.gameOver;
    }

    void PrepareMonitor()
    {
        if (!WorldMonitor::Enabled() || monitorReady)
        {
            return;
        }
        Profiler::Scope scope("monitor.capture_slice");
        const auto start = std::chrono::steady_clock::now();
        // Aggregate statistics on a separate frame from the final entity slice.
        if (monitorCursor >= world.people.size())
        {
            Profiler::Scope statisticsScope("monitor.capture_statistics");
            auto summary = world.Capture(Paused(), world.people.size(), 0, true);
            summary.entities = std::move(monitorSnapshot.entities);
            monitorSnapshot = std::move(summary);
            monitorReady = true;
            Profiler::Gauge(
                "monitor.snapshot_collection_wall_ms",
                std::chrono::duration<double, std::milli>(start - monitorStarted).count());
            return;
        }
        if (!monitorCursor)
        {
            monitorStarted = start;
            monitorSnapshot.entities.reserve(world.people.size());
        }
        int captured = 0;
        // Debug builds allocate many map entries per NPC. Bound both work and elapsed time;
        // never hand a partial population snapshot to the receiver.
        do
        {
            auto part = world.Capture(Paused(), monitorCursor++, 1, false);
            for (auto& entity : part.entities)
            {
                monitorSnapshot.entities.push_back(std::move(entity));
            }
            ++captured;
        } while (monitorCursor < world.people.size() && captured < 4 &&
                 std::chrono::steady_clock::now() - start < std::chrono::milliseconds(2));
        Profiler::Count("monitor.entities_captured", captured);
        Profiler::Gauge("monitor.capture_slice_budget_ms", 2);
    }

    explicit Impl(bool arcanaMode)
        : renderer(1280, 800, !arcanaMode), world(arcanaMode), savePath(SavePath(arcanaMode))
    {
        Profiler::Scope scope("lena.scene_setup");
        if (arcanaMode)
        {
            resources.Load();
            grass = resources.Ground(0);
            dirt = resources.Ground(1);
            stone = resources.Ground(2);
        }
        else
        {
            renderer.PrepareVillageAtlas();
            grass = RenderAssets::MakeMaterial(RenderAssets::Grass);
            dirt = RenderAssets::MakeMaterial(RenderAssets::Dirt);
            stone = RenderAssets::MakeMaterial(RenderAssets::Stone);
        }
        for (int i = 0; i < 64; ++i)
        {
            float angle = i * WorldGeometry::Pi / 32;
            float r = std::sqrt(1 + .12f * std::sin(angle * 3));
            lake.push_back({world.lakeCenter.x + 5 * r * std::cos(angle),
                            world.lakeCenter.y + 4 * r * std::sin(angle)});
        }
        BuildGround();
        BuildMinimap();
        auto& terrain = world.scene.Spawn(world.scene.Root(), "LenaTerrain");
        terrain.layer = ActorLayer::Terrain;
        terrain.cull = false;
        terrain.onDraw = [this](const Actor&, const SceneView& view)
        {
            DrawTerrain(view);
        };
        auto& simulation = world.scene.Spawn(world.scene.Root(), "LenaSimulation");
        simulation.SetVisible(false);
        simulation.onUpdate = [this](Actor&, float dt)
        {
            world.Update(dt);
        };
        int variant = 0;
        for (auto position : world.houses)
        {
            if (world.arcana && variant == 0)
            {
                ++variant;
                continue;
            }
            auto& house = world.scene.Spawn(world.scene.Root(), "LenaHouse");
            house.SetPosition(position);
            const int household = variant;
            const int palette = variant++ % 8;
            house.onDraw = [this, palette, household](const Actor& actor, const SceneView& view)
            {
                if (world.arcana)
                {
                    resources.Draw("prefab_cottage", view.Screen(actor), 28.f);
                    if (Lena::Distance(world.Player().Position(), actor.Position()) < 4)
                    {
                        for (auto id : world.people)
                        {
                            const auto* resident = world.Find(id);
                            if (resident && resident->household == household && resident->indoors &&
                                !resident->state.dead &&
                                Lena::Distance(world.Player().Position(), resident->home) < 2)
                            {
                                const auto p = view.Screen(resident->home);
                                text.Draw(p.x - 32,
                                          p.y + 10,
                                          L"[E] 주민 부르기",
                                          C(.94f, .82f, .54f),
                                          .65f);
                                break;
                            }
                        }
                    }
                }
                else
                {
                    renderer.DrawHouse(view.Screen(actor), palette, .94f);
                }
            };
            house.onShadow = [this](const Actor& actor, const SceneView& view)
            {
                renderer.DrawShadow(view.Screen(actor), 60, 145);
            };
        }
        for (auto position : world.trees)
        {
            auto& tree = world.scene.Spawn(world.scene.Root(), "LenaTree");
            tree.SetPosition(position);
            const int palette = variant++ % 3;
            const float scale = 27.f + (variant % 5) * 1.7f;
            tree.onDraw = [this, palette, scale](const Actor& actor, const SceneView& view)
            {
                if (world.arcana)
                {
                    const char* models[] = {"pine_tall", "oak_mature", "spruce_young"};
                    resources.Draw(models[palette], view.Screen(actor), scale);
                }
                else
                {
                    renderer.DrawTree(view.Screen(actor), palette, .85f);
                }
            };
            tree.onShadow = [this](const Actor& actor, const SceneView& view)
            {
                renderer.DrawShadow(view.Screen(actor), 25, 100);
            };
        }
        for (auto id : world.people)
        {
            auto* person = world.Find(id);
            person->onDraw = [this](const Actor& actor, const SceneView& view)
            {
                DrawPerson(static_cast<const Lena::Person&>(actor), view);
            };
            person->onShadow = [this](const Actor& actor, const SceneView& view)
            {
                renderer.DrawShadow(view.Screen(actor), 15, 12);
            };
        }
        if (world.arcana)
        {
            BuildCastle();
            BuildBurnedHouse();
            PlaceResources();
            BuildRecordSites();
            BuildStoneSupplies();
            Landmark(world.canal, L"북부 숲 / 재가 된 집 [E]", true);
            Landmark(world.arcana->forge, L"북부 숲 마을 / 브란의 대장간 [E·F]", true);
            Landmark(world.arcana->outpost, L"기사단 초소 / 은빛 문장 [E]", false);
            for (int v = 0; v < 5; ++v)
            {
                const auto center = Arcana::Market(v);
                Landmark(center, Arcana::Villages()[v].name, false);
                Landmark({center.x + 1, center.y - 2}, L"우물 / E 음수", false);
            }
            Landmark({0, 6}, L"벨하임 영주의 성", false);
        }
        else
        {
            Landmark(world.canal, L"아르카 수로 / 깨어난 곳", true);
            Landmark(world.board, L"레나 / 창고 게시판", false);
            Landmark(world.forest, L"사슴 숲 / 먹이 이동 통로", false);
            Landmark({22, 20}, L"늑대 능선", false);
        }
        Landmark(world.arcana ? Point{world.lakeCenter.x - 6, world.lakeCenter.y} : Point{8, -7},
                 L"수원 / E 음수",
                 false);
        auto& hud = world.scene.Spawn(world.scene.Root(), "LenaHUD");
        hud.layer = ActorLayer::Interface;
        hud.cull = false;
        hud.onDraw = [this](const Actor&, const SceneView&)
        {
            Hud();
        };
        if (world.arcana)
        {
            // Rasterize the opening UI during loading, before the interactive frame clock starts.
            text.Precache(L"0123456789 HP MP Enter Esc / [] : · — ! 출혈 "
                          L"아르카나 ARCANA 재가 된 집 마력 흰색 나 파랑 물 갈색 건물 "
                          L"조작 안내 일시정지 이야기로 시작 계속하기 진행 중인 퀘스트 닫기 "
                          L"현재 진행 중인 퀘스트가 없습니다. "
                          L"첫 장을 완료했습니다. 숲과 벨하임을 자유롭게 탐험하세요. "
                          L"죽음 저장한 세계로 돌아가거나 새로 시작하세요. 불러오기 새 게임");
            for (auto row : ControlGuide)
            {
                text.Precache(row);
            }
            for (auto row : OpeningStory)
            {
                text.Precache(row);
            }
            text.Precache(world.arcana->Objective());
            for (const auto& village : Arcana::Villages())
            {
                text.Precache(village.name);
            }
            for (auto id : world.people)
            {
                text.Precache(world.Find(id)->displayName);
            }
        }
    }

    ~Impl()
    {
        RenderQueue::Flush();
        if (!world.arcana)
        {
            for (GLuint texture : {grass, dirt, stone})
            {
                glDeleteTextures(1, &texture);
            }
        }
    }

    void Prop(const std::string& model, Point position, float scale = 42.f)
    {
        auto& actor = world.scene.Spawn(world.scene.Root(), "ArcanaResourceProp");
        actor.SetPosition(position);
        if (world.arcana && model.find("rock_") == 0)
        {
            world.arcana->RegisterStone(position);
        }
        actor.onDraw = [this, model, scale](const Actor& object, const SceneView& view)
        {
            resources.Draw(model, view.Screen(object), scale);
        };
    }

    void BuildCastle()
    {
        Profiler::Scope scope("arcana.castle_build");
        auto masonry = [&](Point center, Point halfSize, float height, bool keep)
        {
            auto& part = world.scene.Spawn(world.scene.Root(), "ArcanaCastleMasonry");
            part.SetPosition(center);
            part.onDraw = [halfSize, height, keep](const Actor& actor, const SceneView& view)
            {
                Profiler::Scope drawScope("arcana.castle_submit");
                const auto center = actor.Position();
                auto block = [&](Point c, Point half, float base, float top)
                {
                    const Point a{c.x - half.x, c.y - half.y};
                    const Point b{c.x + half.x, c.y - half.y};
                    const Point d{c.x - half.x, c.y + half.y};
                    const Point e{c.x + half.x, c.y + half.y};
                    auto face = [&](Point p, Point q, float low, float high, Color color)
                    {
                        RenderQueue::Color(color.r, color.g, color.b, color.a);
                        for (auto vertex : {view.Screen(p, low),
                                            view.Screen(q, low),
                                            view.Screen(q, high),
                                            view.Screen(p, high)})
                        {
                            RenderQueue::Vertex(vertex.x, vertex.y);
                        }
                    };
                    RenderQueue::EnableTexture(false);
                    RenderQueue::Begin(GL_QUADS);
                    face(b, e, base, top, C(.28f, .31f, .34f));
                    face(e, d, base, top, C(.43f, .46f, .47f));
                    RenderQueue::Color(.56f, .57f, .54f, 1);
                    for (auto p : {a, b, e, d})
                    {
                        const auto vertex = view.Screen(p, top);
                        RenderQueue::Vertex(vertex.x, vertex.y);
                    }
                    RenderQueue::End();
                    // Horizontal stone courses give the walls scale without new textures.
                    RenderQueue::Color(.19f, .22f, .24f, .55f);
                    RenderQueue::Begin(GL_LINES);
                    for (float z = base + 16; z < top; z += 16)
                    {
                        for (auto p : {b, e, e, d})
                        {
                            const auto vertex = view.Screen(p, z);
                            RenderQueue::Vertex(vertex.x, vertex.y);
                        }
                    }
                    RenderQueue::End();
                };
                block(center, halfSize, 0, height);
                for (float x = -halfSize.x; x <= halfSize.x + .01f; x += .8f)
                {
                    block({center.x + x, center.y - halfSize.y}, {.23f, .23f}, height, height + 12);
                    block({center.x + x, center.y + halfSize.y}, {.23f, .23f}, height, height + 12);
                }
                for (float y = -halfSize.y + .8f; y < halfSize.y; y += .8f)
                {
                    block({center.x - halfSize.x, center.y + y}, {.23f, .23f}, height, height + 12);
                    block({center.x + halfSize.x, center.y + y}, {.23f, .23f}, height, height + 12);
                }
                if (keep)
                {
                    const auto flag = view.Screen(center, height + 60);
                    Box(flag.x - 1, flag.y, 3, 60, C(.3f, .25f, .18f));
                    Box(flag.x + 2, flag.y + 2, 30, 20, C(.42f, .07f, .12f));
                    Box(flag.x + 13, flag.y + 6, 6, 11, C(.86f, .68f, .3f));
                }
            };
        };
        masonry({0, -1.4f}, {2.2f, 2.1f}, 170, true);
        masonry({-4.6f, 0}, {.3f, 4.3f}, 62, false);
        masonry({4.6f, 0}, {.3f, 4.3f}, 62, false);
        masonry({0, -4.6f}, {4.3f, .3f}, 62, false);
        masonry({-3, 4.6f}, {1.5f, .3f}, 62, false);
        masonry({3, 4.6f}, {1.5f, .3f}, 62, false);
        for (float x : {-3.9f, 3.9f})
        {
            for (float y : {-3.9f, 3.9f})
            {
                masonry({x, y}, {.95f, .95f}, 104, true);
            }
        }
    }

    void BuildBurnedHouse()
    {
        Profiler::Scope scope("arcana.burned_house_build");
        const Point origin = world.canal;
        auto& ground = world.scene.Spawn(world.scene.Root(), "ArcanaBurnedGround");
        ground.SetPosition(origin);
        ground.layer = ActorLayer::Terrain;
        // Terrain is sorted by depth too: draw the scar after the base terrain.
        ground.depthBias = 10000.f;
        ground.onDraw = [this](const Actor& actor, const SceneView& view)
        {
            Profiler::Scope drawScope("arcana.burned_ground_submit");
            const auto origin = actor.Position();
            auto ash = [&](Point center, float radiusX, float radiusY, Color color, int seed)
            {
                RenderQueue::EnableTexture(false);
                RenderQueue::Color(color.r, color.g, color.b, color.a);
                RenderQueue::Begin(GL_TRIANGLE_FAN);
                auto p = view.Screen(center);
                RenderQueue::Vertex(p.x, p.y);
                for (int i = 0; i <= 20; ++i)
                {
                    const float angle = (i % 20) * WorldGeometry::Pi / 10;
                    const float edge = 1.f + .14f * std::sin(angle * 5 + seed);
                    p = view.Screen(Point{center.x + std::cos(angle) * radiusX * edge,
                                          center.y + std::sin(angle) * radiusY * edge});
                    RenderQueue::Vertex(p.x, p.y);
                }
                RenderQueue::End();
            };
            ash(origin, 3.7f, 2.9f, C(.12f, .105f, .09f, .65f), 1);
            ash(origin, 2.8f, 2.2f, C(.065f, .062f, .057f, .86f), 3);
            resources.Draw("foundation_2x2", view.Screen(origin), 44.f, 1.f, true);
            for (int i = 0; i < 45; ++i)
            {
                const float angle = i * 2.39996f;
                const float radius = .5f + std::sqrt(i / 44.f) * 2.8f;
                Point p{origin.x + std::cos(angle) * radius,
                        origin.y + std::sin(angle) * radius * .75f};
                const float size = .08f + (i % 4) * .035f;
                ash(p, size * 1.8f, size, C(.43f, .42f, .38f, .55f), i);
            }
        };

        // Each upright or fallen piece has its own world foot for Actor depth sorting.
        auto timber = [&](const char* model, Point offset, float scale)
        {
            auto& actor = world.scene.Spawn(world.scene.Root(), "ArcanaCharredTimber");
            actor.SetPosition({origin.x + offset.x, origin.y + offset.y});
            const std::string sprite = model;
            if (sprite.find("rock_") == 0)
            {
                world.arcana->RegisterStone(actor.Position());
            }
            actor.onDraw = [this, sprite, scale](const Actor& object, const SceneView& view)
            {
                resources.Draw(sprite, view.Screen(object), scale, 1.f, true);
            };
        };
        timber("wall_window_2m", {-1.45f, -1.1f}, 33.f);
        timber("post_2p5m", {-1.6f, -1.2f}, 34.f);
        timber("post_2p5m", {.2f, -1.2f}, 26.f);
        timber("post_2p5m", {1.6f, -1.f}, 19.f);
        timber("beam_2m", {-1.5f, -1.25f}, 34.f);
        timber("stump", {-3.3f, .6f}, 32.f);
        timber("stump", {2.8f, -1.7f}, 24.f);
        for (int i = 0; i < 13; ++i)
        {
            const float angle = i * 2.39996f;
            const float radius = 1.4f + (i % 4) * .45f;
            timber(i % 3 == 0 ? "rock_03" : "beam_2m",
                   {std::cos(angle) * radius, std::sin(angle) * radius * .7f},
                   12.f + (i % 4) * 4.f);
        }
        auto& keepsake = world.scene.Spawn(world.scene.Root(), "ArcanaOpeningKeepsake");
        keepsake.SetPosition({origin.x + .5f, origin.y + .4f});
        keepsake.onDraw = [this](const Actor& actor, const SceneView& view)
        {
            if (world.arcana->State().step < 2)
            {
                resources.Draw("chest_rigged", view.Screen(actor), 27.f);
            }
        };
    }

    void PlaceResources()
    {
        Profiler::Scope scope("resource.place_props");
        for (int v = 0; v < 5; ++v)
        {
            const auto c = Arcana::Market(v);
            // The well occupies the existing drinking interaction, not a new random marker.
            Prop("well", {c.x + 1, c.y - 2}, 35.f);
            Prop("table", {c.x + 3.2f, c.y + 2.2f}, 34.f);
            Prop("bench", {c.x + 3.2f, c.y + 3}, 34.f);
            Prop("crate_open", {c.x + 4.2f, c.y + 1.5f}, 36.f);
            Prop("sack", {c.x + 4.5f, c.y + 2.2f}, 36.f);
            Prop("barrel", {c.x - 3.1f, c.y + 1.1f}, 35.f);
            Prop("bucket", {c.x + 1.6f, c.y - 2.4f}, 36.f);
        }
        const auto forge = world.arcana->forge;
        Prop("anvil", forge, 45.f);
        Prop("hammer", {forge.x + .4f, forge.y + .1f}, 42.f);
        Prop("firewood_stack", {forge.x - 1.4f, forge.y + .4f}, 38.f);
        Prop("barrel", {forge.x + 1.5f, forge.y + .2f}, 38.f);
        size_t index = 0;
        for (auto house : world.houses)
        {
            Prop(index++ % 2 ? "lantern" : "clay_pot", {house.x + 1.5f, house.y + 1.4f}, 34.f);
        }
        index = 0;
        for (auto tree : world.trees)
        {
            // Reuse clear ground near existing vegetation; never cover a path or water.
            Point p{tree.x + 1.1f, tree.y + .6f};
            if (++index % 3 != 0 || !world.Walkable(p) || world.arcana->Location(p, 12) >= 0)
            {
                continue;
            }
            const char* plants[] = {"fern", "shrub", "grass_clump_01", "mushrooms", "rock_01"};
            Prop(plants[(index / 3) % 5], p, 38.f);
        }
        for (int i = 0; i < 18; ++i)
        {
            float angle = i * WorldGeometry::Pi / 9;
            Point p{world.lakeCenter.x + 5.8f * std::cos(angle),
                    world.lakeCenter.y + 4.8f * std::sin(angle)};
            if (world.Walkable(p))
            {
                Prop(i % 3 ? "reeds" : "rock_02", p, 38.f);
            }
        }
    }

    void BuildStoneSupplies()
    {
        const auto& supplies = world.arcana->StoneSupplies();
        for (size_t i = 0; i < supplies.size(); ++i)
        {
            if (supplies[i].existingVisual)
            {
                continue;
            }
            auto& actor = world.scene.Spawn(world.scene.Root(), "ArcanaStoneSupply");
            actor.SetPosition(supplies[i].position);
            const bool boulder = supplies[i].boulder;
            actor.onDraw = [this, boulder](const Actor& object, const SceneView& view)
            {
                const auto center = view.Screen(object);
                if (boulder)
                {
                    resources.Draw("rock_02", center, 25.f);
                }
                const RenderPoint offsets[] = {{-12, 6}, {-5, 13}, {7, 9}, {15, 3}};
                for (int pebble = 0; pebble < 4; ++pebble)
                {
                    resources.Draw(pebble % 2 ? "rock_03" : "rock_01",
                                   {center.x + offsets[pebble].x, center.y + offsets[pebble].y},
                                   6.5f + (pebble * 3) % 5);
                }
            };
        }
    }

    void BuildRecordSites()
    {
        for (size_t index = 0; index < Arcana::RecordSites().size(); ++index)
        {
            auto& actor = world.scene.Spawn(world.scene.Root(), "ArcanaRecordSite");
            actor.SetPosition(world.arcana->RecordPosition(index));
            if (std::string(Arcana::RecordSites()[index].model).find("rock_") == 0)
            {
                world.arcana->RegisterStone(actor.Position(), true, true, 7);
            }
            actor.onDraw = [this, index](const Actor& object, const SceneView& view)
            {
                if (world.arcana->State().step < 7)
                {
                    return;
                }
                const auto& site = Arcana::RecordSites()[index];
                const auto position = view.Screen(object);
                resources.Draw(site.model, position, index == 4 ? 44.f : 32.f);
                if (world.arcana->QuestSite() == static_cast<int>(index) &&
                    Lena::Distance(world.Player().Position(), object.Position()) < 4)
                {
                    text.Draw(position.x - 140,
                              position.y - 70,
                              std::wstring(site.name) + L" [E]",
                              C(.95f, .83f, .54f),
                              .65f);
                }
            };
        }
    }

    void Landmark(Point position, const std::wstring& name, bool mystical)
    {
        auto& actor = world.scene.Spawn(world.scene.Root(), "LenaLandmark");
        actor.SetPosition(position);
        actor.onDraw = [this, name, mystical](const Actor& object, const SceneView& view)
        {
            auto p = view.Screen(object);
            Box(p.x - 10, p.y - 36, 20, 36, C(.27f, .28f, .25f));
            if (mystical)
            {
                renderer.DrawFire({p.x, p.y - 30}, .6f, true);
            }
            text.Draw(p.x - 100, p.y - 78, name, C(.79f, .78f, .59f), .72f);
        };
    }

    void Ground(
        const SceneView& view, Point a, Point b, Point c, Point d, GLuint texture, Color color)
    {
        RenderQueue::EnableTexture(true);
        RenderQueue::Texture(texture);
        RenderQueue::Color(color.r, color.g, color.b, color.a);
        RenderQueue::Begin(GL_QUADS);
        for (Point p : {a, b, c, d})
        {
            auto screen = view.Screen(p);
            RenderQueue::TexCoord(p.x * .7f, p.y * .7f);
            RenderQueue::Vertex(screen.x, screen.y);
        }
        RenderQueue::End();
        RenderQueue::EnableTexture(false);
    }

    void BuildGround()
    {
        auto ground = [&](Point a, Point b, Point c, Point d, GLuint texture, Color color)
        {
            groundPatches.push_back({{a, b, c, d}, texture, color});
        };
        float extent = world.extent;
        if (world.arcana)
        {
            const auto corners = Arcana::MapCorners();
            ground(corners[0], corners[1], corners[2], corners[3], grass, C(.52f, .59f, .49f));
            for (const auto& road : Arcana::Roads())
            {
                const float length = std::max(.01f, Lena::Distance(road.start, road.end));
                const Point normal{-(road.end.y - road.start.y) / length * 1.1f,
                                   (road.end.x - road.start.x) / length * 1.1f};
                ground({road.start.x + normal.x, road.start.y + normal.y},
                       {road.end.x + normal.x, road.end.y + normal.y},
                       {road.end.x - normal.x, road.end.y - normal.y},
                       {road.start.x - normal.x, road.start.y - normal.y},
                       dirt,
                       C(.62f, .60f, .51f));
            }
            for (int v = 0; v < 5; ++v)
            {
                const auto center = Arcana::Market(v);
                const float size = v == 0 ? 4.5f : 2.5f;
                ground({center.x - size, center.y - size},
                       {center.x + size, center.y - size},
                       {center.x + size, center.y + size},
                       {center.x - size, center.y + size},
                       stone,
                       C(.63f, .59f, .48f));
            }
            ground({-5.5f, -5.5f},
                   {5.5f, -5.5f},
                   {5.5f, 5.5f},
                   {-5.5f, 5.5f},
                   stone,
                   C(.46f, .47f, .44f));
            return;
        }
        ground({-extent, -extent},
               {extent, -extent},
               {extent, extent},
               {-extent, extent},
               grass,
               C(.52f, .59f, .49f));
        ground({-13, 9}, {-6, 9}, {-6, 20}, {-13, 20}, dirt, C(.63f, .57f, .40f));
        // Curved continuous paths, not square walk tiles. Collision stays in world coordinates.
        for (int branch = 0; branch < (world.arcana ? 6 : 3); ++branch)
        {
            Point start = branch == 0 ? world.canal : world.square;
            Point end = branch == 0 ? world.square : branch == 1 ? world.forest : Point{-10, 18};
            if (world.arcana && branch > 0)
            {
                end = branch <= 4 ? Arcana::Villages()[branch].center : world.arcana->forge;
            }
            Point previous = start;
            for (int i = 1; i <= 28; ++i)
            {
                float t = i / 28.f;
                Point next{start.x + (end.x - start.x) * t +
                               std::sin(t * WorldGeometry::Pi) * (world.arcana ? .4f : 2.f),
                           start.y + (end.y - start.y) * t};
                float length = std::max(.01f, Lena::Distance(previous, next));
                Point normal{-(next.y - previous.y) / length * .9f,
                             (next.x - previous.x) / length * .9f};
                ground({previous.x + normal.x, previous.y + normal.y},
                       {next.x + normal.x, next.y + normal.y},
                       {next.x - normal.x, next.y - normal.y},
                       {previous.x - normal.x, previous.y - normal.y},
                       dirt,
                       C(.62f, .60f, .51f));
                previous = next;
            }
        }
        ground({-20, -21}, {-13, -21}, {-13, -14}, {-20, -14}, stone, C(.51f, .59f, .58f));
        ground({-3, 1}, {3, 1}, {3, 7}, {-3, 7}, stone, C(.67f, .62f, .51f));
        if (world.arcana)
        {
            for (const auto& village : Arcana::Villages())
            {
                const auto p = village.center;
                ground({p.x - 3, p.y - 3},
                       {p.x + 3, p.y - 3},
                       {p.x + 3, p.y + 3},
                       {p.x - 3, p.y + 3},
                       stone,
                       C(.63f, .59f, .48f));
            }
        }
    }

    void DrawTerrain(const SceneView& view)
    {
        Profiler::Scope scope("lena.terrain_submit");
        for (const auto& patch : groundPatches)
        {
            Ground(view,
                   patch.corners[0],
                   patch.corners[1],
                   patch.corners[2],
                   patch.corners[3],
                   patch.texture,
                   patch.color);
        }
        renderer.DrawWaterPolygon(lake);
    }

    Point MapPoint(Point worldPosition) const
    {
        auto projected = WorldGeometry::Project(worldPosition);
        const float scale =
            world.arcana ? 172.f / (Arcana::MapHalfPixels * 2) : 246.f / (world.extent * 168.f);
        return {1125 + projected.x * scale, 126 + projected.y * scale};
    }

    void BuildMinimap()
    {
        Profiler::Scope scope("arcana.minimap_build");
        std::vector<RenderQueue::VertexData> vertices;
        std::vector<GLuint> indices;
        auto triangle = [&](Point a, Point b, Point c, Color color)
        {
            for (auto p : {a, b, c})
            {
                const auto point = MapPoint(p);
                indices.push_back(static_cast<GLuint>(vertices.size()));
                vertices.push_back({point.x, point.y, 0, 0, color.r, color.g, color.b, color.a});
            }
        };
        auto quad = [&](Point a, Point b, Point c, Point d, Color color)
        {
            triangle(a, b, c, color);
            triangle(a, c, d, color);
        };
        // Reuse the actual terrain patches and shoreline, in the same drawing order.
        for (const auto& patch : groundPatches)
        {
            quad(patch.corners[0],
                 patch.corners[1],
                 patch.corners[2],
                 patch.corners[3],
                 patch.color);
        }
        for (size_t i = 0; i < lake.size(); ++i)
        {
            triangle(world.lakeCenter, lake[i], lake[(i + 1) % lake.size()], C(.18f, .43f, .63f));
        }
        for (auto p : world.trees)
        {
            quad({p.x - .6f, p.y - .6f},
                 {p.x + .6f, p.y - .6f},
                 {p.x + .6f, p.y + .6f},
                 {p.x - .6f, p.y + .6f},
                 C(.13f, .29f, .18f));
        }
        for (auto p : world.houses)
        {
            quad({p.x - 1.5f, p.y - 1.2f},
                 {p.x + 1.5f, p.y - 1.2f},
                 {p.x + 1.5f, p.y + 1.2f},
                 {p.x - 1.5f, p.y + 1.2f},
                 C(.74f, .50f, .26f));
        }
        minimapMesh.Upload(vertices, indices);
        Profiler::Count("arcana.minimap_builds");
        Profiler::Gauge("arcana.minimap_cache_bytes",
                        static_cast<double>(vertices.size() * sizeof(RenderQueue::VertexData) +
                                            indices.size() * sizeof(GLuint)));
    }

    void DrawMinimap()
    {
        Profiler::Scope scope("arcana.minimap_submit");
        Box(990, 16, 270, 220, C(.025f, .04f, .05f, .94f));
        RenderQueue::EnableTexture(false);
        minimapMesh.Draw();
        auto mark = [&](Point position, Color color, float size)
        {
            auto p = MapPoint(position);
            Box(p.x - size * .5f, p.y - size * .5f, size, size, color);
        };
        for (auto id : world.people)
        {
            const auto* p = world.Find(id);
            if (p && !p->indoors && !p->state.dead && p->role != Lena::Role::Player &&
                (p->species == Lena::Species::Human || p->beast))
            {
                mark(p->Position(), p->beast ? C(.95f, .2f, .2f) : C(.3f, .85f, .6f), 2);
            }
        }
        mark(world.canal, C(.95f, .4f, .2f), 5);
        mark(world.arcana->forge, C(1, .85f, .3f), 5);
        mark(world.arcana->outpost, C(.7f, .8f, 1), 5);
        for (const auto& village : Arcana::Villages())
        {
            mark(village.center, C(1, .8f, .3f), village.id == "belheim" ? 7.f : 4.f);
            auto p = MapPoint(village.center);
            text.Draw(p.x + 3, p.y - 13, village.name.substr(0, 5), C(1, .92f, .7f), .45f);
        }
        Point questTarget;
        if (world.arcana->MiniQuestMapTarget(questPage, questTarget))
        {
            mark(questTarget, C(.08f, .06f, .02f), 9);
            mark(questTarget, C(1, .85f, .2f), 6);
        }
        else if (world.arcana->QuestSite() >= 0)
        {
            mark(world.arcana->QuestDestination(), C(.08f, .06f, .02f), 9);
            mark(world.arcana->QuestDestination(), C(1, .85f, .2f), 6);
        }
        mark(world.Player().Position(), C(0, 0, 0), 8);
        mark(world.Player().Position(), C(1, 1, 1), 5);
        text.Draw(1006, 213, L"흰색: 나 · 파랑: 물 · 갈색: 건물", C(.85f, .87f, .82f), .57f);
    }

    std::string PersonSprite(const Lena::Person& person) const
    {
        const auto& s = person.state;
        const std::string model =
            person.species == Lena::Species::Deer                                   ? "deer"
            : person.species == Lena::Species::Goat                                 ? "goat"
            : person.species == Lena::Species::Boar                                 ? "boar"
            : person.species == Lena::Species::Wolf                                 ? "wolf"
            : person.role == Lena::Role::Player                                     ? "protagonist"
            : person.role == Lena::Role::Guard || person.role == Lena::Role::Bandit ? "guard"
            : person.key == "bran_01"                                               ? "blacksmith"
                                                                                    : "villager";
        const int direction = WorldGeometry::FacingDirection(person.visualDirection);
        bool attack = s.action == Lena::Action::Attack || s.action == Lena::Action::Kill;
        if (person.role == Lena::Role::Player)
        {
            attack = world.arcana->attackSeconds > 0;
        }
        const char* clip = s.dead                     ? "dead"
                           : attack                   ? "attack"
                           : person.motionSeconds > 0 ? "walk"
                                                      : "idle";
        int frame =
            s.dead ? 0
            : attack && person.role == Lena::Role::Player
                ? std::min(5, static_cast<int>((1 - world.arcana->attackSeconds / .22f) * 6))
                : static_cast<int>((person.motionSeconds > 0 ? s.stride : time * 4) +
                                   static_cast<float>(person.GetId() % 6)) %
                      6;
        return model + "." + clip + "." + std::to_string(direction) + "." + std::to_string(frame);
    }

    void DrawPerson(const Lena::Person& person, const SceneView& view)
    {
        const auto& s = person.state;
        auto foot = view.Screen(person);
        if (world.arcana)
        {
            resources.Draw(PersonSprite(person),
                           foot,
                           38.f,
                           1.f,
                           false,
                           world.arcana->SelectedTarget() == person.GetId());
        }
        if (s.dead)
        {
            if (!world.arcana)
            {
                Box(foot.x - 17, foot.y - 9, 34, 10, C(.23f, .16f, .14f, .85f));
            }
            if (Lena::Distance(person.Position(), world.Player().Position()) < 3)
            {
                text.Draw(foot.x - 36,
                          foot.y - 32,
                          person.displayName + L" †",
                          C(.62f, .57f, .51f),
                          .65f);
            }
            return;
        }
        if (world.arcana && world.arcana->BleedingNow(person.GetId()))
        {
            const float drop = std::fmod(time * 18 + static_cast<float>(person.GetId() % 9), 12.f);
            Box(foot.x + 13, foot.y - 40 + drop, 2, 4, C(.85f, .06f, .08f, .8f));
        }
        if (!world.arcana)
        {
            int frame = static_cast<int>(s.stride) % 8;
            if (person.species == Lena::Species::Human)
            {
                renderer.DrawCharacter(foot,
                                       static_cast<int>(person.role),
                                       s.facing > 0 ? 1 : 3,
                                       frame,
                                       person.role == Lena::Role::Player);
            }
            else if (person.species == Lena::Species::Wolf)
            {
                renderer.DrawCachedModel(foot, RenderAssets::Wolf, frame % 4, s.facing);
            }
            else
            {
                renderer.DrawAnimal(foot, 0, s.stride, s.facing);
            }
        }
        if (world.arcana && person.species == Lena::Species::Human)
        {
            const int marker = world.arcana->MiniQuestMarker(person);
            if (marker)
            {
                const auto color = marker == 3   ? C(.45f, 1, .65f)
                                   : marker == 2 ? C(1, .83f, .25f)
                                                 : C(.7f, .72f, .75f);
                text.DrawCentered(foot.x, foot.y - 109, L"!", color, .68f);
            }
        }
        if (world.arcana && world.arcana->LostHouseEnemy(person))
        {
            RenderQueue::EnableTexture(false);
            RenderQueue::Color(1, .78f, .2f, 1);
            RenderQueue::Begin(GL_QUADS);
            RenderQueue::Vertex(foot.x - 25, foot.y - 71);
            RenderQueue::Vertex(foot.x - 20, foot.y - 66);
            RenderQueue::Vertex(foot.x - 25, foot.y - 61);
            RenderQueue::Vertex(foot.x - 30, foot.y - 66);
            RenderQueue::End();
        }
        float maximum = world.arcana                             ? person.maxHealth
                        : person.species == Lena::Species::Human ? 100.f
                        : person.species == Lena::Species::Wolf  ? 60.f
                                                                 : 45.f;
        if (s.health < maximum)
        {
            Box(foot.x - 18, foot.y - 65, 36, 4, C(.14f, .09f, .09f));
            Box(foot.x - 18, foot.y - 65, 36 * s.health / maximum, 4, C(.7f, .25f, .21f));
        }
        if (Lena::Distance(person.Position(), world.Player().Position()) < 3 &&
            person.role != Lena::Role::Player)
        {
            text.Draw(foot.x - 45,
                      foot.y - 92,
                      person.displayName + L" · " + Lena::Label(s.action),
                      C(.86f, .84f, .72f),
                      .65f);
        }
    }

    void DrawNotifications(float bottom = 782.f)
    {
        Profiler::Scope scope("ui.notifications_submit");
        constexpr size_t Columns = 60;
        constexpr float LineHeight = 28.f;
        constexpr float FontScale = .75f;
        const auto now = Lena::Message::Clock::now();
        world.ExpireMessages(now);
        Profiler::Gauge("ui.notifications_visible", static_cast<double>(world.messages.size()));

        struct Row
        {
            std::wstring text;
            Color color;
        };

        std::vector<Row> rows;
        for (const auto& message : world.messages)
        {
            const float age = std::chrono::duration<float>(now - message.created).count();
            const float opacity = std::clamp((5.f - age) / .5f, 0.f, 1.f);
            const bool highlight =
                message.kind == Lena::MessageKind::Item || message.kind == Lena::MessageKind::Quest;
            const Color color =
                highlight ? C(.94f, .82f, .54f, opacity) : C(.88f, .89f, .85f, opacity);
            size_t start = 0;
            while (start < message.text.size())
            {
                const auto newline = message.text.find(L'\n', start);
                const auto end = std::min(std::min(start + Columns, message.text.size()), newline);
                rows.push_back({message.text.substr(start, end - start), color});
                start = end + (end == newline ? 1 : 0);
            }
        }
        float y = bottom - static_cast<float>(rows.size()) * LineHeight;
        for (const auto& row : rows)
        {
            // No fixed empty panel: only live rows cover a small strip of the viewport.
            Box(18, y - 3, 1120, LineHeight, C(.025f, .04f, .05f, .68f * row.color.a));
            text.Draw(34, y, row.text, row.color, FontScale);
            y += LineHeight;
        }
    }

    void Hud()
    {
        Profiler::Scope scope("lena.hud");
        if (world.arcana)
        {
            ArcanaHud();
            return;
        }
        const Color ink = C(.85f, .87f, .82f), gold = C(.88f, .74f, .46f);
        Box(18, 16, 930, 126, C(.025f, .05f, .055f, .94f));
        text.Draw(34, 25, L"잔향의 땅 · 레나 계곡 / 물 아래에서 들린 이름", gold, 1.1f);
        std::wstring objective =
            world.prologue == 0 ? L"[1] 리아를 믿고 동행  [2] 혼자 출구 찾기 (30분 기한)"
            : world.investigation == 0
                ? L"레나 게시판으로 이동 → [1] 수로 조사 우선  [2] 숲 조사 우선"
            : !world.waterClue || !world.forestClue
                ? L"[E] 수로와 사슴 숲의 두 단서 확인 / 주요 인물이 없어도 기록은 남는다"
            : world.minutes < 180 ? L"두 원인을 확인했다. 숲의 후속 사건은 세계 시간 180분부터"
            : world.corridor      ? L"통로 복구 완료. 생태계와 주민의 선택은 계속된다."
            : world.hunting       ? L"늑대 사냥 중. 실제 전투 결과만 개체 수에 반영된다."
            : world.corridorWork > 0
                ? L"숲 현장 작업 잔여 " + std::to_wstring(static_cast<int>(world.corridorWork)) +
                      L"분 (위험 중단)"
                : L"숲 현장에서 [1] 통로 복구 (120분 노동)  [2] 늑대 사냥";
        text.Draw(34, 68, objective, ink, .84f);
        text.Draw(
            34,
            107,
            L"WASD 이동  SPACE 공격(주민도 피격)  E 조사·유품  K 저장  L 불러오기  H 일시정지",
            ink,
            .73f);
        Box(980, 16, 280, 330, C(.025f, .05f, .055f, .94f));
        text.Draw(995,
                  25,
                  L"레나 지도 · 인구 " + std::to_wstring(world.Population(Lena::Species::Human)),
                  gold,
                  .82f);
        auto marker = [&](Point p, Color color, float size)
        {
            Box(1118 + p.x * 4, 190 + p.y * 4, size, size, color);
        };
        for (auto p : world.houses)
        {
            marker(p, C(.62f, .53f, .35f), 7);
        }
        for (auto id : world.people)
        {
            const auto* p = world.Find(id);
            if (!p || p->state.dead)
            {
                continue;
            }
            marker(p->Position(),
                   p->role == Lena::Role::Player       ? gold
                   : p->species == Lena::Species::Wolf ? C(.8f, .25f, .2f)
                                                       : C(.35f, .67f, .51f),
                   p->role == Lena::Role::Player ? 6.f : 2.f);
        }
        marker(world.canal, C(.4f, .8f, .9f), 6);
        marker(world.board, gold, 6);
        marker(world.forest, C(.5f, .85f, .4f), 6);
        text.Draw(995, 312, L"청록: 수로 / 금색: 게시판 / 연두: 숲", ink, .57f);
        Box(18, 740, 1060, 42, C(.025f, .05f, .055f, .75f));
        int clock = (360 + static_cast<int>(world.minutes)) % 1440;
        text.Draw(34,
                  749,
                  L"HP " + std::to_wstring(static_cast<int>(world.Player().state.health)) +
                      L"   시각 " + std::to_wstring(clock / 60) + L":" +
                      std::to_wstring(clock % 60) + L"   식량 " +
                      std::to_wstring(static_cast<int>(world.town.food)) + L"   늑대 " +
                      std::to_wstring(world.Population(Lena::Species::Wolf)) + L"   사슴 " +
                      std::to_wstring(world.Population(Lena::Species::Deer)),
                  gold,
                  .85f);
        DrawNotifications(730.f);
        if (help || world.gameOver)
        {
            Box(215, 178, 830, 350, C(.02f, .035f, .045f, .98f));
            text.Draw(244,
                      201,
                      world.gameOver ? L"죽음 — 세계 전체를 불러오거나 새로 시작하십시오"
                                     : L"아르카 수로에서 깨어나다",
                      gold,
                      1.12f);
            text.Draw(244,
                      252,
                      L"리아와 동행하거나 혼자 레나로 향하세요. 선택은 직접 합니다.",
                      ink,
                      .78f);
            text.Draw(244,
                      291,
                      L"늑대의 사냥, 약탈자의 위협, 경비의 개입이 실제 전투로 이어집니다.",
                      ink,
                      .75f);
            text.Draw(244,
                      330,
                      L"누구도 불사신이 아닙니다. 죽음은 유품·기억·신고·노동 공백을 남깁니다.",
                      ink,
                      .78f);
            text.Draw(244,
                      369,
                      L"E 상호작용 / 1·2 사건 선택 / K 전체 저장 / L 전체 불러오기 / R 새 세계",
                      ink,
                      .78f);
            text.Draw(
                244, 418, L"저장 슬롯: LOCALAPPDATA / SimpleGame / lena-save-v1.txt", ink, .72f);
            text.Draw(244,
                      474,
                      world.gameOver ? L"[L] 저장한 세계로 복귀  [R] 모든 상태를 초기화하여 새 게임"
                                     : L"[H] 시작 / 일시정지 해제",
                      gold,
                      .9f);
        }
    }

    void ArcanaControls()
    {
        const Color ink = C(.85f, .87f, .82f), gold = C(.88f, .74f, .46f);
        text.Draw(198,
                  170,
                  openingPage == OpeningPage::Controls ? L"조작 안내" : L"일시정지 · 조작 안내",
                  gold,
                  1.1f);
        for (size_t row = 0; row < std::size(ControlGuide); ++row)
        {
            text.Draw(198, 236 + static_cast<float>(row) * 44, ControlGuide[row], ink, .8f);
        }
        text.Draw(198,
                  598,
                  openingPage == OpeningPage::Controls ? L"[Enter / H] 이야기로"
                                                       : L"[Enter / H / Esc] 계속하기",
                  gold,
                  .95f);
    }

    void ArcanaStory()
    {
        const Color ink = C(.85f, .87f, .82f), gold = C(.88f, .74f, .46f);
        text.Draw(198, 170, L"아르카나 : ARCANA — 재가 된 집", gold, 1.1f);
        text.Draw(198, 255, OpeningStory[0], ink, .86f);
        text.Draw(198, 310, OpeningStory[1], ink, .8f);
        text.Draw(198, 380, OpeningStory[2], ink, .8f);
        text.Draw(198, 424, OpeningStory[3], ink, .8f);
        text.Draw(198, 598, L"[Enter / H] 시작", gold, .95f);
    }

    void ArcanaQuest()
    {
        Profiler::Scope scope("ui.quest_window");
        const Color ink = C(.85f, .87f, .82f), gold = C(.88f, .74f, .46f);
        const size_t pages = world.arcana->QuestPageCount();
        questPage = std::min(questPage, pages - 1);
        text.Draw(198, 170, world.arcana->QuestPageTitle(questPage), gold, 1.1f);
        text.Draw(
            978, 174, std::to_wstring(questPage + 1) + L" / " + std::to_wstring(pages), ink, .7f);
        float y = 238;
        for (const auto& line : world.arcana->QuestPageJournal(questPage))
        {
            size_t start = 0;
            while (start < line.size())
            {
                const size_t newline = line.find(L'\n', start);
                const size_t end = std::min(std::min(start + 44, line.size()), newline);
                text.Draw(198, y, line.substr(start, end - start), ink, .78f);
                start = end + (end == newline ? 1 : 0);
                y += 30;
            }
        }
        text.Draw(198, 598, L"[Q] 이전   [E] 다음   [J / Esc] 닫기", gold, .85f);
    }

    void StatusBar(float x,
                   float y,
                   float width,
                   float height,
                   float current,
                   float maximum,
                   const std::wstring& label,
                   Color fill)
    {
        Profiler::Scope scope("ui.vitals_submit");
        const float ratio = maximum > 0 ? std::clamp(current / maximum, 0.f, 1.f) : 0.f;
        // Convex metalwork and liquid bands share the existing untextured triangle batch.
        // Clip the liquid to the changing value without scaling its bevel or highlight.
        auto polygon = [&](std::initializer_list<Point> points,
                           Color top,
                           Color bottom,
                           float topY,
                           float bottomY,
                           float clipX)
        {
            std::array<Point, 10> clipped;
            size_t count = 0;
            auto previous = *(points.end() - 1);
            for (auto point : points)
            {
                if ((previous.x <= clipX) != (point.x <= clipX))
                {
                    const float t = (clipX - previous.x) / (point.x - previous.x);
                    clipped[count++] = {clipX, previous.y + (point.y - previous.y) * t};
                }
                if (point.x <= clipX)
                {
                    clipped[count++] = point;
                }
                previous = point;
            }
            if (count < 3)
            {
                return;
            }
            RenderQueue::EnableTexture(false);
            RenderQueue::Begin(GL_TRIANGLE_FAN);
            for (size_t i = 0; i < count; ++i)
            {
                const auto point = clipped[i];
                const float t = std::clamp((point.y - topY) / (bottomY - topY), 0.f, 1.f);
                RenderQueue::Color(top.r + (bottom.r - top.r) * t,
                                   top.g + (bottom.g - top.g) * t,
                                   top.b + (bottom.b - top.b) * t,
                                   top.a + (bottom.a - top.a) * t);
                RenderQueue::Vertex(point.x, point.y);
            }
            RenderQueue::End();
        };
        const float middle = y + height * .5f;
        const float right = x + width + 24;
        auto frame = [&](float inset, Color top, Color bottom)
        {
            const float left = x + inset, edge = x + width - inset;
            const float upper = y + inset, lower = y + height - inset;
            polygon({{left, middle},
                     {left + 10, upper},
                     {edge - 10, upper},
                     {edge, middle},
                     {edge - 10, lower},
                     {left + 10, lower}},
                    top,
                    bottom,
                    upper,
                    lower,
                    right);
        };
        frame(-5, C(.015f, .012f, .01f, .85f), C(0, 0, 0, .65f));
        frame(-3, C(.78f, .68f, .46f), C(.24f, .18f, .11f));
        frame(-1, C(.26f, .22f, .17f), C(.53f, .42f, .25f));
        frame(1, C(.065f, .045f, .04f), C(.025f, .025f, .03f));
        const float left = x + 3, edge = x + width - 3;
        const float upper = y + 3, lower = y + height - 3;
        const float cutoff = left + (edge - left) * ratio;
        auto tint = [&](float strength)
        {
            return C(std::min(1.f, fill.r * strength),
                     std::min(1.f, fill.g * strength),
                     std::min(1.f, fill.b * strength));
        };
        if (ratio > 0)
        {
            polygon({{left, middle}, {left + 7, upper}, {edge - 7, upper}, {edge, middle}},
                    tint(.65f),
                    tint(1.35f),
                    upper,
                    middle,
                    cutoff);
            polygon({{left, middle}, {edge, middle}, {edge - 7, lower}, {left + 7, lower}},
                    tint(1.05f),
                    tint(.34f),
                    middle,
                    lower,
                    cutoff);
            const float gleamWidth = std::max(0.f, std::min(cutoff, edge - 8) - (left + 8));
            if (gleamWidth > 0)
            {
                Box(left + 8, upper + 1, gleamWidth, 1, C(1, .91f, .73f, .4f));
            }
        }
        for (float side : {-1.f, 1.f})
        {
            const float end = side < 0 ? x : x + width;
            polygon({{end + side * 15, middle},
                     {end, middle - 7},
                     {end - side * 5, middle},
                     {end, middle + 7}},
                    C(.85f, .76f, .54f),
                    C(.22f, .18f, .13f),
                    middle - 7,
                    middle + 7,
                    right);
            polygon({{end + side * 10, middle},
                     {end, middle - 3},
                     {end - side * 2, middle},
                     {end, middle + 3}},
                    C(.28f, .31f, .30f),
                    C(.055f, .07f, .075f),
                    middle - 3,
                    middle + 3,
                    right);
            RenderQueue::EnableTexture(false);
            RenderQueue::Color(.70f, .57f, .34f, 1);
            RenderQueue::Begin(GL_LINE_STRIP);
            RenderQueue::Vertex(end - side * 27, y - 3);
            RenderQueue::Vertex(end - side * 21, y - 7);
            RenderQueue::Vertex(end - side * 13, y - 4);
            RenderQueue::Vertex(end + side * 7, middle);
            RenderQueue::End();
        }
        const auto values = label + L" " + std::to_wstring(static_cast<int>(current)) + L" / " +
                            std::to_wstring(static_cast<int>(maximum));
        text.DrawCentered(x + width * .5f, y + height * .5f, values, C(1, 1, 1), .64f);
    }

    void ArcanaHud()
    {
        Profiler::Scope scope("arcana.hud");
        const Color ink = C(.85f, .87f, .82f), gold = C(.88f, .74f, .46f);
        const auto& player = world.Player();
        const auto& state = player.state;
        StatusBar(32, 28, 292, 24, state.health, player.maxHealth, L"HP", C(.77f, .13f, .10f));
        if (world.arcana->BleedingNow(player.GetId()))
        {
            text.Draw(354, 28, L"출혈", C(1, .25f, .25f), .64f);
        }
        StatusBar(32, 66, 292, 24, state.manaCurrent, state.manaMax, L"MP", C(.08f, .45f, .85f));
        const auto pebbles = world.arcana->State().mage.pebbles;
        text.Draw(354,
                  66,
                  L"조약돌 " + std::to_wstring(pebbles) + L" / 5",
                  pebbles ? ink : C(1, .55f, .3f),
                  .65f);
        const int nearbyStone =
            pebbles < Arcana::PebbleCapacity && !Paused() ? world.arcana->NearbyStone() : -1;
        if (nearbyStone >= 0 && pebbles < Arcana::PebbleCapacity && !Paused())
        {
            const SceneView view{renderer, camera, time};
            const auto point = view.Screen(world.arcana->StoneSupplies()[nearbyStone].position);
            text.Draw(point.x - 65, point.y - 34, L"[E] 조약돌 5발 보충", gold, .62f);
        }
        DrawMinimap();
        DrawNotifications();
        if (!Paused())
        {
            return;
        }
        Box(0, 0, 1280, 800, C(0, 0, 0, .4f));
        Box(170, 145, 940, 510, C(.02f, .03f, .04f, .99f));
        if (world.gameOver)
        {
            text.Draw(198, 170, L"죽음", gold, 1.1f);
            text.Draw(198, 255, L"저장한 세계로 돌아가거나 새로 시작하세요.", ink, .85f);
            text.Draw(198, 598, L"[L] 불러오기   [R] 새 게임", gold, .95f);
        }
        else if (questOpen)
        {
            ArcanaQuest();
        }
        else if (openingPage == OpeningPage::Story)
        {
            ArcanaStory();
        }
        else
        {
            ArcanaControls();
        }
    }

    void Update(float dt)
    {
        time += dt;
        if (Paused())
        {
            return;
        }
        auto& player = world.Player();
        float x = (keys['d'] ? 1.f : 0.f) - (keys['a'] ? 1.f : 0.f);
        float y = (keys['s'] ? 1.f : 0.f) - (keys['w'] ? 1.f : 0.f);
        float length = std::hypot(x, y);
        if (length > 0)
        {
            x /= length;
            y /= length;
            Point p = player.Position();
            Point delta = WorldGeometry::UnprojectDelta({x * 170 * dt, y * 170 * dt});
            Point to{p.x + delta.x, p.y + delta.y};
            float step = std::hypot(delta.x, delta.y);
            if (!world.Move(player, to, step))
            {
                world.Move(player, {to.x, p.y}, step);
                world.Move(player, {player.Position().x, to.y}, step);
            }
        }
        if (keys[' '])
        {
            world.PlayerAttack();
        }
        world.scene.Update(dt);
        Point target = WorldGeometry::Project(player.Position());
        camera.x += (target.x - camera.x) * std::min(1.f, dt * 8);
        camera.y += (target.y - camera.y) * std::min(1.f, dt * 8);
    }
};

LenaGame::LenaGame(bool arcanaMode) : m(new Impl(arcanaMode))
{
}

LenaGame::~LenaGame() = default;

void LenaGame::Resize(int width, int height)
{
    m->renderer.Resize(width, height);
}

void LenaGame::Update(float dt)
{
    m->Update(dt);
}

void LenaGame::Render()
{
    m->world.scene.Render({m->renderer, m->camera, m->time});
}

void LenaGame::ClearKeys()
{
    std::fill(std::begin(m->keys), std::end(m->keys), false);
}

void LenaGame::RightClick(float x, float y)
{
    if (!m->world.arcana || m->Paused() || (x >= 12 && x <= 344 && y >= 16 && y <= 104) ||
        (x >= 990 && y <= 238))
    {
        return;
    }
    Profiler::Scope scope("combat.target_pick");
    const SceneView view{m->renderer, m->camera, m->time};
    Actor::Id selected = 0;
    float frontDepth = -1e9f;
    for (auto id : m->world.people)
    {
        const auto* p = m->world.Find(id);
        if (!p || p->role == Lena::Role::Player || p->state.dead || p->indoors ||
            p->state.surrendered || p->state.detained || !p->IsActive() || !p->IsVisible() ||
            !view.InView(*p) || !m->world.Visible(m->world.Player().Position(), p->Position()))
        {
            continue;
        }
        const float depth = WorldGeometry::Project(p->Position()).y - p->Height() + p->depthBias;
        if ((depth > frontDepth || (depth == frontDepth && id > selected)) &&
            m->resources.HitTest(m->PersonSprite(*p), view.Screen(*p), {x, y}))
        {
            selected = id;
            frontDepth = depth;
        }
    }
    m->world.arcana->SelectTarget(selected);
}

bool LenaGame::WantsQuit() const
{
    return m->quit;
}

WorldMonitor::Snapshot LenaGame::CaptureMonitor() const
{
    m->monitorReady = false;
    m->monitorCursor = 0;
    return std::move(m->monitorSnapshot);
}

bool LenaGame::MonitorReady() const
{
    return m->monitorReady;
}

void LenaGame::PrepareMonitor()
{
    m->PrepareMonitor();
}

void LenaGame::KeyDown(unsigned char key)
{
    key = static_cast<unsigned char>(std::tolower(key));
    if (key == 27)
    {
        if (m->world.arcana && !m->world.gameOver &&
            (m->questOpen || (m->help && m->openingPage == Impl::OpeningPage::Complete)))
        {
            m->questOpen = false;
            m->help = false;
            ClearKeys();
            return;
        }
        m->quit = true;
        return;
    }
    if (key == 'j' && m->world.arcana)
    {
        if (!m->world.gameOver && m->openingPage == Impl::OpeningPage::Complete)
        {
            m->questOpen = !m->questOpen;
            m->help = false;
            ClearKeys();
        }
        return;
    }
    if (m->questOpen && m->world.arcana && (key == 'q' || key == 'e'))
    {
        const size_t pages = m->world.arcana->QuestPageCount();
        m->questPage = (m->questPage + (key == 'e' ? 1 : pages - 1)) % pages;
        ClearKeys();
        return;
    }
    if (key == 'h' || (key == 13 && m->world.arcana && m->help))
    {
        if (m->world.arcana && m->world.gameOver)
        {
            return;
        }
        if (m->world.arcana && m->openingPage == Impl::OpeningPage::Controls)
        {
            m->openingPage = Impl::OpeningPage::Story;
        }
        else if (m->world.arcana && m->openingPage == Impl::OpeningPage::Story)
        {
            m->openingPage = Impl::OpeningPage::Complete;
            m->help = false;
        }
        else
        {
            m->help = !m->help;
            m->questOpen = false;
        }
        ClearKeys();
        return;
    }
    if (key == 'r')
    {
        try
        {
            m.reset(new Impl(m->world.arcana != nullptr));
        }
        catch (const std::exception&)
        {
            m->world.Log(L"새 게임 생성 실패: 콘텐츠 파일을 확인하세요. 현재 세계는 유지됩니다.");
        }
        return;
    }
    if (key == 'l')
    {
        const bool ok = m->world.Load(m->savePath);
        if (!ok)
        {
            m->world.Log(L"불러오기 실패: 파일 없음 또는 규격 오류. 현재 세계는 보존됩니다.");
        }
        else
        {
            m->camera = WorldGeometry::Project(m->world.Player().Position());
            m->monitorSnapshot = {};
            m->monitorCursor = 0;
            m->monitorReady = false;
            if (m->world.arcana)
            {
                m->openingPage = Impl::OpeningPage::Complete;
                m->help = false;
                m->questOpen = false;
                m->questPage = 0;
            }
        }
        ClearKeys();
        return;
    }
    if (key == 'k')
    {
        m->world.Log(m->world.Save(m->savePath) ? L"세계 전체 저장 완료."
                                                : L"저장 실패: 파일 경로와 권한을 확인하세요.");
        return;
    }
    if (m->Paused())
    {
        return;
    }
    m->keys[key] = true;
    if (key == 'e')
    {
        m->world.Interact();
    }
    if (key == 'f' && m->world.arcana)
    {
        m->world.arcana->Cast();
    }
    if ((key == 'q' && !m->world.arcana) || (key == 'v' && m->world.arcana))
    {
        auto& state = m->world.Player().state;
        if (state.food >= 1)
        {
            state.food -= 1;
            state.hunger = std::max(0.f, state.hunger - 45);
            m->world.town.consumption += 1;
            m->world.Log(L"보유 식량 1배급을 먹었습니다.", Lena::MessageKind::Routine);
        }
        else
        {
            m->world.Log(L"보유 식량이 부족합니다. 마을 주민 또는 유품의 실제 식량이 필요합니다.");
        }
    }
    if (key == '1' || key == '2')
    {
        m->world.Choose(key - '0');
    }
}

void LenaGame::KeyUp(unsigned char key)
{
    m->keys[static_cast<unsigned char>(std::tolower(key))] = false;
}
