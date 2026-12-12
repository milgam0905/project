#include "stdafx.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "LenaWorld.h"
#include "ArcanaWorld.h"
#include "WorldGeometry.h"
#include <Windows.h>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>

bool Lena::World::SelfTest()
{
    int failed = 0;
    auto check = [&](bool condition, const char* name)
    {
        std::cout << "[LenaCheck] " << (condition ? "PASS " : "FAIL ") << name << '\n';
        failed += condition ? 0 : 1;
    };

    World world;
    check(world.Population(Species::Human) == 84 && world.Population(Species::Wolf) == 7 &&
              world.Population(Species::Deer) == 32 && world.people.size() == 128,
          "seed_population");
    for (auto id : world.people)
    {
        check(world.Walkable(world.Find(id)->Position()), "connected_spawn");
    }
    auto* lia = world.Find(world.liaId);
    auto* edwin = world.Find(world.edwinId);
    auto* darian = world.Find(world.darianId);
    auto* selin = world.Find(world.selinId);
    edwin->SetPosition({0, 3});
    darian->SetPosition({0, 3.5f});
    world.Damage(*darian, *edwin, 100);
    auto deathCount = world.facts.size();
    world.Damage(*darian, *edwin, 100);
    check(edwin->state.dead && world.Population(Species::Human) == 83 &&
              world.facts.size() == deathCount,
          "death_once");
    world.Observe(*lia);
    check(lia->state.known.empty(), "no_remote_death_knowledge");
    lia->SetPosition({0, 3});
    world.Observe(*lia);
    check(lia->state.report != 0 && lia->state.grief > 0, "local_witness_memory");
    world.SetAction(*lia, Action::Report);
    world.Act(*lia, .1f);
    double security = world.town.security;
    check(world.facts.back().reported, "report_requires_arrival");
    lia->state.report = world.facts.back().id;
    world.Act(*lia, .1f);
    check(world.town.security == security, "report_effect_once");

    Person* bandit = nullptr;
    Person* wolf = nullptr;
    Person* deer = nullptr;
    Person* merchant = nullptr;
    for (auto id : world.people)
    {
        auto* p = world.Find(id);
        if (p->role == Role::Bandit)
        {
            bandit = p;
        }
        if (p->role == Role::Merchant)
        {
            merchant = p;
        }
        if (p->species == Species::Wolf)
        {
            wolf = p;
        }
        if (p->species == Species::Deer)
        {
            deer = p;
        }
    }
    bandit->state.surrendered = true;
    world.Damage(*darian, *bandit, 100);
    check(!bandit->state.dead && bandit->state.health == 100, "accepted_surrender_blocks_attack");
    check(!world.CanKill(*darian, *lia), "human_kill_gate_closed");

    wolf->SetPosition({0, 3});
    deer->SetPosition({0, 3.5f});
    deer->state.health = 10;
    wolf->state.hunger = 80;
    world.SetAction(*wolf, Action::Hunt, deer->GetId());
    wolf->state.held = 3;
    check(world.CanKill(*wolf, *deer), "wolf_kill_gate");
    world.Damage(*wolf, *deer, 100, true);
    float food = deer->state.corpseFood;
    world.SetAction(*wolf, Action::Eat, deer->GetId());
    world.Act(*wolf, 1);
    check(deer->state.dead && deer->state.corpseFood < food && wolf->state.hunger < 80,
          "predation_transfers_finite_food");
    world.Act(*wolf, 100);
    check(deer->state.corpseFood == 0, "corpse_food_nonnegative");

    lia->state.health = 50;
    selin->SetPosition({0, 3.5f});
    float medicine = selin->state.medicine;
    world.SetAction(*selin, Action::Help, lia->GetId());
    world.Act(*selin, .1f);
    check(lia->state.health == 75 && selin->state.medicine == medicine - 1,
          "npc_heal_resource_cost");
    merchant->SetPosition({0, 3.5f});
    merchant->state.food = 1;
    lia->state.coins = 2;
    lia->state.food = 0;
    lia->state.cooldown = 0;
    float coins = merchant->state.coins;
    world.SetAction(*lia, Action::Trade, merchant->GetId());
    world.Act(*lia, .1f);
    check(lia->state.food == 1 && lia->state.coins == 0 && merchant->state.food == 0 &&
              merchant->state.coins == coins + 2,
          "npc_trade_conservation");

    world.Damage(world.Player(), *lia, 100);
    world.Choose(1);
    check(world.prologue == 0, "dead_lia_trust_disabled");
    world.Choose(2);
    world.Interact();
    check(world.prologue == 1 && world.waterClue, "dead_lia_story_fallback");

    wchar_t tempDirectory[MAX_PATH]{};
    wchar_t file[MAX_PATH]{};
    DWORD size = GetTempPathW(MAX_PATH, tempDirectory);
    if (size == 0 || size >= MAX_PATH || !GetTempFileNameW(tempDirectory, L"len", 0, file))
    {
        check(false, "temporary_save_path");
        return false;
    }
    check(world.Save(file), "save_snapshot");
    World restored;
    check(restored.Load(file), "load_snapshot");
    check(restored.Population(Species::Human) == world.Population(Species::Human) &&
              restored.Population(Species::Deer) == world.Population(Species::Deer) &&
              restored.facts.size() == world.facts.size() && restored.waterClue,
          "restore_deaths_facts_choices");
    double oldFood = restored.town.food;
    {
        std::ofstream invalid(file, std::ios::binary | std::ios::trunc);
        invalid << "LENA_SAVE_1\nnan broken";
    }
    check(!restored.Load(file) && restored.town.food == oldFood, "bad_save_atomic_rejection");
    DeleteFileW(file);
    DeleteFileW((std::wstring(file) + L".tmp").c_str());
    std::cout << "[LenaCheck] failures=" << failed << '\n';
    return failed == 0;
}

