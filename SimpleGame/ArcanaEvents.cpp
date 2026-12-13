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

namespace Arcana
{
    unsigned Module::EventRandom(unsigned limit)
    {
        auto& value = progress.events.random;
        value ^= value << 13;
        value ^= value >> 17;
        value ^= value << 5;
        return limit ? value % limit : 0;
    }

    bool Module::Combatant(const Lena::Person& p) const
    {
        return p.species == Lena::Species::Human && p.role == Lena::Role::Guard;
    }

    bool Module::Sheltering(const Lena::Person& p) const
    {
        const auto& events = progress.events;
        const auto it = events.assignments.find(p.GetId());
        return events.alarm && events.raidVillage >= 0 && it != events.assignments.end() &&
               it->second.duty == EventDuty::Shelter && it->second.generation == p.state.generation;
    }

    void Module::AssignEvent(Lena::Person& p, EventDuty duty, int village, Lena::Person* target)
    {
        EventAssignment assignment;
        assignment.duty = duty;
        assignment.generation = p.state.generation;
        assignment.village = village;
        assignment.target = target ? target->GetId() : 0;
        assignment.targetGeneration = target ? target->state.generation : 0;
        progress.events.assignments[p.GetId()] = assignment;
        scheduler->clear(p.key);
        world.SetAction(p, Lena::Action::Idle);
        p.state.decision = 0;
        if (duty == EventDuty::Shelter)
        {
            p.outdoorVisitSeconds = 0;
        }
    }

    void Module::StartRaid()
    {
        using namespace Lena;
        auto& e = progress.events;
        const int first = static_cast<int>(EventRandom(5));
        int village = -1;
        for (int offset = 0; offset < 5 && village < 0; ++offset)
        {
            const int candidate = (first + offset) % 5;
            for (auto id : world.people)
            {
                const auto* p = world.Find(id);
                if (p && !p->state.dead && p->species == Species::Human &&
                    p->settlement == candidate && p->role != Role::Player)
                {
                    village = candidate;
                    break;
                }
            }
        }
        if (village < 0)
        {
            return;
        }
        std::vector<Person*> pack;
        for (auto id : world.people)
        {
            auto* p = world.Find(id);
            if (p && p->beast && p->wolfPack < 0 && !p->state.dead && !p->state.surrendered &&
                p->state.health > 20 && !e.assignments.count(id) && !LostHouseEnemy(*p))
            {
                pack.push_back(p);
            }
        }
        const auto center = Villages()[village].center;
        std::sort(pack.begin(),
                  pack.end(),
                  [&](const Person* a, const Person* b)
                  {
                      return Distance(a->Position(), center) < Distance(b->Position(), center);
                  });
        if (pack.size() < 4)
        {
            return;
        }
        pack.resize(std::min(pack.size(), static_cast<size_t>(6 + EventRandom(5))));
        e.raidVillage = village;
        e.raidRemaining = 240;
        e.assemblyRemaining = 15;
        e.alarm = false;
        e.donors = 0;
        e.rally = pack.front()->Position();
        for (auto* p : pack)
        {
            AssignEvent(*p, EventDuty::Raider, village);
        }
        world.Log(Villages()[village].name + L" 인근에서 마수 무리가 집결하고 있다.",
                  MessageKind::Simulation);
        Profiler::Count("events.raids_started");
    }

    void Module::EndRaid()
    {
        auto& e = progress.events;
        if (e.raidVillage < 0)
        {
            return;
        }
        world.Log(Villages()[e.raidVillage].name +
                      L"의 침공 경보 해제. 생존자는 일상으로 복귀한다.",
                  Lena::MessageKind::Simulation);
        e.raidVillage = -1;
        e.raidRemaining = e.assemblyRemaining = 0;
        e.alarm = false;
        e.nextRaid = static_cast<float>(180 + EventRandom(121));
        for (auto it = e.assignments.begin(); it != e.assignments.end();)
        {
            auto* p = world.Find(it->first);
            auto& assignment = it->second;
            if (assignment.duty == EventDuty::Hunter || assignment.duty == EventDuty::Returning)
            {
                ++it;
                continue;
            }
            if (p)
            {
                scheduler->clear(p->key);
                world.SetAction(*p, Lena::Action::Idle);
                p->state.decision = 0;
            }
            if (!p || p->state.dead ||
                (assignment.duty == EventDuty::Shelter && assignment.cargo <= 0))
            {
                it = e.assignments.erase(it);
            }
            else
            {
                assignment.duty = EventDuty::Returning;
                assignment.village = std::max(0, p->settlement);
                assignment.remaining = 240;
                ++it;
            }
        }
        Profiler::Count("events.raids_ended");
    }

