#include "stdafx.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "ArcanaWorld.h"
#include "WorldGeometry.h"
#include "Profiler.h"
#include "RenderQueue.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace Arcana
{
    const std::array<Village, 5>& Villages()
    {
        // Screen-clock directions after the isometric projection: 2, 5, 8, 11 o'clock.
        static const std::array<Village, 5> villages = {
            {{"belheim", "belheim_region", L"벨하임 대도시", {0, 0}, 48, 29.f},
             {"arsen", "arsen_region", L"아르센", {-20, -90}, 24, 19.f},
             {"kardin", "kardin_region", L"카르딘", {85, 35}, 18, 16.f},
             {"elysia_outpost", "elysia_region", L"엘리시아", {15, 85}, 30, 22.f},
             {"north_refuge", "north_forest", L"북부 숲 마을", {-80, -40}, 12, 14.f}}};
        return villages;
    }

    const std::array<Road, 11>& Roads()
    {
        // A ring around the castle joins the four spokes without crossing its walls.
        static const std::array<Road, 11> roads = {
            {{{-6, -18}, Villages()[1].center},
             {{18, 6}, Villages()[2].center},
             {{6, 18}, Villages()[3].center},
             {{-18, -6}, Villages()[4].center},
             {{-18, -6}, {-6, -18}},
             {{-6, -18}, {18, 6}},
             {{18, 6}, {6, 18}},
             {{6, 18}, {-18, -6}},
             {{0, 5.8f}, {6, 18}},
             {StartingVillageEntrance, Villages()[StartingVillage].center},
             {BurnedHouse, StartingVillageEntrance}}};
        return roads;
    }

    RenderPoint Market(int village)
    {
        return village == 0 ? RenderPoint{10, 10} : Villages().at(village).center;
    }

    std::array<RenderPoint, 4> MapCorners()
    {
        return {{{-180, -60}, {-60, -180}, {180, 60}, {60, 180}}};
    }

    bool InsideMap(RenderPoint p, float margin)
    {
        const auto screen = WorldGeometry::Project(p);
        const float limit = MapHalfPixels - margin * 42.f;
        return std::abs(screen.x) <= limit && std::abs(screen.y) <= limit;
    }

    bool CastleFootprint(RenderPoint p, float margin)
    {
        return std::abs(p.x) < 5.f + margin && std::abs(p.y) < 5.f + margin;
    }

    int HouseOffset(int village)
    {
        int offset = 0;
        for (int i = 0; i < village; ++i)
        {
            offset += Villages().at(i).population;
        }
        return offset;
    }

    int TotalResidents()
    {
        return HouseOffset(static_cast<int>(Villages().size()));
    }

    Lena::Town& Module::Town(int village)
    {
        return village <= 0 ? world.town : progress.towns.at(village);
    }

    const Lena::Town& Module::Town(int village) const
    {
        return village <= 0 ? world.town : progress.towns.at(village);
    }

    int Module::Location(RenderPoint point, float radius) const
    {
        int result = -1;
        for (int i = 0; i < 5; ++i)
        {
            float distance = Lena::Distance(point, Villages()[i].center);
            if (distance < (radius < 0 ? Villages()[i].radius : radius) &&
                (result < 0 || distance < Lena::Distance(point, Villages()[result].center)))
            {
                result = i;
            }
        }
        return result;
    }

    Lena::Person* Module::LocalGuard(const Lena::Person& reporter) const
    {
        int village = Location(reporter.Position());
        if (village < 0)
        {
            village = reporter.settlement;
        }
        Lena::Person* result = nullptr;
        float best = 1e9f;
        for (auto id : world.people)
        {
            auto* p = world.Find(id);
            if (!p || p->state.dead || p->indoors || !p->IsActive() ||
                p->role != Lena::Role::Guard || p->settlement != village)
            {
                continue;
            }
            float distance = Lena::Distance(reporter.Position(), p->Position());
            if (distance < best)
            {
                result = p;
                best = distance;
            }
        }
        return result;
    }

    RenderPoint Module::DrinkingPoint(const Lena::Person& person) const
    {
        if (person.species != Lena::Species::Human)
        {
            // Wildlife forages for moisture locally instead of travelling to a village well.
            return world.Safe(person.Position());
        }
        int village = Location(person.Position(), 1e9f);
        const auto center = Market(village);
        return world.Safe({center.x + 1, center.y - 2});
    }

    bool Module::Respawn(Lena::Person& p)
    {
        const auto patrol = roadPatrols.find(p.GetId());
        std::vector<RenderPoint> packSites;
        if (p.wolfPack >= 0)
        {
            auto anchor = packHomes[p.wolfPack];
            for (auto id : wolfPacks[p.wolfPack])
            {
                const auto* member = world.Find(id);
                if (member && member != &p && !member->state.dead)
                {
                    anchor = member->Position();
                    break;
                }
            }
            for (int i = 0; i < 32; ++i)
            {
                const float angle = i * .7853982f;
                const float radius = 3.f + (i / 8) * 4.f;
                packSites.push_back(world.Safe(
                    {anchor.x + std::cos(angle) * radius, anchor.y + std::sin(angle) * radius}));
            }
            packSites.insert(packSites.end(), monsterSpawns.begin(), monsterSpawns.end());
        }
        const auto& sites = p.wolfPack >= 0               ? packSites
                            : patrol == roadPatrols.end() ? monsterSpawns
                                                          : roadHabitats[patrol->second];
        for (size_t attempt = 0; attempt < sites.size(); ++attempt)
        {
            ++progress.respawnSequence;
            auto candidate =
                sites[p.wolfPack >= 0 ? attempt : progress.respawnSequence % sites.size()];
            if (Lena::Distance(candidate, world.canal) < 26 ||
                Lena::Distance(candidate, p.Position()) < 12 ||
                Lena::Distance(candidate, world.Player().Position()) < 12 ||
                VillageClearance(candidate) < 2)
            {
                continue;
            }
            bool occupied = false;
            for (auto id : world.people)
            {
                auto* other = world.Find(id);
                occupied = occupied || (other && !other->state.dead &&
                                        Lena::Distance(candidate, other->Position()) < .7f);
            }
            if (occupied)
            {
                continue;
            }
            const unsigned generation = p.state.generation + 1;
            if (p.state.playerCredit && !p.state.absorbed &&
                (world.minutes - p.state.deathMinute) * 60 <= content.mana.windowSeconds)
            {
                Remnant remnant;
                remnant.slot = p.GetId();
                remnant.generation = p.state.generation;
                remnant.position = p.Position();
                remnant.minute = p.state.deathMinute;
                remnant.mana = p.state.manaMax;
                ShowRemnant(remnant);
                progress.remnants.push_back(remnant);
            }
            scheduler->clear(p.key);
            p.state = Lena::State{};
            p.state.generation = generation;
            p.state.health = p.maxHealth;
            p.state.manaCurrent = p.state.manaMax =
                static_cast<float>(definitions.at(p.key).manaMax);
            p.state.hunger = 35;
            p.state.destination = p.state.habitat = candidate;
            p.home = p.work = candidate;
            p.SetPosition(candidate);
            p.path.clear();
            p.pathIndex = 0;
            p.routeTimer = 0;
            p.sightTimer = 0;
            p.motionSeconds = 0;
            Profiler::Count("arcana.monsters_respawned");
            return true;
        }
        Profiler::Count("arcana.monster_respawns_deferred");
        return false;
    }

    void Module::Share(Lena::Person& source, Lena::Person& target)
    {
        Profiler::Scope scope("arcana.rumor_contact");
        if (source.state.dead || target.state.dead || source.indoors || target.indoors ||
            Lena::Distance(source.Position(), target.Position()) >= 1.4f ||
            !world.Visible(source.Position(), target.Position()))
        {
            return;
        }
        for (auto factId : source.state.known)
        {
            const auto* fact = world.GetFact(factId);
            if (fact && target.state.known.insert(factId).second)
            {
                target.state.grief = std::min(100.f, target.state.grief + (fact->death ? 12 : 0));
                target.state.fear = std::min(100.f, target.state.fear + (fact->crime ? 8 : 0));
                Profiler::Count("arcana.rumors_delivered");
                if (source.settlement != target.settlement)
                {
                    Profiler::Count("arcana.rumors_cross_village");
                }
            }
        }
    }

    void Module::UpdateExpansion(float dt)
    {
        Profiler::Scope scope("arcana.expansion_update");
        UpdateEvents(dt);
        int monsters = 0, carriers = 0, indoorCount = 0, returningCount = 0;
        bool indexChanged = false;
        auto& remnants = progress.remnants;
        for (auto it = remnants.begin(); it != remnants.end();)
        {
            if ((world.minutes - it->minute) * 60 > content.mana.windowSeconds)
            {
                if (auto* actor = world.scene.Find(it->visual))
                {
                    world.scene.Destroy(*actor);
                }
                it = remnants.erase(it);
            }
            else
            {
                ++it;
            }
        }
        for (auto id : world.people)
        {
            auto* p = world.Find(id);
            if (!p)
            {
                continue;
            }
            if (p->beast)
            {
                if (p->state.dead && (world.minutes - p->state.deathMinute) * 60 >= 5)
                {
                    indexChanged = Respawn(*p) || indexChanged;
                }
                monsters += !p->state.dead;
            }
            indoorCount += !p->state.dead && p->indoors;
            returningCount += !p->state.dead && p->returningHome;
            if (!p->courier || p->state.dead || p->state.detained || p->state.surrendered)
            {
                continue;
            }
            ++carriers;
            auto& s = p->state;
            s.travelWait = std::max(0.f, s.travelWait - dt);
            if (s.travelWait <= 0 && s.travelTown >= 0 &&
                Lena::Distance(p->Position(), Villages()[s.travelTown].center) < 1.5f)
            {
                s.travelTown = s.travelTown == 0
                                   ? static_cast<int>((world.tick / 60 + p->GetId()) % 4) + 1
                                   : 0;
                s.travelWait = 12;
                s.decision = 0;
                Profiler::Count("arcana.courier_arrivals");
            }
        }
        if (indexChanged)
        {
            world.RebuildIndex();
        }
        double seconds = world.minutes * 60 - progress.lastEconomy;
        if (seconds >= 10)
        {
            UpdateEconomy(seconds);
            progress.lastEconomy = world.minutes * 60;
        }
        Profiler::Gauge("arcana.monsters_alive", monsters);
        Profiler::Gauge("housing.indoors_count", indoorCount);
        Profiler::Gauge("housing.returning_count", returningCount);
        Profiler::Gauge("arcana.couriers_alive", carriers);
    }

    void Module::ShowRemnant(Remnant& remnant)
    {
        auto& actor = world.scene.Spawn(world.scene.Root(), "ArcanaManaRemnant");
        actor.SetPosition(remnant.position);
        actor.onDraw = [](const Actor& object, const SceneView& view)
        {
            auto p = view.Screen(object);
            RenderQueue::EnableTexture(false);
            RenderQueue::Color(.1f, .6f, 1.f, .7f);
            RenderQueue::Begin(GL_QUADS);
            for (auto offset : {RenderPoint{-12, -7},
                                RenderPoint{12, -7},
                                RenderPoint{12, -2},
                                RenderPoint{-12, -2}})
            {
                RenderQueue::Vertex(p.x + offset.x, p.y + offset.y);
            }
            RenderQueue::End();
        };
        remnant.visual = actor.GetId();
    }

    bool Module::AbsorbRemnant()
    {
        auto& remnants = progress.remnants;
        for (auto it = remnants.begin(); it != remnants.end(); ++it)
        {
            if (Near(it->position, 2) &&
                (world.minutes - it->minute) * 60 <= content.mana.windowSeconds)
            {
                const auto* source = world.Find(it->slot);
                if (!source)
                {
                    continue;
                }
                AbsorbMana(*source);
                if (auto* actor = world.scene.Find(it->visual))
                {
                    world.scene.Destroy(*actor);
                }
                remnants.erase(it);
                return true;
            }
        }
        return false;
    }

    void Module::AbsorbMana(const Lena::Person& source)
    {
        Profiler::Scope scope("arcana.mana_absorb");
        auto& player = world.Player().state;
        const float limit = source.species == Lena::Species::Boar   ? BoarManaLimit
                            : source.species == Lena::Species::Wolf ? WolfManaLimit
                                                                    : 0.f;
        const float gain = std::min(BeastManaGain, std::max(0.f, limit - player.manaMax));
        // A lower-tier source never reduces capacity already gained from wolves.
        player.manaMax += gain;
        ++progress.boarKills;
        Profiler::Count("arcana.mana_absorptions");
        Profiler::Count("arcana.mana_capacity_gained", static_cast<std::uint64_t>(gain));
        if (gain == 0)
        {
            Profiler::Count("arcana.mana_absorptions_at_limit");
        }
        Profiler::Gauge("arcana.player_mana_max", player.manaMax);
        Profiler::Gauge("arcana.last_mana_capacity_gain", gain);
    }

    void Module::UpdateEconomy(double seconds)
    {
        Profiler::Scope scope("arcana.village_economy");
        for (auto id : world.people)
        {
            auto* p = world.Find(id);
            if (!p || p->state.dead)
            {
                continue;
            }
            if (p->state.hunger > 95 || p->state.thirst > 95 || p->state.exposure > 80)
            {
                float damage = static_cast<float>(seconds / 86400 * 6);
                world.Damage(*p, *p, damage);
            }
        }
        for (int v = 0; v < 5; ++v)
        {
            auto& town = Town(v);
            int workers = 0, guards = 0;
            for (auto id : world.people)
            {
                auto* p = world.Find(id);
                if (!p || p->settlement != v || p->state.dead)
                {
                    continue;
                }
                guards += p->role == Lena::Role::Guard;
                workers += p->state.action == Lena::Action::Work &&
                           Lena::Distance(p->Position(), p->work) < 2;
                if (p->state.food < 1 && town.food >= 1 && Location(p->Position()) == v)
                {
                    town.food -= 1;
                    p->state.food += 1;
                }
            }
            double produced = workers * seconds / 600;
            town.food += produced;
            town.production += produced;
            town.security = std::min(100.0, town.security + guards * seconds / 36000);
        }
    }

    void Module::FillVillages(WorldMonitor::Snapshot& snapshot) const
    {
        Profiler::Scope scope("arcana.village_statistics");
        snapshot.settlements.clear();
        for (int v = 0; v < 5; ++v)
        {
            WorldMonitor::Settlement entry;
            entry.id = Villages()[v].id;
            entry.name = Villages()[v].name;
            entry.metrics.insert({{"mini_quests_total", 0},
                                  {"mini_quests_offered", 0},
                                  {"mini_quests_active", 0},
                                  {"mini_quests_ready", 0}});
            for (const auto& quest : progress.miniQuests.quests)
            {
                if (quest.village == v)
                {
                    entry.metrics["mini_quests_total"] += 1;
                    const char* status =
                        quest.status == MiniQuestStatus::Offered ? "mini_quests_offered"
                        : quest.status == MiniQuestStatus::Ready ? "mini_quests_ready"
                                                                 : "mini_quests_active";
                    entry.metrics[status] += 1;
                }
            }
            entry.metrics["mini_quest_waiting_seconds"] = progress.miniQuests.waiting[v];
            const auto& town = Town(v);
            int count = 0, present = 0, dead = 0, indoors = 0;
            double fear = 0, grief = 0, anger = 0, hunger = 0;
            std::set<std::uint64_t> known;
            for (auto id : world.people)
            {
                const auto* p = world.Find(id);
                if (!p || p->role == Lena::Role::Player || p->species != Lena::Species::Human)
                {
                    continue;
                }
                if (p->settlement == v)
                {
                    dead += p->state.dead;
                    if (!p->state.dead)
                    {
                        ++count;
                        entry.metrics["resident_food_total"] += p->state.food;
                        entry.metrics["resident_coins_total"] += p->state.coins;
                        entry.metrics["resident_medicine_total"] += p->state.medicine;
                    }
                }
                if (!p->state.dead && Location(p->Position()) == v)
                {
                    ++present;
                    indoors += p->indoors;
                    fear += p->state.fear;
                    grief += p->state.grief;
                    anger += p->state.anger;
                    hunger += p->state.hunger;
                    known.insert(p->state.known.begin(), p->state.known.end());
                }
            }
            double divisor = std::max(1, present);
            fear /= divisor;
            grief /= divisor;
            anger /= divisor;
            hunger /= divisor;
            int recent = 0;
            for (const auto& fact : world.facts)
            {
                recent += Location(fact.position) == v && (world.minutes - fact.minute) * 60 <= 120;
            }
            double calm =
                present ? std::max(0.0, 100 - fear * .5 - grief * .25 - anger * .25 - recent * 3)
                        : 0;
            entry.metrics.insert({{"population", count},
                                  {"npc_capacity", Villages()[v].population},
                                  {"house_count", Villages()[v].population},
                                  {"npcs_present", present},
                                  {"npcs_indoors", indoors},
                                  {"npcs_outdoors", present - indoors},
                                  {"resident_deaths", dead},
                                  {"food_stock", town.food},
                                  {"treasury", town.treasury},
                                  {"security", town.security},
                                  {"morale", town.morale},
                                  {"food_produced", town.production},
                                  {"food_consumed", town.consumption},
                                  {"mood_calm", calm},
                                  {"mood_anxiety", fear},
                                  {"mood_grief", grief},
                                  {"mood_hostility", anger},
                                  {"mood_hunger", hunger},
                                  {"recent_incidents", recent},
                                  {"known_rumors", static_cast<double>(known.size())},
                                  {"center_x", Villages()[v].center.x},
                                  {"center_y", Villages()[v].center.y}});
            snapshot.settlements.push_back(std::move(entry));
        }
    }
} // namespace Arcana