bool Lena::World::ArcanaSelfTest()
{
    int failed = 0;
    auto check = [&](bool condition, const char* name)
    {
        std::cout << "[ArcanaCheck] " << (condition ? "PASS " : "FAIL ") << name << '\n';
        failed += condition ? 0 : 1;
    };
    World world(true);
    check(world.houses.size() == static_cast<size_t>(Arcana::TotalResidents()),
          "variable_settlement_house_counts");
    const auto corners = Arcana::MapCorners();
    const auto topLeft = WorldGeometry::Project(corners[0]);
    const auto topRight = WorldGeometry::Project(corners[1]);
    const auto bottomRight = WorldGeometry::Project(corners[2]);
    const auto bottomLeft = WorldGeometry::Project(corners[3]);
    check(topLeft.x == bottomLeft.x && topRight.x == bottomRight.x && topLeft.y == topRight.y &&
              bottomLeft.y == bottomRight.y && !world.InBounds({150, 150}) &&
              !world.Walkable({0, 0}),
          "screen_square_boundary_and_solid_castle");
    check(Distance(world.Player().Position(), Arcana::BurnedHouse) < .001f &&
              world.arcana->Location(world.Player().Position()) < 0 &&
              world.arcana->Location(world.Player().Position(), 1e9f) == Arcana::StartingVillage &&
              Arcana::VillageClearance(world.Player().Position()) >= 6 &&
              Arcana::VillageClearance(world.Player().Position()) <= 14 &&
              world.Walkable(world.Player().Position()),
          "story_starts_at_burned_house_outside_north_village");
    check(Distance(Arcana::Roads().back().start, Arcana::BurnedHouse) < .001f &&
              Distance(Arcana::Roads().back().end, Arcana::StartingVillageEntrance) < .001f,
          "burned_house_path_joins_existing_village_entrance");
    bool lordAtCastle = false;
    for (auto id : world.people)
    {
        const auto* p = world.Find(id);
        if (p->key == "arcana:belheim:lord")
        {
            lordAtCastle = p->settlement == 0 && p->household == 0 && world.Walkable(p->home);
        }
    }
    check(lordAtCastle, "noble_lord_has_castle_household");
    std::set<int> occupiedHomes;
    bool accessibleHomes = true;
    for (auto id : world.people)
    {
        const auto* p = world.Find(id);
        if (p->species == Species::Human && p->role != Role::Player)
        {
            accessibleHomes = accessibleHomes && p->household >= 0 &&
                              p->household >= Arcana::HouseOffset(p->settlement) &&
                              p->household < Arcana::HouseOffset(p->settlement + 1) &&
                              world.Walkable(p->home) && occupiedHomes.insert(p->household).second;
        }
    }
    check(accessibleHomes && occupiedHomes.size() == static_cast<size_t>(Arcana::TotalResidents()),
          "unique_connected_resident_doorways");
    {
        RenderPoint logical{};
        check(WorldGeometry::LogicalCursor({640, 400}, 1280, 800, 2560, 1600, logical) &&
                  std::abs(logical.x - 640) < .001f && std::abs(logical.y - 400) < .001f,
              "high_dpi_cursor_matches_logical_viewport");
        check(WorldGeometry::LogicalCursor({800, 450}, 1600, 900, 1600, 900, logical) &&
                  std::abs(logical.x - 640) < .001f && std::abs(logical.y - 400) < .001f &&
                  !WorldGeometry::LogicalCursor({10, 450}, 1600, 900, 1600, 900, logical),
              "cursor_letterbox_is_not_pickable");

        World combat(true);
        Person* neutral = nullptr;
        Person* attacker = nullptr;
        Person* monster = nullptr;
        for (auto id : combat.people)
        {
            auto* p = combat.Find(id);
            if (p->role != Role::Player)
            {
                p->SetActive(false);
            }
            if (p->key == "thomas_01")
            {
                neutral = p;
            }
            if (p->key == "ella_01")
            {
                attacker = p;
            }
            if (p->key == "beast_01")
            {
                monster = p;
            }
        }
        if (!neutral || !attacker || !monster)
        {
            check(false, "targeting_test_actors_exist");
            return false;
        }
        const auto origin = combat.canal;
        combat.Player().SetPosition(origin);
        combat.Player().state.manaMax = 100;
        combat.Player().state.manaCurrent = 100;
        neutral->SetActive(true);
        neutral->SetPosition({origin.x + 1, origin.y + 1});
        neutral->role = Role::Bandit;
        neutral->state.action = Action::Idle;
        neutral->state.target = 0;
        neutral->state.health = 100;
        attacker->state.health = 100;
        attacker->SetPosition({origin.x + 2, origin.y + 2});
        monster->SetPosition({origin.x + 1, origin.y - 1});
        combat.arcana->moveDirection = {.7071068f, .7071068f};
        auto shoot = [&]
        {
            combat.Player().state.cooldown = 0;
            combat.arcana->Attack();
            combat.arcana->Update(1.3f);
        };
        const float neutralHealth = neutral->state.health;
        shoot();
        check(neutral->state.health == neutralHealth, "unselected_nonhostile_bandit_ignores_orbs");
        combat.Player().state.cooldown = 0;
        const float manaBefore = combat.Player().state.manaCurrent;
        combat.arcana->Cast();
        check(neutral->state.health == neutralHealth &&
                  combat.Player().state.manaCurrent == manaBefore,
              "flame_does_not_auto_attack_neutral_npc");

        combat.arcana->SelectTarget(neutral->GetId());
        shoot();
        check(neutral->state.health == neutralHealth - Arcana::BasicAttackDamage,
              "explicit_selection_allows_neutral_npc_attack");
        neutral->state.health = neutralHealth;
        combat.arcana->SelectTarget(0);
        combat.Player().state.cooldown = 0;
        combat.arcana->Attack();
        combat.arcana->SelectTarget(neutral->GetId());
        combat.arcana->Update(1.3f);
        check(neutral->state.health == neutralHealth,
              "selection_does_not_authorize_already_flying_orb");
        combat.Player().state.cooldown = 0;
        combat.arcana->Attack();
        combat.arcana->SelectTarget(0);
        combat.arcana->Update(1.3f);
        check(neutral->state.health == neutralHealth - Arcana::BasicAttackDamage,
              "launched_orb_retains_only_its_original_explicit_target");
        neutral->state.health = neutralHealth;

        attacker->SetActive(true);
        attacker->state.action = Action::Attack;
        attacker->state.target = combat.playerId;
        monster->SetActive(true);
        const float attackerHealth = attacker->state.health;
        shoot();
        check(attacker->state.health == attackerHealth - Arcana::BasicAttackDamage &&
                  neutral->state.health == neutralHealth,
              "player_attacker_precedes_closer_monster_and_neutral_bystander");
        attacker->state.health = attackerHealth;
        attacker->state.action = Action::Rest;
        attacker->state.target = 0;
        combat.Player().state.aggressor = attacker->GetId();
        combat.Player().state.threatSeconds = 10;
        shoot();
        check(attacker->state.health == attackerHealth - Arcana::BasicAttackDamage,
              "recent_player_aggressor_remains_retaliation_target");

        combat.arcana->SelectTarget(neutral->GetId());
        neutral->SetPosition(Arcana::Villages()[1].center);
        combat.Player().state.cooldown = 0;
        combat.arcana->Attack();
        check(combat.Player().state.cooldown == 0 && combat.arcana->attackSeconds == 0,
              "out_of_range_selection_does_not_redirect_attack");
        neutral->SetPosition({origin.x + 1, origin.y + 1});
        combat.arcana->Cast();
        check(neutral->state.health == neutralHealth - 40 &&
                  combat.Player().state.manaCurrent < manaBefore,
              "explicit_selection_applies_to_flame_spell");
        neutral->state.health = neutralHealth;
        combat.arcana->SelectTarget(neutral->GetId());
        neutral->indoors = true;
        neutral->SetVisible(false);
        combat.arcana->Update(.01f);
        neutral->indoors = false;
        neutral->SetVisible(true);
        check(combat.arcana->SelectedTarget() == 0, "indoor_transition_clears_selection");
        combat.arcana->SelectTarget(neutral->GetId());
        neutral->state.dead = true;
        check(combat.arcana->SelectedTarget() == 0, "dead_target_is_not_selected");
        neutral->state.dead = false;
        combat.arcana->SelectTarget(combat.playerId);
        check(combat.arcana->SelectedTarget() == 0, "player_cannot_select_self_for_attack");
    }
    world.messages.clear();
    world.Log(L"simulation", MessageKind::Simulation);
    check(world.messages.empty(), "simulation_messages_do_not_cover_gameplay");
    world.Log(L"dialogue", MessageKind::Dialogue);
    const auto messageCreated = world.messages.front().created;
    world.Log(L"dialogue", MessageKind::Dialogue);
    check(world.messages.size() == 1 && world.messages.front().created == messageCreated,
          "duplicate_message_does_not_extend_lifetime");
    world.ExpireMessages(messageCreated + std::chrono::milliseconds(4999));
    check(world.messages.size() == 1, "notification_survives_until_five_seconds");
    world.ExpireMessages(messageCreated + std::chrono::seconds(5));
    check(world.messages.empty(), "notification_expires_at_five_seconds");
    world.Log(L"first", MessageKind::Item);
    world.Log(L"second", MessageKind::Quest);
    world.Log(L"third", MessageKind::Dialogue);
    world.Log(L"fourth", MessageKind::Notice);
    check(world.messages.size() == 3 && world.messages.front().text == L"second",
          "notification_queue_keeps_latest_three");
    world.messages.clear();
    const auto originalPosition = world.Player().Position();
    Person* housingResident = nullptr;
    for (auto id : world.people)
    {
        auto* p = world.Find(id);
        if (p->role == Role::Resident && p->settlement == 0 && p->household >= 0 &&
            p->key.compare(0, 7, "arcana:") == 0)
        {
            housingResident = p;
            break;
        }
    }
    if (!housingResident)
    {
        check(false, "housing_test_resident_exists");
        return false;
    }
    const auto beforeHousing = housingResident->state;
    const auto beforeHousingPosition = housingResident->Position();
    world.SetAction(*housingResident, Action::Idle);
    housingResident->SetPosition(housingResident->home);
    housingResident->state.threatSeconds = 0;
    world.arcana->ManageHousing(*housingResident, 1.f / 60);
    check(housingResident->indoors && !housingResident->IsVisible() && housingResident->IsActive(),
          "idle_resident_enters_home_without_disabling_ai");
    world.RebuildIndex();
    const auto outdoors = world.Nearby(housingResident->home, 2);
    check(std::find(outdoors.begin(), outdoors.end(), housingResident->GetId()) == outdoors.end(),
          "indoor_resident_excluded_from_outdoor_interactions");
    const float indoorHealth = housingResident->state.health;
    world.Damage(world.Player(), *housingResident, 10);
    check(housingResident->state.health == indoorHealth, "cannot_attack_resident_through_house");
    world.Player().SetPosition(housingResident->home);
    check(world.arcana->CallResident() && !housingResident->indoors && housingResident->IsVisible(),
          "door_interaction_calls_resident_outside");
    housingResident->outdoorVisitSeconds = 0;
    housingResident->state = beforeHousing;
    housingResident->SetPosition(beforeHousingPosition);
    housingResident->returningHome = false;
    world.Player().SetPosition(originalPosition);
    world.RebuildIndex();
    for (float dt : {1.f / 60, 1.f / 120})
    {
        for (RenderPoint input : {RenderPoint{-1, 0},
                                  RenderPoint{1, 0},
                                  RenderPoint{0, -1},
                                  RenderPoint{0, 1},
                                  RenderPoint{-1, -1},
                                  RenderPoint{1, -1},
                                  RenderPoint{-1, 1},
                                  RenderPoint{1, 1}})
        {
            const auto start = world.Safe(world.square);
            world.Player().SetPosition(start);
            const float length = std::hypot(input.x, input.y);
            RenderPoint screenStep{input.x / length * 170 * dt, input.y / length * 170 * dt};
            auto delta = WorldGeometry::UnprojectDelta(screenStep);
            bool moved = world.Move(world.Player(),
                                    {start.x + delta.x, start.y + delta.y},
                                    std::hypot(delta.x, delta.y));
            auto end = world.Player().Position();
            auto actual = WorldGeometry::Project({end.x - start.x, end.y - start.y});
            check(moved && std::abs(actual.x - screenStep.x) < .001f &&
                      std::abs(actual.y - screenStep.y) < .001f,
                  "screen_aligned_eight_direction_movement");
            const int expected = input.y > 0   ? (input.x > 0   ? 1
                                                  : input.x < 0 ? 7
                                                                : 0)
                                 : input.y < 0 ? (input.x > 0   ? 3
                                                  : input.x < 0 ? 5
                                                                : 4)
                                               : (input.x > 0 ? 2 : 6);
            check(WorldGeometry::FacingDirection(world.Player().visualDirection) == expected,
                  "sprite_facing_matches_screen_movement");
        }
    }
    world.Player().SetPosition(originalPosition);
    auto snapshot = world.Capture(false);
    check(world.Population(Species::Human) == Arcana::TotalResidents() &&
              world.Population(Species::Deer) == 28 &&
              world.people.size() == static_cast<size_t>(Arcana::TotalResidents() + 130) &&
              snapshot.settlements.size() == 5,
          "central_city_and_four_distinct_villages");
    int monsterCount = 0;
    for (const auto& entity : snapshot.entities)
    {
        monsterCount += entity.kind == "monster";
    }
    check(monsterCount == 100, "one_hundred_monsters_excludes_wildlife");
    std::array<int, 4> roadMonsters{};
    bool roadHabitatsConnected = true;
    for (auto id : world.people)
    {
        const auto* p = world.Find(id);
        int index = -1;
        if (p->key == "beast_01")
        {
            index = 0;
        }
        else if (p->key.compare(0, 15, "arcana:monster:") == 0)
        {
            index = std::stoi(p->key.substr(15));
        }
        if (index < 0 || index >= 16)
        {
            continue;
        }
        const auto& road = Arcana::Roads()[index / 4];
        const float dx = road.end.x - road.start.x, dy = road.end.y - road.start.y;
        const auto position = p->home;
        const float t = ((position.x - road.start.x) * dx + (position.y - road.start.y) * dy) /
                        (dx * dx + dy * dy);
        const RenderPoint onRoad{road.start.x + dx * t, road.start.y + dy * t};
        roadHabitatsConnected = roadHabitatsConnected && t > 0 && t < 1 &&
                                Distance(position, onRoad) < .01f && world.Walkable(position) &&
                                Arcana::VillageClearance(position) >= 3;
        ++roadMonsters[index / 4];
    }
    check(roadHabitatsConnected && std::all_of(roadMonsters.begin(),
                                               roadMonsters.end(),
                                               [](int count)
                                               {
                                                   return count == 4;
                                               }),
          "four_roaming_monsters_per_inter_village_road");
    int wildlifeNear = 0, wildlifeDeep = 0, creaturesAtOuterEdge = 0;
    std::array<bool, 4> forestQuadrants{};
    bool forestWandering = true, localWildlifeDrinking = true;
    for (auto id : world.people)
    {
        const auto* p = world.Find(id);
        if (!p || p->species == Species::Human)
        {
            continue;
        }
        const auto position = p->Position();
        const float distance = Arcana::VillageClearance(position);
        if (!p->beast)
        {
            wildlifeNear += distance < 15;
            wildlifeDeep += distance >= 35;
            localWildlifeDrinking =
                localWildlifeDrinking && Distance(world.arcana->DrinkingPoint(*p), position) < 2;
        }
        creaturesAtOuterEdge += std::abs(position.x) > 65 || std::abs(position.y) > 65;
        forestQuadrants[(position.x >= 0 ? 1 : 0) + (position.y >= 0 ? 2 : 0)] = true;
        for (float phase : {0.f, 1.f, 2.f, 3.f, 4.f, 5.f})
        {
            const auto destination = world.arcana->WanderPoint(*p, phase);
            forestWandering = forestWandering && world.Walkable(destination) &&
                              Arcana::VillageClearance(destination) >= 1;
        }
    }
    check(wildlifeNear <= 2 && wildlifeDeep > wildlifeNear,
          "wildlife_density_prefers_deep_forest_over_village_edges");
    check(creaturesAtOuterEdge > 20 && std::all_of(forestQuadrants.begin(),
                                                   forestQuadrants.end(),
                                                   [](bool present)
                                                   {
                                                       return present;
                                                   }),
          "forest_creatures_cover_outer_map_and_all_quadrants");
    check(forestWandering, "forest_wander_goals_are_connected_and_outside_villages");
    check(localWildlifeDrinking, "wildlife_does_not_return_to_village_wells");
    auto slice = world.Capture(false, 0, 16, false);
    check(slice.entities.size() == 16 && slice.settlements.empty(), "bounded_monitor_entity_slice");
    bool safeStart = true;
    for (auto id : world.people)
    {
        const auto* p = world.Find(id);
        if (p->beast)
        {
            safeStart = safeStart && Distance(p->Position(), world.canal) > 26 &&
                        world.arcana->Location(p->Position(), 14) < 0;
        }
    }
    check(safeStart, "monster_spawns_avoid_start_and_villages");
    for (size_t v = 0; v < snapshot.settlements.size(); ++v)
    {
        check(snapshot.settlements[v].metrics.at("population") == Arcana::Villages()[v].population,
              "configured_settlement_population");
    }
    for (const auto& road : Arcana::Roads())
    {
        auto start = road.start;
        auto goal = road.end;
        world.Player().SetPosition(start);
        auto screen = WorldGeometry::Project({goal.x - start.x, goal.y - start.y});
        float seconds = std::hypot(screen.x, screen.y) / 170;
        int steps = static_cast<int>(std::ceil(seconds * 60));
        bool clear = true;
        for (int i = 1; i <= steps; ++i)
        {
            float t = static_cast<float>(i) / steps;
            RenderPoint target{start.x + (goal.x - start.x) * t, start.y + (goal.y - start.y) * t};
            clear = world.Move(world.Player(), target, 1) && clear;
        }
        check(clear && Distance(world.Player().Position(), goal) < .01f,
              "connected_castle_ring_and_village_roads");
    }
    world.Player().SetPosition(originalPosition);
    Person* beast = nullptr;
    Person* serdin = nullptr;
    for (auto id : world.people)
    {
        auto* p = world.Find(id);
        check(world.Walkable(p->Position()), "connected_spawn");
        if (p->key == "beast_01")
        {
            beast = p;
        }
        if (p->key == "serdin_01")
        {
            serdin = p;
        }
        if (p->profile == "herbivore")
        {
            world.Decide(*p);
            check(p->state.action != Action::Attack && p->state.action != Action::Kill,
                  "herbivore_profile_gate");
        }
    }
    check(beast && serdin, "required_seed_ids");
    if (!beast || !serdin)
    {
        return false;
    }
    world.Interact();
    world.Interact();
    world.Player().SetPosition(serdin->Position());
    world.Interact();
    world.Player().SetPosition(world.Safe(world.arcana->forge));
    world.Interact();
    world.Interact();
    float maximum = world.Player().state.manaMax;
    float current = world.Player().state.manaCurrent;
    world.arcana->Cast();
    check(world.arcana->State().step == 6 && world.arcana->State().combustion &&
              world.Player().state.manaMax == maximum && world.Player().state.manaCurrent < current,
          "knowledge_changes_efficiency_not_capacity");
    world.Player().SetPosition(world.Safe(world.arcana->outpost));
    world.Interact();
    check(world.arcana->State().step == 7, "opening_quest_sequence");

    world.Damage(world.Player(), *beast, Arcana::BasicAttackDamage);
    world.Damage(world.Player(), *beast, Arcana::BasicAttackDamage);
    world.SetAction(*beast, Action::Rest);
    world.Act(*beast, .55f);
    check(!beast->state.dead && beast->state.health == 60,
          "two_orb_hits_and_no_combat_regeneration");
    world.Damage(world.Player(), *beast, Arcana::BasicAttackDamage);
    check(beast->state.dead, "third_orb_hit_defeats_basic_monster");
    world.Player().SetPosition(beast->Position());
    world.RebuildIndex();
    current = world.Player().state.manaCurrent;
    world.Interact();
    float grown = world.Player().state.manaMax;
    check(beast->state.dead && beast->state.absorbed && grown > maximum &&
              world.Player().state.manaCurrent == current,
          "credited_beast_capacity_only");
    world.Interact();
    check(world.Player().state.manaMax == grown, "absorption_not_repeatable");

    Person* listener = nullptr;
    Person* resident = nullptr;
    for (auto id : world.people)
    {
        auto* p = world.Find(id);
        if (p->settlement == 1 && !p->courier)
        {
            listener = p;
        }
        if (p->settlement == 2 && !p->courier)
        {
            resident = p;
        }
    }
    if (!listener || !resident)
    {
        check(false, "rumor_and_permanent_death_test_actors");
        return false;
    }
    auto rumor = world.facts.back().id;
    serdin->state.known.insert(rumor);
    auto serdinStart = serdin->Position();
    serdin->SetPosition(Arcana::Roads()[0].start);
    listener->SetPosition(Arcana::Villages()[1].center);
    world.arcana->Share(*serdin, *listener);
    check(!listener->state.known.count(rumor), "rumor_cannot_cross_villages_remotely");
    for (int i = 0; i < 4000 && Distance(serdin->Position(), listener->Position()) >= 1; ++i)
    {
        world.Move(*serdin, listener->Position(), 2.4f / 60);
    }
    world.arcana->Share(*serdin, *listener);
    check(listener->state.known.count(rumor) != 0, "rumor_arrives_after_physical_travel");
    serdin->SetPosition(serdinStart);
    auto previousSpawn = beast->Position();
    world.Damage(world.Player(), *resident, 1000);
    world.Player().SetPosition(originalPosition);
    world.minutes += .1;
    world.arcana->Update(1.f / 60);
    check(!beast->state.dead && beast->state.generation == 1 &&
              Distance(beast->Position(), previousSpawn) >= 12 &&
              Distance(beast->Position(), world.Player().Position()) >= 12,
          "new_monster_generation_respawns_elsewhere");
    const auto& patrolRoad = Arcana::Roads()[0];
    const float roadX = patrolRoad.end.x - patrolRoad.start.x;
    const float roadY = patrolRoad.end.y - patrolRoad.start.y;
    const auto respawn = beast->Position();
    check(std::abs((respawn.x - patrolRoad.start.x) * roadY -
                   (respawn.y - patrolRoad.start.y) * roadX) /
                  Distance(patrolRoad.start, patrolRoad.end) <
              .01f,
          "road_patrol_respawns_in_its_original_corridor");
    check(resident->state.dead, "npc_death_does_not_respawn");
    auto unabsorbedDeath = beast->Position();
    world.Damage(world.Player(), *beast, 1000);
    world.minutes += .1;
    world.arcana->Update(1.f / 60);
    check(beast->state.generation == 2 && !world.arcana->State().remnants.empty() &&
              Distance(world.arcana->State().remnants.front().position, unabsorbedDeath) < .01f,
          "respawn_preserves_unabsorbed_mana_at_death_site");
    auto mood = world.Capture(false);
    check(mood.settlements.size() == 5 && mood.settlements[2].metrics.at("resident_deaths") == 1 &&
              mood.settlements[2].metrics.count("mood_calm") == 1,
          "per_village_death_and_mood_statistics");

    wchar_t directory[MAX_PATH]{};
    wchar_t file[MAX_PATH]{};
    DWORD length = GetTempPathW(MAX_PATH, directory);
    if (!length || length >= MAX_PATH || !GetTempFileNameW(directory, L"arc", 0, file))
    {
        check(false, "temporary_save_path");
        return false;
    }
    world.SetAction(*housingResident, Action::Idle);
    housingResident->state.threatSeconds = 0;
    housingResident->SetPosition(housingResident->home);
    world.arcana->ManageHousing(*housingResident, 1.f / 60);
    check(world.Save(file), "save_arcana_snapshot");
    World restored(true);
    check(restored.Load(file), "restore_arcana_snapshot");
    const auto* indoorResident = restored.Find(housingResident->GetId());
    check(indoorResident && indoorResident->indoors && !indoorResident->IsVisible() &&
              indoorResident->IsActive(),
          "restore_indoor_resident_state");
    check(restored.arcana->State().step == 7 && restored.arcana->State().boarKills == 1 &&
              restored.Player().state.manaMax == grown,
          "restore_quests_growth_and_deaths");
    restored.Interact();
    check(restored.Player().state.manaMax == grown, "reload_does_not_duplicate_absorption");
    check(!restored.arcana->State().remnants.empty(), "restore_unabsorbed_remnant");
    if (!restored.arcana->State().remnants.empty())
    {
        restored.Player().SetPosition(restored.arcana->State().remnants.front().position);
        restored.Interact();
        check(restored.Player().state.manaMax > grown && restored.arcana->State().remnants.empty(),
              "restored_remnant_absorbs_exactly_once");
    }
    World legacy;
    check(!legacy.Load(file), "legacy_save_isolation");

    // v4 is a new topology and population, so old layouts must fail atomically.
    const auto playerPosition = world.Player().Position();
    world.Player().SetPosition(world.houses[6]);
    check(world.Save(file), "write_blocked_position_fixture");
    world.Player().SetPosition(playerPosition);
    const auto unchangedPosition = restored.Player().Position();
    check(!restored.Load(file) && Distance(restored.Player().Position(), unchangedPosition) < .001f,
          "v4_rejects_blocked_position_atomically");
    check(world.Save(file), "write_v4_layout_fixture");
    std::string saveContents;
    {
        std::ifstream input(file, std::ios::binary);
        saveContents.assign(std::istreambuf_iterator<char>(input),
                            std::istreambuf_iterator<char>());
    }
    for (const char* header : {"ARCANA_SAVE_3", "ARCANA_SAVE_2"})
    {
        auto oldLayout = saveContents;
        oldLayout.replace(0, std::string("ARCANA_SAVE_4").size(), header);
        {
            std::ofstream output(file, std::ios::binary | std::ios::trunc);
            output << oldLayout;
        }
        check(!restored.Load(file) &&
                  Distance(restored.Player().Position(), unchangedPosition) < .001f,
              "old_layout_does_not_change_v4_world");
    }
    const auto housingTag = saveContents.find("ARCANA_HOUSING_1");
    if (housingTag != std::string::npos)
    {
        saveContents.erase(housingTag);
        {
            std::ofstream output(file, std::ios::binary | std::ios::trunc);
            output << saveContents;
        }
        check(!restored.Load(file), "v4_requires_housing_extension");
    }
    Person* migratingWildlife = nullptr;
    for (auto id : world.people)
    {
        auto* p = world.Find(id);
        if (p->species == Species::Deer && !p->state.dead)
        {
            migratingWildlife = p;
            break;
        }
    }
    if (migratingWildlife)
    {
        const auto oldHabitat =
            world.Safe(Distance(migratingWildlife->home, {-25, 12}) < 5 ? RenderPoint{-19, 15}
                                                                        : RenderPoint{-25, 12});
        migratingWildlife->SetPosition(oldHabitat);
        migratingWildlife->state.habitat = oldHabitat;
        migratingWildlife->state.action = Action::Wander;
        check(world.Save(file) && restored.Load(file), "restore_old_wildlife_habitat_save");
        const auto* migrated = restored.Find(migratingWildlife->GetId());
        check(migrated && !migrated->state.dead &&
                  Distance(migrated->Position(), oldHabitat) < .001f &&
                  Distance(migrated->home, oldHabitat) > 1 &&
                  Distance(migrated->state.habitat, migrated->home) < .001f,
              "old_wildlife_save_migrates_home_without_teleport_or_resurrection");
    }
    DeleteFileW(file);
    DeleteFileW((std::wstring(file) + L".tmp").c_str());
    check(ArcanaEventSelfTest(), "village_event_regressions");
    std::cout << "[ArcanaCheck] failures=" << failed << '\n';
    return failed == 0;
}

