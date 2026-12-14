#include "stdafx.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "ArcanaWorld.h"
#include "Profiler.h"
#include "RenderQueue.h"
#include "WorldGeometry.h"
#include <algorithm>
#include <cmath>

namespace
{
    class MageProjectile final : public Actor
    {
      public:
        RenderPoint direction;
        bool fireball;
        float remaining;
        Actor::Id forcedTarget = 0;
        unsigned forcedGeneration = 0;

        MageProjectile(RenderPoint direction, bool fireball)
            : Actor(fireball ? "ArcanaFireball" : "ArcanaWindPebble"), direction(direction),
              fireball(fireball), remaining(fireball ? 1.25f : .75f)
        {
            SetLocalHeight(26);
        }

        void Draw(const SceneView& view) const override
        {
            const auto center = view.Screen(*this);
            auto forward = WorldGeometry::Project(direction);
            const float length = std::max(.001f, std::hypot(forward.x, forward.y));
            forward.x /= length;
            forward.y /= length;
            if (fireball)
            {
                view.renderer.DrawFireball(center, forward);
                return;
            }
            // Small stone facets, with thin air ribbons rather than a glowing magic orb.
            const RenderPoint normal{-forward.y, forward.x};
            RenderQueue::EnableTexture(false);
            for (float side : {-1.f, 1.f})
            {
                RenderQueue::Color(.78f, .86f, .81f, .38f);
                RenderQueue::Begin(GL_LINE_STRIP);
                for (int i = 0; i < 5; ++i)
                {
                    const float distance = 7.f + i * 5;
                    const float curve = side * (2.5f + std::sin(view.time * 24 + i) * 1.4f);
                    RenderQueue::Vertex(center.x - forward.x * distance + normal.x * curve,
                                        center.y - forward.y * distance + normal.y * curve);
                }
                RenderQueue::End();
            }
            RenderQueue::Color(.38f, .37f, .32f, 1);
            RenderQueue::Begin(GL_TRIANGLE_FAN);
            RenderQueue::Vertex(center.x - 5, center.y);
            RenderQueue::Vertex(center.x - 2, center.y - 4);
            RenderQueue::Vertex(center.x + 3, center.y - 3);
            RenderQueue::Vertex(center.x + 5, center.y + 1);
            RenderQueue::Vertex(center.x + 1, center.y + 4);
            RenderQueue::Vertex(center.x - 4, center.y + 3);
            RenderQueue::End();
            RenderQueue::Color(.74f, .71f, .62f, 1);
            RenderQueue::Begin(GL_TRIANGLES);
            RenderQueue::Vertex(center.x - 3, center.y - 1);
            RenderQueue::Vertex(center.x - 1, center.y - 3);
            RenderQueue::Vertex(center.x + 3, center.y - 2);
            RenderQueue::End();
        }
    };
} // namespace

namespace Arcana
{
    void Module::UpdateMana(float dt)
    {
        Profiler::Scope scope("combat.mana_recovery");
        auto& mage = progress.mage;
        auto& player = world.Player();
        auto& state = player.state;
        bool inCombat = false;
        for (auto id : world.people)
        {
            const auto* enemy = world.Find(id);
            if (enemy && Attackable(*enemy) && AttackingPlayer(*enemy) &&
                Lena::Distance(player.Position(), enemy->Position()) <= 14.f)
            {
                inCombat = true;
                break;
            }
        }
        if (inCombat)
        {
            mage.manaIdle = 0;
        }
        const bool blocked = state.dead || inCombat;
        Profiler::Gauge("combat.mana_recovery_blocked", blocked ? 1 : 0);
        Profiler::Gauge("combat.pebbles_remaining", mage.pebbles);
        if (!blocked)
        {
            const float waiting = std::max(0.f, ManaRecoveryDelay - mage.manaIdle);
            mage.manaIdle = std::min(ManaRecoveryDelay, mage.manaIdle + dt);
            const float recovering = std::max(0.f, dt - waiting);
            if (recovering > 0 && state.manaMax > 0 && state.manaCurrent < state.manaMax)
            {
                // Integrate dM/dt = base + (maxRate - base) * M / capacity exactly.
                // This keeps acceleration consistent across different update intervals.
                const float acceleration = (ManaRecoveryMaxRate - ManaRecoveryRate) / state.manaMax;
                const float rate = ManaRecoveryRate + acceleration * state.manaCurrent;
                const float untilFull =
                    std::log1p((state.manaMax - state.manaCurrent) * acceleration / rate) /
                    acceleration;
                if (recovering >= untilFull)
                {
                    state.manaCurrent = state.manaMax;
                }
                else
                {
                    const float gain = rate * std::expm1(acceleration * recovering) / acceleration;
                    state.manaCurrent = std::min(state.manaMax, state.manaCurrent + gain);
                }
            }
        }
        const float rate = !blocked && mage.manaIdle >= ManaRecoveryDelay && state.manaMax > 0 &&
                                   state.manaCurrent < state.manaMax
                               ? ManaRecoveryRate + (ManaRecoveryMaxRate - ManaRecoveryRate) *
                                                        state.manaCurrent / state.manaMax
                               : 0.f;
        Profiler::Gauge("combat.mana_recovery_rate_per_second", rate);
        Profiler::Gauge("combat.mana_recovery_wait_seconds", ManaRecoveryDelay - mage.manaIdle);
    }