    void Module::RequestAid()
    {
        using namespace Lena;
        auto& e = progress.events;
        for (const auto& pair : e.assignments)
        {
            if (pair.second.duty == EventDuty::Messenger)
            {
                return;
            }
        }
        int donor = -1;
        float nearest = 1e9f;
        for (int v = 0; v < 5; ++v)
        {
            if (v == e.raidVillage || (e.donors & (1u << v)))
            {
                continue;
            }
            int guards = 0;
            for (auto id : world.people)
            {
                const auto* p = world.Find(id);
                guards += p && Combatant(*p) && p->settlement == v && !p->state.dead &&
                          !p->state.detained && !p->state.surrendered && p->state.health > 30 &&
                          !e.assignments.count(id);
            }
            const float distance = Distance(Villages()[v].center, Villages()[e.raidVillage].center);
            if (guards >= 2 && distance < nearest)
            {
                donor = v;
                nearest = distance;
            }
        }
        if (donor < 0)
        {
            return;
        }
        Person* messenger = nullptr;
        for (auto id : world.people)
        {
            auto* p = world.Find(id);
            if (!p || p->state.dead || p->state.detained || p->state.surrendered ||
                p->state.health <= 40 || p->species != Species::Human || Combatant(*p) ||
                p->role == Role::Player || p->role == Role::Bandit || p->key == "serdin_01" ||
                p->key == "bran_01" ||
                Location(p->Position(), Villages()[e.raidVillage].radius + 10) != e.raidVillage)
            {
                continue;
            }
            auto assignment = e.assignments.find(id);
            if (assignment != e.assignments.end() && assignment->second.duty != EventDuty::Shelter)
            {
                continue;
            }
            if (!messenger || p->courier)
            {
                messenger = p;
            }
            if (p->courier)
            {
                break;
            }
        }
        if (messenger)
        {
            AssignEvent(*messenger, EventDuty::Messenger, donor);
            world.Log(messenger->displayName + L"이 " + Villages()[donor].name +
                          L"에 지원 요청을 전하러 출발했다.",
                      MessageKind::Simulation);
            Profiler::Count("events.aid_messengers_sent");
        }
    }

    void Module::StartHunt(int village)
    {
        using namespace Lena;
        auto& e = progress.events;
        if (e.raidVillage == village)
        {
            return;
        }
        for (const auto& pair : e.assignments)
        {
            if (pair.second.village == village &&
                (pair.second.duty == EventDuty::Hunter || pair.second.cargo > 0))
            {
                return;
            }
        }
        int residents = 0;
        Person* hunter = nullptr;
        for (auto id : world.people)
        {
            auto* p = world.Find(id);
            if (!p || p->state.dead || p->settlement != village || p->species != Species::Human ||
                p->role == Role::Player)
            {
                continue;
            }
            ++residents;
            if (!hunter && !MiniQuestDuty(*p) && p->role == Role::Resident && !p->courier &&
                p->household >= 0 && p->key.compare(0, 7, "arcana:") == 0 && p->state.health > 60 &&
                p->state.hunger < 80 && p->state.thirst < 80 && p->state.fatigue < 80 &&
                p->state.threatSeconds <= 0 && !p->state.detained && !p->state.surrendered &&
                !e.assignments.count(id) && Location(p->Position()) == village)
            {
                hunter = p;
            }
        }
        // Keep a reserve of twelve meals per living resident. No prey means no new food.
        if (!hunter || Town(village).food >= residents * 12)
        {
            return;
        }
        Person* prey = nullptr;
        float nearest = 70;
        for (auto id : world.people)
        {
            auto* p = world.Find(id);
            if (!p || !Herbivore(p->species) || p->state.dead)
            {
                continue;
            }
            bool reserved = false;
            for (const auto& pair : e.assignments)
            {
                reserved =
                    reserved || (pair.second.duty == EventDuty::Hunter && pair.second.target == id);
            }
            const float distance = Distance(hunter->Position(), p->Position());
            if (!reserved && distance < nearest)
            {
                nearest = distance;
                prey = p;
            }
        }
        if (prey)
        {
            AssignEvent(*hunter, EventDuty::Hunter, village, prey);
            world.Log(hunter->displayName + L"이 " + Villages()[village].name +
                          L"의 식량을 구하러 사냥에 나섰다.",
                      MessageKind::Simulation);
            Profiler::Count("events.hunts_started");
        }
    }