bool Lena::World::ArcanaEventSelfTest()
{
    int failed = 0;
    auto check = [&](bool condition, const char* name)
    {
        std::cout << "[ArcanaEventCheck] " << (condition ? "PASS " : "FAIL ") << name << '\n';
        failed += condition ? 0 : 1;
    };
    using Arcana::EventAssignment;
    using Arcana::EventDuty;
    // Exercise automatic scheduling as well as the deterministic scenarios below.
    World scheduled(true);
    const auto originalCount = scheduled.people.size();
    auto schedule = scheduled.arcana->State();
    schedule.events.nextRaid = 600;
    schedule.events.nextHunt.fill(0);
    scheduled.arcana->Restore(schedule);
    for (int village = 0; village < 5; ++village)
    {
        scheduled.arcana->Town(village).food = 0;
    }
    scheduled.arcana->Update(1);
    std::set<Actor::Id> reservedPrey;
    bool uniquePrey = true;
    for (const auto& pair : scheduled.arcana->State().events.assignments)
    {
        if (pair.second.duty == EventDuty::Hunter)
        {
            uniquePrey = reservedPrey.insert(pair.second.target).second && uniquePrey;
        }
    }
    check(!reservedPrey.empty() && uniquePrey, "food_shortage_schedules_distinct_wildlife_hunts");
    schedule = scheduled.arcana->State();
    schedule.events.nextRaid = 0;
    schedule.events.nextHunt.fill(600);
    scheduled.arcana->Restore(schedule);
    scheduled.arcana->Update(1);
    int packSize = 0;
    for (const auto& pair : scheduled.arcana->State().events.assignments)
    {
        packSize += pair.second.duty == EventDuty::Raider;
    }
    check(scheduled.arcana->State().events.raidVillage >= 0 && packSize >= 6 && packSize <= 10 &&
              scheduled.people.size() == originalCount,
          "periodic_raid_recruits_existing_monster_pack");
    World world(true);
    std::vector<Person*> beasts;
    Person* guard = nullptr;
    Person* prey = nullptr;
    Person* hunter = nullptr;
    for (auto id : world.people)
    {
        auto* p = world.Find(id);
        if (p->beast)
        {
            beasts.push_back(p);
        }
        if (p->settlement == 0 && p->role == Role::Guard)
        {
            guard = p;
        }
        if (p->species == Species::Deer)
        {
            prey = p;
        }
        if (p->settlement == 0 && p->role == Role::Resident && p->key.compare(0, 7, "arcana:") == 0)
        {
            hunter = p;
        }
    }
    if (!guard || !prey || !hunter || beasts.size() < 10)
    {
        check(false, "event_fixture_actors");
        return false;
    }
    // Keep this scenario intentionally outnumbered even when the city gains more guards.
    for (auto id : world.people)
    {
        auto* p = world.Find(id);
        if (p != guard && p->settlement == 0 && p->role == Role::Guard)
        {
            p->state.surrendered = true;
        }
    }
    auto state = world.arcana->State();
    auto& events = state.events;
    events.raidVillage = 0;
    events.raidRemaining = 240;
    events.assemblyRemaining = 0;
    events.alarm = true;
    events.rally = world.Safe({10, 3});
    events.nextHunt.fill(600);
    for (size_t i = 0; i < 10; ++i)
    {
        EventAssignment assignment;
        assignment.duty = EventDuty::Raider;
        assignment.generation = beasts[i]->state.generation;
        events.assignments[beasts[i]->GetId()] = assignment;
        beasts[i]->SetPosition(world.Safe({10.f + static_cast<float>(i % 3), 3.f}));
    }
    world.arcana->Restore(state);
    world.RebuildIndex();
    world.arcana->Update(1);
    const auto& active = world.arcana->State().events;
    check(active.assignments.count(guard->GetId()) &&
              active.assignments.at(guard->GetId()).duty == EventDuty::Defender,
          "alarm_mobilizes_local_guards");
    Person* sheltered = nullptr;
    Person* messenger = nullptr;
    int donor = -1;
    for (const auto& pair : active.assignments)
    {
        if (pair.second.duty == EventDuty::Shelter)
        {
            sheltered = world.Find(pair.first);
        }
        if (pair.second.duty == EventDuty::Messenger)
        {
            messenger = world.Find(pair.first);
            donor = pair.second.village;
        }
    }
    check(sheltered != nullptr, "alarm_assigns_civilian_shelter");
    if (sheltered)
    {
        sheltered->SetPosition(sheltered->home);
        world.arcana->Decide(*sheltered);
        world.Act(*sheltered, .1f);
        check(sheltered->indoors && !sheltered->IsVisible(), "civilian_hides_inside_own_house");
        sheltered->state.threatSeconds = 10;
        sheltered->state.aggressor = beasts.front()->GetId();
        world.arcana->Decide(*sheltered);
        world.Act(*sheltered, .1f);
        check(sheltered->indoors, "alarm_keeps_threatened_resident_indoors");
    }
    check(messenger != nullptr && donor >= 0, "outnumbered_defenders_send_messenger");
    if (messenger)
    {
        auto supportCount = [&]()
        {
            int count = 0;
            for (const auto& pair : world.arcana->State().events.assignments)
            {
                const auto* p = world.Find(pair.first);
                count += pair.second.duty == EventDuty::Defender && p->settlement == donor;
            }
            return count;
        };
        check(supportCount() == 0, "no_reinforcements_before_message_arrival");
        messenger->SetPosition(Arcana::Villages()[donor].center);
        auto* recipient = world.arcana->LocalGuard(*messenger);
        check(recipient != nullptr, "donor_has_local_recipient");
        if (recipient)
        {
            messenger->indoors = false;
            messenger->SetVisible(true);
            messenger->SetPosition(recipient->Position());
            world.arcana->Update(1);
            check(supportCount() > 0 && supportCount() <= 2,
                  "physical_message_dispatches_bounded_reinforcements");
            check(world.arcana->State().events.assignments.at(messenger->GetId()).duty ==
                      EventDuty::Returning,
                  "messenger_returns_after_delivery");
        }
    }
    guard->SetPosition(beasts.front()->Position());
    guard->state.cooldown = 0;
    world.RebuildIndex();
    world.arcana->Decide(*guard);
    auto* combatTarget = world.Find(guard->state.target);
    check(guard->state.action == Action::Attack && combatTarget && combatTarget->beast,
          "assembled_defender_engages_monsters");
    if (combatTarget)
    {
        const float before = combatTarget->state.health;
        world.Act(*guard, .01f);
        check(combatTarget->state.health < before, "event_combat_applies_real_damage");
    }
    wchar_t directory[MAX_PATH]{};
    wchar_t file[MAX_PATH]{};
    const DWORD length = GetTempPathW(MAX_PATH, directory);
    if (length && length < MAX_PATH && GetTempFileNameW(directory, L"evt", 0, file))
    {
        check(world.Save(file), "save_active_raid_with_shelter_and_reinforcements");
        World restored(true);
        check(restored.Load(file) && restored.arcana->State().events.raidVillage == 0 &&
                  restored.arcana->State().events.assignments.size() ==
                      world.arcana->State().events.assignments.size(),
              "load_full_world_with_active_event");
        DeleteFileW(file);
        DeleteFileW((std::wstring(file) + L".tmp").c_str());
    }
    else
    {
        check(false, "temporary_event_save_path");
    }
    // World event serialization is independent of the native action scheduler.
    std::stringstream snapshot;
    world.arcana->Write(snapshot);
    Arcana::Progress loaded;
    check(world.arcana->Read(snapshot, loaded, world.minutes) && loaded.events.raidVillage == 0 &&
              loaded.events.assignments.size() == world.arcana->State().events.assignments.size(),
          "active_event_assignments_round_trip");
    std::string invalid = snapshot.str();
    const auto tag = invalid.find("ARCANA_EVENTS_1 0 ");
    if (tag != std::string::npos)
    {
        invalid.replace(tag, std::string("ARCANA_EVENTS_1 0 ").size(), "ARCANA_EVENTS_1 9 ");
        std::stringstream corrupt(invalid);
        Arcana::Progress rejected;
        check(!world.arcana->Read(corrupt, rejected, world.minutes),
              "invalid_event_village_rejected");
    }
    std::string legacy = snapshot.str();
    legacy.replace(legacy.find("ARCANA_PROGRESS_3"),
                   std::string("ARCANA_PROGRESS_3").size(),
                   "ARCANA_PROGRESS_2");
    const auto extension = legacy.find("ARCANA_EVENTS_1");
    legacy.erase(extension);
    std::stringstream oldSave(legacy);
    Arcana::Progress migrated;
    check(world.arcana->Read(oldSave, migrated, world.minutes) &&
              migrated.events.raidVillage == -1 && migrated.events.assignments.empty(),
          "pre_event_progress_remains_readable");
    ++beasts.front()->state.generation;
    world.arcana->Update(1);
    check(!world.arcana->State().events.assignments.count(beasts.front()->GetId()),
          "replacement_generation_does_not_inherit_raid_duty");
    for (size_t i = 0; i < 10; ++i)
    {
        beasts[i]->state.dead = true;
        beasts[i]->state.health = 0;
    }
    world.arcana->Update(1);
    check(world.arcana->State().events.raidVillage == -1 && !world.arcana->State().events.alarm,
          "defeated_pack_ends_alarm");
    // Clear remaining duties to isolate hunting, and suppress random event scheduling.
    state = world.arcana->State();
    state.events.assignments.clear();
    state.events.nextRaid = 600;
    state.events.nextHunt.fill(600);
    EventAssignment hunt;
    hunt.duty = EventDuty::Hunter;
    hunt.target = prey->GetId();
    hunt.targetGeneration = prey->state.generation;
    hunt.generation = hunter->state.generation;
    state.events.assignments[hunter->GetId()] = hunt;
    world.arcana->Restore(state);
    hunter->state.threatSeconds = 0;
    hunter->indoors = false;
    hunter->SetVisible(true);
    hunter->SetPosition(world.Safe({24, 4}));
    prey->SetPosition(hunter->Position());
    prey->state.health = 14;
    prey->state.dead = false;
    world.arcana->Decide(*hunter);
    world.Act(*hunter, .01f);
    check(prey->state.dead && prey->state.corpseFood == 24, "npc_hunt_kills_real_wildlife");
    const float foodBefore = hunter->state.food;
    const double stockBefore = world.town.food;
    world.arcana->Update(1);
    check(prey->state.corpseFood == 12 && hunter->state.food == foodBefore + 12 &&
              world.town.food == stockBefore,
          "harvest_transfers_finite_carcass_food_without_remote_delivery");
    hunter->SetPosition(Arcana::Market(0));
    world.arcana->Update(1);
    check(hunter->state.food == foodBefore && world.town.food == stockBefore + 12 &&
              !world.arcana->State().events.assignments.count(hunter->GetId()),
          "hunter_delivers_food_only_on_physical_return");
    world.arcana->Update(1);
    check(world.town.food == stockBefore + 12, "completed_hunt_cannot_duplicate_food");
    return failed == 0;
}
