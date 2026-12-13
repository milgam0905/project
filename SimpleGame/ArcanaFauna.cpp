#include "stdafx.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "ArcanaWorld.h"
#include "Profiler.h"
#include <algorithm>
#include <cmath>
#include <istream>
#include <ostream>
#include <stdexcept>

namespace Arcana
{
    float Module::MovementSpeed(const Lena::Person& p) const
    {
        if (p.species == Lena::Species::Wolf)
        {
            return 3.2f;
        }
        if (p.species == Lena::Species::Boar)
        {
            return 1.25f;
        }
        if (p.species == Lena::Species::Deer)
        {
            return 3.8f;
        }
        if (p.species == Lena::Species::Goat)
        {
            return 3.4f;
        }
        return p.state.action == Lena::Action::Hunt ? 4.4f : 2.4f;
    }

    float Module::AttackDamage(const Lena::Person& p) const
    {
        if (p.species == Lena::Species::Boar)
        {
            return 26;
        }
        if (p.species == Lena::Species::Wolf)
        {
            return 8;
        }
        return p.role == Lena::Role::Guard ? 18.f : 10.f;
    }

    float Module::AttackCooldown(const Lena::Person& p) const
    {
        return p.species == Lena::Species::Boar   ? 1.6f
               : p.species == Lena::Species::Wolf ? 1.f
                                                  : 1.2f;
    }

    void Module::PreparePacks()
    {
        size_t count = 0;
        for (auto& pack : wolfPacks)
        {
            pack.clear();
        }
        for (auto point : monsterSpawns)
        {
            bool spaced = VillageClearance(point) >= 8 && Lena::Distance(point, world.canal) > 34;
            for (size_t i = 0; i < count; ++i)
            {
                spaced = spaced && Lena::Distance(packHomes[i], point) >= 18;
            }
            if (spaced)
            {
                packHomes[count++] = point;
                if (count == packHomes.size())
                {
                    break;
                }
            }
        }
        if (count != packHomes.size())
        {
            throw std::runtime_error("ARCANA has insufficient wolf pack habitats");
        }
    }

    RenderPoint Module::PackPosition(int pack, int member) const
    {
        const auto home = packHomes.at(pack);
        for (int i = 0; i < 12; ++i)
        {
            const float angle = member * 1.5707963f + i * .2f;
            const auto point =
                world.Safe({home.x + std::cos(angle) * 2.5f, home.y + std::sin(angle) * 2.5f});
            bool separated = true;
            if (wolfPacks[pack].size() < 4)
            {
                for (auto id : wolfPacks[pack])
                {
                    const auto* member = world.Find(id);
                    separated =
                        separated && (!member || Lena::Distance(point, member->Position()) >= 1.2f);
                }
            }
            if (separated && Lena::Distance(point, home) <= 3.25f && VillageClearance(point) >= 2 &&
                Lena::Distance(point, world.canal) > 26)
            {
                return point;
            }
        }
        return home;
    }

    bool Module::DecidePack(Lena::Person& p)
    {
        using namespace Lena;
        if (p.wolfPack < 0)
        {
            return false;
        }
        Profiler::Scope scope("fauna.pack_decide");
        auto* leader = static_cast<Person*>(nullptr);
        for (auto id : wolfPacks[p.wolfPack])
        {
            auto* member = world.Find(id);
            if (member && !member->state.dead && (!leader || id < leader->GetId()))
            {
                leader = member;
            }
        }
        if (!leader)
        {
            return false;
        }
        int nearby = 0;
        Person* enemy = nullptr;
        for (auto id : wolfPacks[p.wolfPack])
        {
            auto* member = world.Find(id);
            if (!member || member->state.dead)
            {
                continue;
            }
            nearby += Distance(member->Position(), leader->Position()) <= 7;
            auto* aggressor = world.Find(member->state.aggressor);
            if (member->state.threatSeconds > 0 && aggressor && !aggressor->state.dead &&
                !aggressor->indoors && aggressor->wolfPack != p.wolfPack &&
                Distance(leader->Position(), aggressor->Position()) < 14 &&
                world.Visible(leader->Position(), aggressor->Position()))
            {
                enemy = aggressor;
            }
        }
        auto travel = [&](RenderPoint point)
        {
            p.state.destination = world.Safe(point);
            world.SetAction(p, Action::Travel);
        };
        if (nearby < 3)
        {
            if (&p == leader)
            {
                auto point = p.home;
                const auto player = world.Player().Position();
                if (Distance(player, p.Position()) < 9)
                {
                    const float distance = std::max(.1f, Distance(player, p.Position()));
                    point = {p.Position().x + (p.Position().x - player.x) / distance * 6,
                             p.Position().y + (p.Position().y - player.y) / distance * 6};
                }
                travel(point);
            }
            else
            {
                travel(leader->Position());
            }
            Profiler::Count("fauna.pack_regroup_decisions");
            return true;
        }
        Person* food = nullptr;
        float nearest = 1e9f;
        const bool retaliating = enemy != nullptr;
        for (auto id : world.Nearby(leader->Position(), 7))
        {
            auto* other = world.Find(id);
            if (!other || other->indoors || !world.Visible(leader->Position(), other->Position()))
            {
                continue;
            }
            const float distance = Distance(leader->Position(), other->Position());
            if (other->state.dead)
            {
                if (other->state.corpseFood > 0 && p.state.hunger > 40)
                {
                    food = other;
                }
                continue;
            }
            if (!retaliating && distance < nearest &&
                (other->species == Species::Human && distance < 5 ||
                 Herbivore(other->species) && leader->state.hunger > 65))
            {
                enemy = other;
                nearest = distance;
            }
        }
        if (enemy)
        {
            if (Distance(p.Position(), leader->Position()) > 8)
            {
                travel(leader->Position());
            }
            else
            {
                world.SetAction(p, Action::Attack, enemy->GetId());
            }
            return true;
        }
        if (food)
        {
            world.SetAction(p, Action::Eat, food->GetId());
            return true;
        }
        if (p.state.thirst > 70)
        {
            world.SetAction(p, Action::Drink);
            return true;
        }
        if (p.state.fatigue > 65)
        {
            world.SetAction(p, Action::Sleep);
            return true;
        }
        if (&p == leader)
        {
            if (p.state.held > 4 || Distance(p.Position(), p.state.destination) < .5f ||
                p.state.action != Action::Travel)
            {
                const float angle =
                    static_cast<float>((world.tick / 60 + p.wolfPack * 31) % 360) * .017453f;
                auto point =
                    world.Safe({p.home.x + std::cos(angle) * 5, p.home.y + std::sin(angle) * 5});
                if (VillageClearance(point) < 2 || Distance(point, world.canal) <= 26)
                {
                    point = p.home;
                }
                travel(point);
                p.state.held = 0;
            }
        }
        else
        {
            const float angle = static_cast<float>(p.GetId() % 4) * 1.5707963f;
            travel({leader->Position().x + std::cos(angle) * 2,
                    leader->Position().y + std::sin(angle) * 2});
        }
        return true;
    }