    bool Module::DecideEvent(Lena::Person& p)
    {
        using namespace Lena;
        auto& e = progress.events;
        auto it = e.assignments.find(p.GetId());
        if (it == e.assignments.end() || p.state.dead || p.state.detained || p.state.surrendered ||
            it->second.generation != p.state.generation)
        {
            return false;
        }
        Profiler::Scope scope("events.decide");
        Profiler::Count("events.decisions");
        auto& assignment = it->second;
        auto travel = [&](RenderPoint destination)
        {
            p.state.destination = world.Safe(destination);
            world.SetAction(p, Action::Travel);
        };
        if (assignment.duty == EventDuty::Shelter)
        {
            world.SetAction(p, Action::Idle);
            return true;
        }
        if (p.state.health <= 12)
        {
            world.SetAction(p, Action::Rest);
            return true;
        }
        if (assignment.duty == EventDuty::Raider || assignment.duty == EventDuty::Defender)
        {
            Person* enemy = nullptr;
            float nearest = assignment.duty == EventDuty::Raider ? 9.f : 14.f;
            for (auto id : world.Nearby(p.Position(), nearest))
            {
                auto* other = world.Find(id);
                if (!other || other == &p || other->state.dead || other->indoors ||
                    !other->IsActive() || !world.Visible(p.Position(), other->Position()))
                {
                    continue;
                }
                const bool hostile = assignment.duty == EventDuty::Raider
                                         ? other->species == Species::Human
                                         : other->beast;
                const float distance = Distance(p.Position(), other->Position());
                if (hostile && distance < nearest)
                {
                    enemy = other;
                    nearest = distance;
                }
            }
            if (enemy)
            {
                world.SetAction(p, Action::Attack, enemy->GetId());
            }
            else if (assignment.duty == EventDuty::Raider)
            {
                travel(e.assemblyRemaining > 0 ? e.rally : Market(assignment.village));
            }
            else
            {
                const auto center = Market(assignment.village);
                const float distance = std::max(1.f, Distance(center, e.rally));
                const float offset = static_cast<float>(p.GetId() % 3) - 1.f;
                travel({center.x + (e.rally.x - center.x) / distance * 7 + offset,
                        center.y + (e.rally.y - center.y) / distance * 7 - offset});
            }
            return true;
        }
        auto* aggressor = world.Find(p.state.aggressor);
        if (p.state.threatSeconds > 0 && aggressor && !aggressor->state.dead &&
            !aggressor->indoors && Distance(p.Position(), aggressor->Position()) < 7)
        {
            world.SetAction(p, Action::Flee, aggressor->GetId());
            return true;
        }
        if (assignment.duty == EventDuty::Hunter)
        {
            auto* prey = world.Find(assignment.target);
            if (prey && prey->state.generation == assignment.targetGeneration)
            {
                if (prey->state.dead)
                {
                    travel(prey->Position());
                }
                else
                {
                    world.SetAction(p, Action::Hunt, prey->GetId());
                }
                return true;
            }
        }
        if (assignment.duty == EventDuty::Messenger)
        {
            auto* recipient = LocalGuard(p);
            // LocalGuard uses the current village; a request can only be delivered at its
            // destination.
            if (recipient && recipient->settlement == assignment.village)
            {
                travel(recipient->Position());
            }
            else
            {
                travel(Market(assignment.village));
            }
            return true;
        }
        travel(p.beast ? p.home : Market(assignment.village));
        return true;
    }

