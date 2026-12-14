#pragma once

#include <memory>
#include <vector>

class LevelOneMap;

struct RenderPoint
{
    float x, y;
};

struct RenderColor
{
    float r, g, b, a;
};

class Renderer
{
  public:
    Renderer(int windowSizeX, int windowSizeY, bool proceduralAssets = true);
    ~Renderer();
    bool IsInitialized() const;
    bool HasPostProcessing() const;
    void Resize(int width, int height);
    void BeginScene(RenderPoint projectedCamera, float time);
    void DrawTerrain(RenderPoint origin = {0, 0}, float elevation = 0);
    void PrepareVillageAtlas();
    void PrepareHuntingMap(const LevelOneMap& map);
    void DrawMinimap(float x, float y, float width, float height);
    void DrawHuntingTerrain(const LevelOneMap& map,
                            RenderPoint origin = {0, 0},
                            float elevation = 0);
    void DrawWaterPolygon(const std::vector<RenderPoint>& worldPoints);
    void DrawCachedModel(RenderPoint foot, int model, int frame, float facing, float opacity = 1.f);
    void DrawShadow(RenderPoint foot, float width, float height);
    void DrawHouse(RenderPoint foot, int variant, float opacity);
    void DrawTree(RenderPoint foot, int variant, float opacity);
    void DrawCharacter(RenderPoint foot, int variant, int direction, int frame, bool player);
    void DrawAnimal(RenderPoint foot, int species, float phase, float facing);
    void DrawFire(RenderPoint base, float scale, bool mystical = false);
    void DrawFireball(RenderPoint center, RenderPoint screenDirection);
    // Present grades only the world. Draw crisp HUD/text after this call.
    void Present();
    void DrawSolidRect(float x, float y, float z, float size, float r, float g, float b, float a);

  private:
    void DrawVillageSprite(RenderPoint foot, int slot, float opacity, float sway = 0);
    void DrawHouseSmoke(RenderPoint foot, float opacity);
    struct Impl;
    std::unique_ptr<Impl> m;
};
