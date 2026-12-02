#pragma once
#include "Renderer.h"
#include <cmath>
#include <array>

// Shared continuous shoreline for rendering, tree placement, animal AI and collision.
namespace WorldGeometry
{
    constexpr float HalfWidth = 56.f;
    constexpr float HalfHeight = 52.f; // 112 x 104: four times the previous village area.
    constexpr float Pi = 3.14159265f;

    inline RenderPoint Project(RenderPoint p)
    {
        return {(p.x - p.y) * 42.f, (p.x + p.y) * 21.f};
    }

    inline RenderPoint UnprojectDelta(RenderPoint screen)
    {
        return {screen.x / 84.f + screen.y / 42.f, -screen.x / 84.f + screen.y / 42.f};
    }

    // GLFW cursor coordinates use window units; rendering uses a centered framebuffer viewport.
    inline bool LogicalCursor(RenderPoint cursor,
                              int windowWidth,
                              int windowHeight,
                              int framebufferWidth,
                              int framebufferHeight,
                              RenderPoint& result)
    {
        if (windowWidth <= 0 || windowHeight <= 0 || framebufferWidth <= 0 ||
            framebufferHeight <= 0 || !std::isfinite(cursor.x) || !std::isfinite(cursor.y))
        {
            return false;
        }
        const float scaleX = framebufferWidth / 1280.f, scaleY = framebufferHeight / 800.f;
        const float scale = scaleX < scaleY ? scaleX : scaleY;
        const int width = static_cast<int>(1280 * scale), height = static_cast<int>(800 * scale);
        if (!width || !height)
        {
            return false;
        }
        const int left = (framebufferWidth - width) / 2;
        const int top = framebufferHeight - (framebufferHeight - height) / 2 - height;
        result = {(cursor.x * framebufferWidth / windowWidth - left) * 1280 / width,
                  (cursor.y * framebufferHeight / windowHeight - top) * 800 / height};
        return result.x >= 0 && result.x < 1280 && result.y >= 0 && result.y < 800;
    }

    // Sprite directions are screen-relative: down, down-right, right, ... down-left.
    inline int FacingDirection(RenderPoint worldDirection)
    {
        const auto screen = Project(worldDirection);
        const float angle = std::atan2(screen.x, screen.y);
        const int sector = static_cast<int>(std::lround(angle / (Pi / 4.f)));
        return (sector + 8) % 8;
    }

    inline float LakeRadius(float angle)
    {
        return 1.f + .075f * std::sin(angle * 3.f + .5f) + .045f * std::cos(angle * 5.f);
    }

    inline RenderPoint LakeEdge(float angle, float expansion = 0)
    {
        float r = LakeRadius(angle) + expansion;
        return {11.f + 4.4f * r * std::cos(angle), -6.f + 3.8f * r * std::sin(angle)};
    }

    inline bool Water(RenderPoint p, float margin = 0)
    {
        float x = (p.x - 11.f) / 4.4f, y = (p.y + 6.f) / 3.8f;
        return std::sqrt(x * x + y * y) < LakeRadius(std::atan2(y, x)) + margin;
    }

    inline RenderPoint Bezier(RenderPoint a, RenderPoint b, RenderPoint c, RenderPoint d, float t)
    {
        float u = 1.f - t;
        return {u * u * u * a.x + 3 * u * u * t * b.x + 3 * u * t * t * c.x + t * t * t * d.x,
                u * u * u * a.y + 3 * u * u * t * b.y + 3 * u * t * t * c.y + t * t * t * d.y};
    }

    struct Trail
    {
        RenderPoint a, b, c, d;
        float width;
    };

    inline const std::array<Trail, 10>& Trails()
    {
        static const std::array<Trail, 10> trails = {
            {{{0, 9}, {2, 4}, {-1, 1}, {0, -2}, .95f},
             {{0, 1}, {-4, -.4f}, {-4, -6.5f}, {-8, -5}, .65f},
             {{0, 1}, {5, 1}, {1, -7.8f}, {6, -7}, .70f},
             {{-8, -5}, {-14, -4}, {-11, -17}, {-20, -20}, .55f},
             {{0, 8}, {7, 14}, {14, 7}, {23, 18}, .8f},
             {{0, 1}, {6, 4}, {10, 3}, {12, 9}, .7f},
             {{-20, -20}, {-28, -22}, {-35, -35}, {-48, -42}, .8f},
             {{23, 18}, {30, 22}, {36, 30}, {48, 40}, 1.f},
             {{0, 8}, {-12, 14}, {-28, 12}, {-46, 35}, 1.f},
             {{12, 9}, {22, 5}, {32, -20}, {47, -38}, 1.f}}};
        return trails;
    }

    inline bool OnTrail(RenderPoint p)
    {
        for (const Trail& trail : Trails())
        {
            for (int i = 0; i <= 32; ++i)
            {
                RenderPoint q = Bezier(trail.a, trail.b, trail.c, trail.d, i / 32.f);
                float dx = p.x - q.x, dy = p.y - q.y, clearance = trail.width + .85f;
                if (dx * dx + dy * dy < clearance * clearance)
                {
                    return true;
                }
            }
        }
        return false;
    }
} // namespace WorldGeometry
