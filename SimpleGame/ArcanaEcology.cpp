#include "stdafx.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "ArcanaWorld.h"
#include "Profiler.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace Arcana
{
    namespace
    {
        float RoadDistance(RenderPoint p)
        {
            float result = std::numeric_limits<float>::max();
            for (const auto& road : Roads())
            {
                const auto start = road.start, end = road.end;
                const float dx = end.x - start.x, dy = end.y - start.y;
                const float t = std::clamp(
                    ((p.x - start.x) * dx + (p.y - start.y) * dy) / (dx * dx + dy * dy), 0.f, 1.f);
                result = std::min(result, Lena::Distance(p, {start.x + dx * t, start.y + dy * t}));
            }
            return result;
        }

        float UnitRandom(std::uint32_t& state)
        {
            // Fixed integer generator keeps seeded habitats stable across launches and saves.
            state = state * 1664525u + 1013904223u;
            return (static_cast<float>(state >> 8) + .5f) / 16777216.f;
        }

        struct Habitat
        {
            RenderPoint point;
            float villageDistance, roadDistance, monsterRank, wildlifeRank;
        };
    } // namespace

    float DistanceFromVillage(RenderPoint p)
    {
        float result = std::numeric_limits<float>::max();
        for (const auto& village : Villages())
        {
            result = std::min(result, Lena::Distance(p, village.center));
        }
        return result;
    }

    float VillageClearance(RenderPoint p)
    {
        float result = std::numeric_limits<float>::max();
        for (const auto& village : Villages())
        {
            result = std::min(result, Lena::Distance(p, village.center) - village.radius);
        }
        return result;
    }

    void Module::PrepareEcology()
    {
        Profiler::Scope scope("ecology.habitats_build");
        monsterSpawns.clear();
        wildlifeSpawns.clear();
        roadPatrols.clear();
        // Four travel roads: reserve four of the existing 100 monsters for each corridor.
        // Keep the castle ring, village interiors and the player's starting refuge quiet.
        for (size_t i = 0; i < roadHabitats.size(); ++i)
        {
            auto& sites = roadHabitats[i];
            sites.clear();
            const auto& road = Roads()[i];
            const float length = Lena::Distance(road.start, road.end);
            const int steps = static_cast<int>(std::ceil(length));
            for (int step = 1; step < steps; ++step)
            {
                const float t = static_cast<float>(step) / steps;
                const RenderPoint p{road.start.x + (road.end.x - road.start.x) * t,
                                    road.start.y + (road.end.y - road.start.y) * t};
                if (VillageClearance(p) >= 3 && Lena::Distance(p, world.canal) > 26 &&
                    world.Walkable(p))
                {
                    sites.push_back(p);
                }
            }
            if (sites.size() < 16)
            {
                throw std::runtime_error("ARCANA travel road has insufficient patrol habitats");
            }
        }
        std::vector<Habitat> candidates;
        std::uint32_t random = 0x41524341u;
        const float limit = world.extent - 8;
        for (float y = -limit; y <= limit; y += 4)
        {
            for (float x = -limit; x <= limit; x += 4)
            {
                RenderPoint p{x + (UnitRandom(random) - .5f) * 1.5f,
                              y + (UnitRandom(random) - .5f) * 1.5f};
                const float village = VillageClearance(p), road = RoadDistance(p);
                const float forest = std::clamp((village - 2) / 40, 0.f, 1.f);
                const float cover = std::clamp((road - 2) / 12, 0.f, 1.f);
                const float weight = .04f + .96f * forest * forest * (.25f + .75f * cover);
                const float monsterRank = -std::log(UnitRandom(random)) / weight;
                const float wildlifeRank = -std::log(UnitRandom(random)) / weight;
                if (village >= 2 && Lena::Distance(p, world.canal) > 8 && world.Walkable(p))
                {
                    candidates.push_back({p, village, road, monsterRank, wildlifeRank});
                }
            }
        }

        std::stable_sort(candidates.begin(),
                         candidates.end(),
                         [](const Habitat& a, const Habitat& b)
                         {
                             return a.monsterRank < b.monsterRank;
                         });
        for (const auto& site : candidates)
        {
            if (site.roadDistance >= 8 && Lena::Distance(site.point, world.canal) > 26)
            {
                monsterSpawns.push_back(site.point);
                if (monsterSpawns.size() == 256)
                {
                    break;
                }
            }
        }

        std::stable_sort(candidates.begin(),
                         candidates.end(),
                         [](const Habitat& a, const Habitat& b)
                         {
                             return a.wildlifeRank < b.wildlifeRank;
                         });
        auto occupied = [&](RenderPoint point)
        {
            return std::any_of(monsterSpawns.begin(),
                               monsterSpawns.end(),
                               [&](RenderPoint p)
                               {
                                   return Lena::Distance(p, point) < 2;
                               }) ||
                   std::any_of(wildlifeSpawns.begin(),
                               wildlifeSpawns.end(),
                               [&](RenderPoint p)
                               {
                                   return Lena::Distance(p, point) < 2;
                               });
        };
        // A few quiet encounters at village outskirts, most wildlife deeper in the forest.
        for (int village : {StartingVillage, 0})
        {
            for (const auto& site : candidates)
            {
                if (Location(site.point) < 0 && Location(site.point, 1e9f) == village &&
                    site.villageDistance < 10 && site.roadDistance > 4 && !occupied(site.point))
                {
                    wildlifeSpawns.push_back(site.point);
                    break;
                }
            }
        }
        for (const auto& site : candidates)
        {
            if (site.villageDistance < 15 || site.roadDistance < 4)
            {
                continue;
            }
            if (!occupied(site.point))
            {
                wildlifeSpawns.push_back(site.point);
                if (wildlifeSpawns.size() == 29)
                {
                    break;
                }
            }
        }
        if (monsterSpawns.size() < 100 || wildlifeSpawns.size() != 29)
        {
            throw std::runtime_error("ARCANA has insufficient connected forest habitats");
        }
        Profiler::Gauge("ecology.candidate_count", static_cast<double>(candidates.size()));
        Profiler::Gauge("arcana.monster_spawn_points", static_cast<double>(monsterSpawns.size()));
        Profiler::Gauge("ecology.wildlife_habitats", static_cast<double>(wildlifeSpawns.size()));
        Profiler::Gauge("ecology.road_patrol_capacity", 16);
    }

    RenderPoint Module::InitialMonsterSpawn(int index) const
    {
        if (index < 16)
        {
            const auto& sites = roadHabitats[index / 4];
            return sites[(index % 4 + 1) * sites.size() / 5];
        }
        return monsterSpawns[(index - 16) * monsterSpawns.size() / 84];
    }

    RenderPoint Module::WanderPoint(const Lena::Person& p, float phase) const
    {
        const auto at = p.Position();
        const float homeDistance = Lena::Distance(at, p.home);
        if (homeDistance > 8)
        {
            // Old saves can migrate naturally without long full-map path searches or teleports.
            const float bearing = std::atan2(p.home.y - at.y, p.home.x - at.x);
            for (float offset : {0.f, .65f, -.65f, 1.2f, -1.2f})
            {
                RenderPoint point{at.x + std::cos(bearing + offset) * 6,
                                  at.y + std::sin(bearing + offset) * 6};
                if (world.Walkable(point) && Lena::Distance(point, p.home) < homeDistance - .5f)
                {
                    Profiler::Count("ecology.migration_steps");
                    return point;
                }
            }
            return world.Safe({at.x + (p.home.x - at.x) / homeDistance * 6,
                               at.y + (p.home.y - at.y) / homeDistance * 6});
        }
        for (int i = 0; i < 8; ++i)
        {
            const float angle = phase + i * 2.399963f;
            RenderPoint point{p.home.x + std::cos(angle) * 4, p.home.y + std::sin(angle) * 4};
            if (world.Walkable(point) && VillageClearance(point) >= 1 &&
                (!p.beast || Lena::Distance(point, world.canal) > 26))
            {
                return point;
            }
        }
        return p.home;
    }

    void Module::RestoreHabitats()
    {
        Profiler::Scope scope("ecology.restore_habitats");
        for (auto id : world.people)
        {
            auto* p = world.Find(id);
            if (!p || p->species == Lena::Species::Human)
            {
                continue;
            }
            const auto previous = p->state.habitat;
            if (p->beast)
            {
                const auto patrol = roadPatrols.find(p->GetId());
                if (patrol != roadPatrols.end())
                {
                    const auto& sites = roadHabitats[patrol->second];
                    if (std::any_of(sites.begin(),
                                    sites.end(),
                                    [&](RenderPoint point)
                                    {
                                        return Lena::Distance(previous, point) < 4;
                                    }))
                    {
                        continue;
                    }
                    p->home = sites[p->GetId() % sites.size()];
                }
                else
                {
                    if (VillageClearance(previous) >= 2 && RoadDistance(previous) >= 8 &&
                        Lena::Distance(previous, world.canal) > 26)
                    {
                        continue;
                    }
                    p->home = monsterSpawns[(p->GetId() * 83 + p->state.generation * 17) %
                                            monsterSpawns.size()];
                }
            }
            p->work = p->state.habitat = p->home;
            if (Lena::Distance(previous, p->home) > .5f)
            {
                if (p->state.action == Lena::Action::Wander)
                {
                    p->state.destination = p->Position();
                    p->state.held = 5;
                }
                Profiler::Count("ecology.habitats_migrated");
            }
        }
    }
} // namespace Arcana