    bool Module::BleedingNow(Actor::Id id) const
    {
        return progress.bleeding.count(id) != 0;
    }

    void Module::UpdateBleeding(float dt)
    {
        Profiler::Scope scope("combat.bleeding_update");
        for (auto it = progress.bleeding.begin(); it != progress.bleeding.end();)
        {
            auto* victim = world.Find(it->first);
            auto* source = world.Find(it->second.source);
            auto& effect = it->second;
            if (!victim || victim->state.dead ||
                victim->state.generation != effect.victimGeneration || !source)
            {
                it = progress.bleeding.erase(it);
                continue;
            }
            const float elapsed = std::min(dt, effect.remaining);
            effect.remaining -= elapsed;
            effect.tick += elapsed;
            while (effect.tick >= 1.f - .00001f && !victim->state.dead)
            {
                effect.tick = std::max(0.f, effect.tick - 1);
                world.Damage(*source, *victim, 2, false, true, effect.sourceGeneration);
                Profiler::Count("combat.bleeding_ticks");
            }
            if (victim->state.dead || effect.remaining <= .00001f)
            {
                it = progress.bleeding.erase(it);
            }
            else
            {
                ++it;
            }
        }
        Profiler::Gauge("combat.bleeding_active", static_cast<double>(progress.bleeding.size()));
    }

    void Module::RestoreFauna()
    {
        for (auto id : world.people)
        {
            auto* p = world.Find(id);
            if (p->wolfPack >= 0)
            {
                progress.events.assignments.erase(id);
                p->home = p->work = p->state.habitat =
                    PackPosition(p->wolfPack, static_cast<int>(id % 4));
                p->state.decision = 0;
            }
            if (Lena::Herbivore(p->species) &&
                (p->state.action == Lena::Action::Attack || p->state.action == Lena::Action::Hunt ||
                 p->state.action == Lena::Action::Kill))
            {
                world.SetAction(*p, Lena::Action::Idle);
                p->state.decision = 0;
            }
        }
        // A pre-species save can have reserved these old boar slots for a scripted battle.
        // Keep credited deaths, and move only live reservations to available boars.
        for (auto& enemy : progress.lostHouse.enemies)
        {
            const auto* previous = world.Find(enemy.id);
            if (enemy.defeated || !previous || previous->wolfPack < 0)
            {
                continue;
            }
            for (auto id : world.people)
            {
                const auto* candidate = world.Find(id);
                if (candidate && candidate->species == Lena::Species::Boar &&
                    !candidate->state.dead && !progress.events.assignments.count(id) &&
                    !LostHouseEnemy(*candidate))
                {
                    enemy.id = id;
                    enemy.generation = candidate->state.generation;
                    break;
                }
            }
        }
    }

    void Module::WriteFauna(std::ostream& out) const
    {
        out << "ARCANA_FAUNA_1 " << progress.bleeding.size() << '\n';
        for (const auto& pair : progress.bleeding)
        {
            const auto& b = pair.second;
            out << pair.first << ' ' << b.source << ' ' << b.sourceGeneration << ' '
                << b.victimGeneration << ' ' << b.remaining << ' ' << b.tick << '\n';
        }
    }

    bool Module::ReadFauna(std::istream& in, std::map<Actor::Id, Bleeding>& result) const
    {
        std::string tag;
        size_t count = 0;
        in >> tag >> count;
        if (!in || tag != "ARCANA_FAUNA_1" || count > world.people.size())
        {
            return false;
        }
        result.clear();
        for (size_t i = 0; i < count; ++i)
        {
            Actor::Id id = 0;
            Bleeding b;
            in >> id >> b.source >> b.sourceGeneration >> b.victimGeneration >> b.remaining >>
                b.tick;
            const auto* source = world.Find(b.source);
            if (!in || id == b.source || !world.Find(id) || !source || !source->beast ||
                source->species != Lena::Species::Wolf || b.sourceGeneration > 1000000 ||
                b.victimGeneration > 1000000 || !std::isfinite(b.remaining) || b.remaining <= 0 ||
                b.remaining > 6 || !std::isfinite(b.tick) || b.tick < 0 || b.tick >= 1.1f ||
                !result.emplace(id, b).second)
            {
                return false;
            }
        }
        return true;
    }
} // namespace Arcana
