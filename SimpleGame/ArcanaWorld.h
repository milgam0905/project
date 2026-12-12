#pragma once

#include "bp/native.hpp"
#include "LenaWorld.h"
#include <iosfwd>
#include <cstdint>
#include <memory>

namespace Arcana
{
    constexpr float BasicAttackDamage = 60.f;
    constexpr int StartingVillage = 4;
    constexpr RenderPoint BurnedHouse{-83.f, -16.f};
    constexpr RenderPoint StartingVillageEntrance{-83.f, -37.f};
    constexpr float MapHalfPixels = 5040.f;

    struct Village
    {
        std::string id, region;
        std::wstring name;
        RenderPoint center;
        int population;
        float radius;
    };

    const std::array<Village, 5>& Villages();

    struct Road
    {
        RenderPoint start, end;
    };

    const std::array<Road, 11>& Roads();
    RenderPoint Market(int village);
    std::array<RenderPoint, 4> MapCorners();
    bool InsideMap(RenderPoint point, float margin = 0);
    bool CastleFootprint(RenderPoint point, float margin = 0);
    int HouseOffset(int village);
    int TotalResidents();
    void BuildVillageHouses(Lena::World& world);
    float DistanceFromVillage(RenderPoint point);
    float VillageClearance(RenderPoint point);

    struct Remnant
    {
        Actor::Id slot = 0, visual = 0;
        unsigned generation = 0;
        RenderPoint position{0, 0};
        double minute = 0, mana = 0;
    };

    enum class EventDuty
    {
        Raider,
        Defender,
        Messenger,
        Hunter,
        Returning,
        Shelter
    };

    struct EventAssignment
    {
        EventDuty duty = EventDuty::Returning;
        unsigned generation = 0;
        int village = 0;
        Actor::Id target = 0;
        unsigned targetGeneration = 0;
        float cargo = 0;
        float remaining = 240;
    };

    struct VillageEvents
    {
        int raidVillage = -1;
        float raidRemaining = 0, assemblyRemaining = 0;
        float nextRaid = 90;
        bool alarm = false;
        unsigned donors = 0;
        std::uint32_t random = 0xA4CA742u;
        RenderPoint rally{0, 0};
        std::array<float, 5> nextHunt{{40, 55, 70, 85, 100}};
        std::map<Actor::Id, EventAssignment> assignments;
    };

    struct Progress
    {
        int step = 0;
        bool combustion = false;
        bool dispatched = false;
        unsigned boarKills = 0;
        double disturbance = 10;
        RenderPoint dispatchPosition{7, 5};
        std::map<std::string, bp::native::ActiveAction> actions;
        std::array<Lena::Town, 5> towns;
        std::uint64_t respawnSequence = 0;
        double lastEconomy = 0;
        std::vector<Remnant> remnants;
        VillageEvents events;
    };

    // Content IDs remain database TEXT IDs; SceneGraph alone owns the live Actors.
    class Module
    {
      public:
        explicit Module(Lena::World& world);
        void Seed();
        void Decide(Lena::Person& person);
        void Update(float dt);
        void Interact();
        void Cast();
        void Attack();
        void SelectTarget(Actor::Id id);
        Actor::Id SelectedTarget() const;
        RenderPoint moveDirection{.7071068f, .7071068f};
        float attackSeconds = 0;
        void Rest(float dt);
        float fireSeconds = 0;
        RenderPoint firePosition{0, 0};
        void Hit(Lena::Person& attacker, Lena::Person& victim);
        void Enrich(WorldMonitor::Snapshot& snapshot, bool statistics = true) const;
        std::wstring Objective() const;
        void Write(std::ostream& out) const;
        bool Read(std::istream& in,
                  Progress& result,
                  double minutes,
                  bool legacyLayout = false) const;
        void Restore(Progress progress);
        const Progress& State() const;
        const RenderPoint forge{-85, -40};
        const RenderPoint outpost{-75, -40};
        const RenderPoint territory{-55, -25};
        Lena::Town& Town(int village);
        const Lena::Town& Town(int village) const;
        int Location(RenderPoint point, float radius = -1.f) const;
        Lena::Person* LocalGuard(const Lena::Person& reporter) const;
        RenderPoint DrinkingPoint(const Lena::Person& person) const;
        RenderPoint WanderPoint(const Lena::Person& person, float phase) const;
        void RestoreHabitats();
        void Share(Lena::Person& source, Lena::Person& target);
        bool ManageHousing(Lena::Person& person, float dt);
        bool CallResident();

      private:
        Lena::World& world;
        bp::native::Content content;
        std::unique_ptr<bp::native::Scheduler> scheduler;
        Progress progress;
        std::map<std::string, std::wstring> objectives;
        std::map<std::string, bp::native::Entity> definitions;
        std::map<std::string, Actor::Id> actorIds;
        double fireCost = 20;
        double fireEfficiency = 2.5;
        double pulse = 0;
        std::vector<Actor::Id> projectiles;
        void UpdateProjectiles(float dt);
        void ClearProjectiles();
        bool Enemy(const Lena::Person& person) const;
        bool Attackable(const Lena::Person& person) const;
        bool AttackingPlayer(const Lena::Person& person) const;
        Lena::Person* AttackTarget(float range) const;
        Actor::Id selectedTarget = 0;
        unsigned selectedGeneration = 0;
        bool Near(RenderPoint point, float distance = 2.5f) const;
        Lena::Person* Named(const std::string& id) const;
        std::vector<RenderPoint> monsterSpawns;
        std::vector<RenderPoint> wildlifeSpawns;
        std::array<std::vector<RenderPoint>, 4> roadHabitats;
        std::map<Actor::Id, size_t> roadPatrols;
        RenderPoint InitialMonsterSpawn(int index) const;
        void PrepareEcology();
        void UpdateExpansion(float dt);
        void UpdateEconomy(double seconds);
        void FillVillages(WorldMonitor::Snapshot& snapshot) const;
        bool Respawn(Lena::Person& person);
        void ShowRemnant(Remnant& remnant);
        bool AbsorbRemnant();
        void AssignHomes();
        bool WorkDue(const Lena::Person& person) const;
        bool WantsHome(const Lena::Person& person) const;
        float eventPulse = 0;
        void UpdateEvents(float dt);
        bool DecideEvent(Lena::Person& person);
        bool Sheltering(const Lena::Person& person) const;
        bool Combatant(const Lena::Person& person) const;
        void AssignEvent(Lena::Person& person,
                         EventDuty duty,
                         int village,
                         Lena::Person* target = nullptr);
        void StartRaid();
        void EndRaid();
        void RequestAid();
        void StartHunt(int village);
        unsigned EventRandom(unsigned limit);
        void WriteEvents(std::ostream& out) const;
        bool ReadEvents(std::istream& in, VillageEvents& events) const;
    };
} // namespace Arcana