    void Module::UpdateEvents(float dt)
    {
        eventPulse += dt;
        if (eventPulse < 1)
        {
            return;
        }
        Profiler::Scope scope("events.update");
        const float seconds = eventPulse;
        eventPulse = 0;
        using namespace Lena;
        auto& e = progress.events;
        int raiders = 0, defenders = 0, hunters = 0;
        for (auto it = e.assignments.begin(); it != e.assignments.end();)
        {
            auto* p = world.Find(it->first);
            auto& assignment = it->second;
            if (!p || p->state.dead || p->state.generation != assignment.generation ||
                p->state.detained || p->state.surrendered)
            {
                if (p && p->state.generation == assignment.generation)
                {
                    scheduler->clear(p->key);
                    p->state.decision = 0;
                }
                it = e.assignments.erase(it);
                continue;
            }
            assignment.remaining = std::max(0.f, assignment.remaining - seconds);
            raiders += assignment.duty == EventDuty::Raider;
            defenders += assignment.duty == EventDuty::Defender && p->state.health > 12;
            hunters += assignment.duty == EventDuty::Hunter;
            if (assignment.duty == EventDuty::Raider &&
                Distance(p->Position(), Villages()[assignment.village].center) <
                    Villages()[assignment.village].radius + 8)
            {
                if (!e.alarm)
                {
                    world.Log(Villages()[assignment.village].name +
                                  L" 침공 경보! 주민은 대피하고 경비병은 집결한다.",
                              MessageKind::Simulation);
                }
                e.alarm = true;
            }
            if (assignment.duty == EventDuty::Hunter)
            {
                auto* prey = world.Find(assignment.target);
                const bool valid = prey && prey->state.generation == assignment.targetGeneration;
                if (valid && prey->state.dead && !p->indoors && prey->state.corpseFood > 0 &&
                    Distance(p->Position(), prey->Position()) < 1.4f &&
                    world.Visible(p->Position(), prey->Position()))
                {
                    const float meat = std::min(12.f, prey->state.corpseFood);
                    prey->state.corpseFood -= meat;
                    p->state.food += meat;
                    assignment.cargo += meat;
                    assignment.duty = EventDuty::Returning;
                    assignment.remaining = 240;
                    p->state.decision = 0;
                    Profiler::Count("events.hunting_rations_collected",
                                    static_cast<std::uint64_t>(meat));
                }
                else if (!valid || (prey->state.dead && prey->state.corpseFood <= 0) ||
                         assignment.remaining <= 0 || p->state.health < 30)
                {
                    assignment.duty = EventDuty::Returning;
                    assignment.remaining = 240;
                    p->state.decision = 0;
                }
            }
            if (assignment.duty == EventDuty::Messenger && e.raidVillage >= 0)
            {
                auto* guard = LocalGuard(*p);
                if (guard && guard->settlement == assignment.village && !p->indoors &&
                    Distance(p->Position(), guard->Position()) < 1.4f &&
                    world.Visible(p->Position(), guard->Position()))
                {
                    std::vector<Person*> available;
                    for (auto id : world.people)
                    {
                        auto* other = world.Find(id);
                        if (other && Combatant(*other) && other->settlement == assignment.village &&
                            !other->state.dead && !other->state.detained &&
                            !other->state.surrendered && other->state.health > 30 &&
                            !e.assignments.count(id))
                        {
                            available.push_back(other);
                        }
                    }
                    // Leave at least one fit guard at the donor village.
                    const size_t sent =
                        available.empty() ? 0 : std::min(size_t(2), available.size() - 1);
                    for (size_t i = 0; i < sent; ++i)
                    {
                        AssignEvent(*available[i], EventDuty::Defender, e.raidVillage);
                    }
                    e.donors |= 1u << assignment.village;
                    world.Log(Villages()[assignment.village].name + L"에 지원 요청 도착. 경비병 " +
                                  std::to_wstring(sent) + L"명이 출발했다.",
                              MessageKind::Simulation);
                    assignment.duty = EventDuty::Returning;
                    assignment.village = p->settlement;
                    assignment.remaining = 240;
                    p->state.decision = 0;
                    Profiler::Count("events.reinforcements_sent", sent);
                }
            }
            if (assignment.duty == EventDuty::Messenger && assignment.remaining <= 0)
            {
                e.donors |= 1u << assignment.village;
                assignment.duty = EventDuty::Returning;
                assignment.village = p->settlement;
                assignment.remaining = 240;
                p->state.decision = 0;
            }
            if (assignment.duty == EventDuty::Returning)
            {
                const auto destination = p->beast ? p->home : Market(assignment.village);
                const bool arrived = Distance(p->Position(), destination) < 2 && !p->indoors;
                if (arrived || assignment.remaining <= 0)
                {
                    // Failed trips keep the food on the actor; a warehouse transfer requires
                    // arrival.
                    const float delivered = arrived ? std::min(assignment.cargo, p->state.food) : 0;
                    if (delivered > 0)
                    {
                        p->state.food -= delivered;
                        Town(assignment.village).food += delivered;
                        Town(assignment.village).production += delivered;
                        world.Log(p->displayName + L"이 사냥 식량 " +
                                      std::to_wstring(static_cast<int>(delivered)) +
                                      L"인분을 마을 창고에 전달했다.",
                                  MessageKind::Simulation);
                        Profiler::Count("events.hunts_delivered");
                    }
                    scheduler->clear(p->key);
                    world.SetAction(*p, Action::Idle);
                    p->state.decision = 0;
                    it = e.assignments.erase(it);
                    continue;
                }
            }
            ++it;
        }
        if (e.raidVillage >= 0)
        {
            e.raidRemaining = std::max(0.f, e.raidRemaining - seconds);
            e.assemblyRemaining = std::max(0.f, e.assemblyRemaining - seconds);
            if (!raiders || e.raidRemaining <= 0)
            {
                EndRaid();
            }
            else if (e.alarm)
            {
                for (auto id : world.people)
                {
                    auto* p = world.Find(id);
                    if (!p || p->species != Species::Human || p->role == Role::Player ||
                        p->state.dead || p->state.detained || p->state.surrendered ||
                        Location(p->Position(), Villages()[e.raidVillage].radius + 10) !=
                            e.raidVillage)
                    {
                        continue;
                    }
                    auto current = e.assignments.find(id);
                    if (current != e.assignments.end())
                    {
                        if (!p->beast && !Combatant(*p) &&
                            (current->second.duty == EventDuty::Hunter ||
                             current->second.duty == EventDuty::Returning))
                        {
                            current->second.duty = EventDuty::Shelter;
                            p->outdoorVisitSeconds = 0;
                            world.SetAction(*p, Action::Idle);
                            p->state.decision = 0;
                            scheduler->clear(p->key);
                        }
                        continue;
                    }
                    if (Combatant(*p))
                    {
                        AssignEvent(*p, EventDuty::Defender, e.raidVillage);
                        ++defenders;
                    }
                    else if (p->household >= 0)
                    {
                        AssignEvent(*p, EventDuty::Shelter, e.raidVillage);
                    }
                }
                if (raiders > std::max(3, defenders * 2))
                {
                    RequestAid();
                }
            }
        }
        else
        {
            e.nextRaid = std::max(0.f, e.nextRaid - seconds);
            if (e.nextRaid <= 0)
            {
                e.nextRaid = 30;
                StartRaid();
            }
        }
        for (int village = 0; village < 5; ++village)
        {
            e.nextHunt[village] = std::max(0.f, e.nextHunt[village] - seconds);
            if (e.nextHunt[village] <= 0)
            {
                e.nextHunt[village] = static_cast<float>(90 + EventRandom(61));
                StartHunt(village);
            }
        }
        Profiler::Gauge("events.raiders_alive", raiders);
        Profiler::Gauge("events.defenders_assigned", defenders);
        Profiler::Gauge("events.hunters_active", hunters);
    }

