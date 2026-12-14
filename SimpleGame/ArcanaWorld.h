#pragma once

#include "bp/native.hpp"
#include "LenaWorld.h"
#include <iosfwd>
#include <cstdint>
#include <memory>

namespace Arcana
{
    constexpr float BasicAttackDamage = 60.f;
    constexpr float PebbleManaCost = 2.f;
    constexpr float FireballManaCost = 10.f;
    constexpr float FireballDamage = 90.f;
    constexpr unsigned PebbleCapacity = 5;
    constexpr float ManaRecoveryDelay = 5.f;
    constexpr float ManaRecoveryRate = 2.f;
    constexpr float ManaRecoveryMaxRate = 10.f;
    constexpr float BeastManaGain = 5.f;
    constexpr float BoarManaLimit = 100.f;
    constexpr float WolfManaLimit = 120.f;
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

    enum class LostHouseStage
    {
        ArsenContact,
        ArsenLedger,
        KardinContact,
        CaravanBattle,
        CaravanLedger,
        ElysiaContact,
        MemorialInspect,
        MemorialBattle,
        MemorialLedger,
        BelheimContact,
        BelheimArchive,
        Complete
    };

    struct RecordSite
    {
        RenderPoint position;
        const wchar_t* name;
        const char* model;
    };

    const std::array<RecordSite, 7>& RecordSites();

    struct RecordEnemy
    {
        Actor::Id id = 0;
        unsigned generation = 0;
        bool defeated = false;
    };

    struct LostHouseProgress
    {
        LostHouseStage stage = LostHouseStage::ArsenContact;
        unsigned records = 0;
        std::vector<RecordEnemy> enemies;
    };

    enum class MiniQuestKind
    {
        Hunt,
        Letter,
        Parcel
    };

    enum class MiniQuestStatus
    {
        Offered,
        Active,
        Ready
    };

    struct MiniQuest
    {
        std::uint64_t id = 0;
        int village = 0;
        Actor::Id giver = 0, recipient = 0;
        MiniQuestKind kind = MiniQuestKind::Hunt;
        MiniQuestStatus status = MiniQuestStatus::Offered;
        unsigned count = 0, required = 3;
        float reward = 0;
        bool cargo = false;
    };

    struct MiniQuestBoard
    {
        std::uint64_t nextId = 1;
        std::uint32_t random = 0x4D515354u;
        float pulse = 0;
        std::array<float, 5> waiting{}, roll{};
        std::vector<MiniQuest> quests;
    };

    float MiniQuestChance(float waitingSeconds);

    struct Bleeding
    {
        Actor::Id source = 0;
        unsigned sourceGeneration = 0, victimGeneration = 0;
        float remaining = 6, tick = 0;
    };

    struct MageResources
    {
        unsigned pebbles = PebbleCapacity;
        float manaIdle = 0;
    };

    struct StoneSupply
    {
        RenderPoint position;
        bool boulder = false, existingVisual = false;
        int minimumStep = 0;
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
        LostHouseProgress lostHouse;
        MiniQuestBoard miniQuests;
        std::map<Actor::Id, Bleeding> bleeding;
        MageResources mage;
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
        const std::vector<StoneSupply>& StoneSupplies() const;
        void RegisterStone(RenderPoint position,
                           bool boulder = true,
                           bool existingVisual = true,
                           int minimumStep = 0);
        int NearbyStone() const;
        bool ReloadPebbles();
        void Hit(Lena::Person& attacker, Lena::Person& victim, bool direct = true);
        float MovementSpeed(const Lena::Person& person) const;
        float AttackDamage(const Lena::Person& person) const;
        float AttackCooldown(const Lena::Person& person) const;
        bool BleedingNow(Actor::Id id) const;
        void RestoreFauna();
        void Enrich(WorldMonitor::Snapshot& snapshot, bool statistics = true) const;
        std::wstring Objective() const;
        std::wstring QuestTitle() const;
        std::vector<std::wstring> QuestJournal() const;
        int QuestSite() const;
        RenderPoint RecordPosition(size_t site) const;
        RenderPoint QuestDestination() const;
        bool LostHouseEnemy(const Lena::Person& person) const;
        int MiniQuestMarker(const Lena::Person& person) const;
        size_t QuestPageCount() const;
        std::wstring QuestPageTitle(size_t page) const;
        std::vector<std::wstring> QuestPageJournal(size_t page) const;
        bool MiniQuestMapTarget(size_t page, RenderPoint& point) const;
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
        double pulse = 0;
        std::vector<Actor::Id> projectiles;
        std::vector<StoneSupply> stoneSupplies;
        void PrepareStones();
        void UpdateMana(float dt);
        bool LaunchProjectile(bool fireball, bool experiment = false);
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
        void AbsorbMana(const Lena::Person& source);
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
        void SetupLostHouse();
        bool LostHouseContact(const Lena::Person& person) const;
        bool DecideLostHouse(Lena::Person& person);
        bool InteractLostHouse();
        void UpdateLostHouse();
        void RecordDeath(const Lena::Person& victim);
        std::wstring LostHouseObjective() const;
        void WriteLostHouse(std::ostream& out) const;
        bool ReadLostHouse(std::istream& in, LostHouseProgress& result, int step) const;
        void UpdateMiniQuests(float dt);
        bool CreateMiniQuest(int village);
        bool InteractMiniQuest();
        void MiniQuestDeath(const Lena::Person& victim);
        bool MiniQuestDuty(const Lena::Person& person) const;
        bool DecideMiniQuest(Lena::Person& person);
        void CancelMiniQuest(const MiniQuest& quest);
        const MiniQuest* MiniQuestPage(size_t page) const;
        void WriteMiniQuests(std::ostream& out) const;
        bool ReadMiniQuests(std::istream& in, MiniQuestBoard& result) const;
        std::array<std::vector<Actor::Id>, 10> wolfPacks;
        std::array<RenderPoint, 10> packHomes{};
        void PreparePacks();
        RenderPoint PackPosition(int pack, int member) const;
        bool DecidePack(Lena::Person& person);
        void UpdateBleeding(float dt);
        void WriteFauna(std::ostream& out) const;
        bool ReadFauna(std::istream& in, std::map<Actor::Id, Bleeding>& result) const;
    };
} // namespace Arcana