    bool Module::LaunchProjectile(bool fireball, bool experiment)
    {
        auto& player = world.Player();
        if (player.state.dead || player.state.cooldown > 0)
        {
            return false;
        }
        if (!fireball && progress.mage.pebbles == 0)
        {
            world.Log(L"조약돌이 없다. 바위나 조약돌 옆에서 [E]로 5발을 주워 채우자.",
                      Lena::MessageKind::Routine);
            return false;
        }
        const float cost = fireball ? FireballManaCost : PebbleManaCost;
        if (player.state.manaCurrent < cost)
        {
            world.Log(L"마나가 부족하다. 비전투·마나 미사용 5초 뒤 차오를수록 빠르게 회복된다.",
                      Lena::MessageKind::Routine);
            return false;
        }
        auto direction = moveDirection;
        auto* target = experiment ? nullptr : AttackTarget(fireball ? 10.f : 8.f);
        if (!experiment && !target && SelectedTarget())
        {
            return false;
        }
        if (target)
        {
            direction = {target->Position().x - player.Position().x,
                         target->Position().y - player.Position().y};
        }
        const float length = std::hypot(direction.x, direction.y);
        direction = length > .000001f ? RenderPoint{direction.x / length, direction.y / length}
                                      : RenderPoint{.7071068f, .7071068f};
        auto& projectile =
            world.scene.Spawn<MageProjectile>(world.scene.Root(), direction, fireball);
        if (target && target->GetId() == SelectedTarget())
        {
            projectile.forcedTarget = target->GetId();
            projectile.forcedGeneration = target->state.generation;
        }
        projectile.SetPosition(player.Position());
        projectiles.push_back(projectile.GetId());
        player.state.manaCurrent -= cost;
        progress.mage.manaIdle = 0;
        if (!fireball)
        {
            --progress.mage.pebbles;
        }
        player.state.cooldown = fireball ? .8f : .45f;
        player.state.facing = WorldGeometry::Project(direction).x >= 0 ? 1.f : -1.f;
        player.visualDirection = direction;
        attackSeconds = .22f;
        Profiler::Count(fireball ? "combat.fireballs_launched" : "combat.pebbles_launched");
        Profiler::Count("combat.mana_spent", static_cast<std::uint64_t>(cost));
        return true;
    }

    void Module::Attack()
    {
        Profiler::Scope scope("combat.pebble_launch");
        LaunchProjectile(false);
    }

    void Module::Cast()
    {
        Profiler::Scope scope("combat.fireball_launch");
        const bool experiment = progress.step == 5 && Near(forge);
        if (!progress.combustion && !experiment)
        {
            world.Log(
                L"아직 화염 마법을 배우지 않았다. 브란의 풀무에서 연소의 원리를 먼저 익히자.");
            return;
        }
        if (LaunchProjectile(true, experiment) && experiment)
        {
            progress.combustion = true;
            ++progress.step;
            world.Log(
                L"연소와 공기의 원리를 익혔다. 이제 [F]로 파이어볼을 발사할 수 있다 (마나 10).",
                Lena::MessageKind::Quest);
        }
    }

    void Module::UpdateProjectiles(float dt)
    {
        Profiler::Scope scope("combat.projectile_update");
        for (auto id : projectiles)
        {
            auto* shot = dynamic_cast<MageProjectile*>(world.scene.Find(id));
            if (!shot)
            {
                continue;
            }
            const float travel = std::min(dt, shot->remaining) * (shot->fireball ? 11.f : 16.f);
            const int steps = std::max(1, static_cast<int>(std::ceil(travel / .1f)));
            bool remove = false;
            for (int step = 0; step < steps && !remove; ++step)
            {
                const auto from = shot->Position();
                const RenderPoint to{from.x + shot->direction.x * travel / steps,
                                     from.y + shot->direction.y * travel / steps};
                if (!world.Visible(from, to))
                {
                    remove = true;
                    break;
                }
                shot->SetPosition(to);
                Lena::Person* hit = nullptr;
                float nearest = shot->fireball ? .65f : .45f;
                for (auto personId : world.people)
                {
                    auto* p = world.Find(personId);
                    const bool permitted = p && p->GetId() == shot->forcedTarget &&
                                           p->state.generation == shot->forcedGeneration &&
                                           Attackable(*p);
                    if (!p || (!Enemy(*p) && !permitted))
                    {
                        continue;
                    }
                    const float distance = Lena::Distance(to, p->Position());
                    if (distance < nearest && world.Visible(to, p->Position()))
                    {
                        hit = p;
                        nearest = distance;
                    }
                }
                if (hit)
                {
                    world.Damage(
                        world.Player(), *hit, shot->fireball ? FireballDamage : BasicAttackDamage);
                    Profiler::Count(shot->fireball ? "combat.fireball_hits" : "combat.pebble_hits");
                    remove = true;
                }
            }
            shot->remaining -= dt;
            if (remove || shot->remaining <= 0)
            {
                world.scene.Destroy(*shot);
            }
        }
        projectiles.erase(std::remove_if(projectiles.begin(),
                                         projectiles.end(),
                                         [&](Actor::Id id)
                                         {
                                             return world.scene.Find(id) == nullptr;
                                         }),
                          projectiles.end());
        Profiler::Gauge("combat.projectiles_active", static_cast<double>(projectiles.size()));
    }