    void Module::WriteEvents(std::ostream& out) const
    {
        const auto& e = progress.events;
        out << "ARCANA_EVENTS_1 " << e.raidVillage << ' ' << e.raidRemaining << ' '
            << e.assemblyRemaining << ' ' << e.nextRaid << ' ' << e.alarm << ' ' << e.donors << ' '
            << e.random << ' ' << e.rally.x << ' ' << e.rally.y << '\n';
        for (float timer : e.nextHunt)
        {
            out << timer << ' ';
        }
        out << '\n' << e.assignments.size() << '\n';
        for (const auto& pair : e.assignments)
        {
            const auto& a = pair.second;
            out << pair.first << ' ' << static_cast<int>(a.duty) << ' ' << a.generation << ' '
                << a.village << ' ' << a.target << ' ' << a.targetGeneration << ' ' << a.cargo
                << ' ' << a.remaining << '\n';
        }
    }

    bool Module::ReadEvents(std::istream& in, VillageEvents& e) const
    {
        std::string tag;
        in >> tag >> e.raidVillage >> e.raidRemaining >> e.assemblyRemaining >> e.nextRaid >>
            e.alarm >> e.donors >> e.random >> e.rally.x >> e.rally.y;
        auto timer = [](float value)
        {
            return std::isfinite(value) && value >= 0 && value <= 600;
        };
        if (!in || tag != "ARCANA_EVENTS_1" || e.raidVillage < -1 || e.raidVillage >= 5 ||
            !timer(e.raidRemaining) || !timer(e.assemblyRemaining) || !timer(e.nextRaid) ||
            e.donors > 31 || e.random == 0 || !std::isfinite(e.rally.x) ||
            !std::isfinite(e.rally.y) || std::abs(e.rally.x) > world.extent ||
            std::abs(e.rally.y) > world.extent || (e.raidVillage < 0 && e.alarm))
        {
            return false;
        }
        for (float& value : e.nextHunt)
        {
            in >> value;
            if (!in || !timer(value))
            {
                return false;
            }
        }
        size_t count = 0;
        in >> count;
        if (!in || count > world.people.size())
        {
            return false;
        }
        for (size_t i = 0; i < count; ++i)
        {
            Actor::Id id = 0;
            int duty = 0;
            EventAssignment a;
            in >> id >> duty >> a.generation >> a.village >> a.target >> a.targetGeneration >>
                a.cargo >> a.remaining;
            const auto* p = world.Find(id);
            const auto* target = world.Find(a.target);
            if (!in || !p || p->role == Lena::Role::Player || duty < 0 || duty > 5 ||
                a.village < 0 || a.village >= 5 || a.generation > 1000000 ||
                a.targetGeneration > 1000000 || !timer(a.remaining) || !std::isfinite(a.cargo) ||
                a.cargo < 0 || a.cargo > 12 || (a.target && !target) ||
                !e.assignments.emplace(id, a).second)
            {
                return false;
            }
            a.duty = static_cast<EventDuty>(duty);
            if ((p->species != Lena::Species::Human && !p->beast) ||
                (!a.target && a.targetGeneration != 0) ||
                (a.cargo > 0 && a.duty != EventDuty::Returning && a.duty != EventDuty::Shelter) ||
                (a.duty == EventDuty::Raider && (!p->beast || e.raidVillage != a.village)) ||
                (a.duty == EventDuty::Defender && (!Combatant(*p) || e.raidVillage != a.village)) ||
                (a.duty == EventDuty::Shelter && (p->household < 0 || !e.alarm)) ||
                (a.duty == EventDuty::Messenger &&
                 (p->species != Lena::Species::Human || e.raidVillage < 0)) ||
                (a.duty == EventDuty::Hunter && (p->species != Lena::Species::Human || !target ||
                                                 !Lena::Herbivore(target->species))))
            {
                return false;
            }
            e.assignments.at(id) = a;
        }
        return true;
    }
} // namespace Arcana