    void Module::ClearProjectiles()
    {
        for (auto id : projectiles)
        {
            if (auto* actor = world.scene.Find(id))
            {
                world.scene.Destroy(*actor);
            }
        }
        projectiles.clear();
        selectedTarget = 0;
        selectedGeneration = 0;
        attackSeconds = 0;
        moveDirection = {.7071068f, .7071068f};
    }

    const std::vector<StoneSupply>& Module::StoneSupplies() const
    {
        return stoneSupplies;
    }

    void Module::RegisterStone(RenderPoint position,
                               bool boulder,
                               bool existingVisual,
                               int minimumStep)
    {
        if (!world.InBounds(position) || world.Water(position))
        {
            return;
        }
        for (const auto& site : stoneSupplies)
        {
            if (Lena::Distance(site.position, position) < 2.5f)
            {
                return;
            }
        }
        stoneSupplies.push_back({position, boulder, existingVisual, minimumStep});
    }

    void Module::PrepareStones()
    {
        Profiler::Scope scope("combat.stone_supply_build");
        stoneSupplies.clear();
        RegisterStone(world.Safe({world.canal.x + 5, world.canal.y}), false, false);
        for (int village = 0; village < 5; ++village)
        {
            const auto center = Market(village);
            RegisterStone(world.Safe({center.x - 4, center.y - 4}), true, false);
        }
        auto flat = [&](RenderPoint point)
        {
            for (int y = -1; y <= 1; ++y)
            {
                for (int x = -1; x <= 1; ++x)
                {
                    if (!world.Walkable({point.x + x, point.y + y}))
                    {
                        return false;
                    }
                }
            }
            return true;
        };
        for (const auto& road : Roads())
        {
            const float length = Lena::Distance(road.start, road.end);
            const int count = static_cast<int>(length / 8);
            for (int i = 1; i <= count; ++i)
            {
                const float t = static_cast<float>(i) / (count + 1);
                const RenderPoint point{road.start.x + (road.end.x - road.start.x) * t + 1.5f,
                                        road.start.y + (road.end.y - road.start.y) * t};
                if (flat(point))
                {
                    RegisterStone(point, i % 3 == 0, false);
                }
            }
        }
        for (int y = -9; y <= 9; ++y)
        {
            for (int x = -9; x <= 9; ++x)
            {
                if ((x + y) % 2 != 0)
                {
                    continue;
                }
                const RenderPoint point{x * 18.f + std::sin(x * 3.f + y * 7.f) * 3,
                                        y * 18.f + std::cos(x * 7.f - y * 2.f) * 3};
                if (flat(point))
                {
                    RegisterStone(point, (x - y) % 3 == 0, false);
                }
            }
        }
        Profiler::Gauge("combat.stone_supply_count", static_cast<double>(stoneSupplies.size()));
    }

    int Module::NearbyStone() const
    {
        int result = -1;
        float nearest = 2.3f;
        for (size_t i = 0; i < stoneSupplies.size(); ++i)
        {
            if (progress.step < stoneSupplies[i].minimumStep)
            {
                continue;
            }
            const float distance =
                Lena::Distance(world.Player().Position(), stoneSupplies[i].position);
            if (distance < nearest &&
                world.Visible(world.Player().Position(), world.Safe(stoneSupplies[i].position)))
            {
                nearest = distance;
                result = static_cast<int>(i);
            }
        }
        return result;
    }

    bool Module::ReloadPebbles()
    {
        if (world.Player().state.dead || progress.mage.pebbles >= PebbleCapacity ||
            NearbyStone() < 0)
        {
            return false;
        }
        progress.mage.pebbles = PebbleCapacity;
        world.Log(L"조약돌을 주워 5발을 채웠다.", Lena::MessageKind::Routine);
        Profiler::Count("combat.pebble_reloads");
        return true;
    }
} // namespace Arcana
