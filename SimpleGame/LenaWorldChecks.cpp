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
            if (combat.arcana->State().mage.pebbles == 0)
            {
                const auto position = combat.Player().Position();
                combat.Player().SetPosition(combat.arcana->StoneSupplies().front().position);
                combat.arcana->ReloadPebbles();
                combat.Player().SetPosition(position);
            }
            combat.Player().state.cooldown = 0;
            combat.arcana->Attack();
            combat.arcana->Update(1.3f);
        };
        const float neutralHealth = neutral->state.health;
        shoot();
        check(neutral->state.health == neutralHealth,
              "unselected_nonhostile_bandit_ignores_pebbles");
        combat.Player().state.cooldown = 0;
        const float manaBefore = combat.Player().state.manaCurrent;
        combat.arcana->Cast();
        check(neutral->state.health == neutralHealth &&
                  combat.Player().state.manaCurrent == manaBefore,
              "unlearned_fireball_is_blocked_without_spending_mana");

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
              "selection_does_not_authorize_already_flying_pebble");
        combat.Player().state.cooldown = 0;
        combat.arcana->Attack();
        combat.arcana->SelectTarget(0);
        combat.arcana->Update(1.3f);
        check(neutral->state.health == neutralHealth - Arcana::BasicAttackDamage,
              "launched_pebble_retains_only_its_original_explicit_target");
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

        auto learned = combat.arcana->State();
        learned.step = 6;
        learned.combustion = true;
        learned.towns[0] = combat.town;
        combat.arcana->Restore(learned);
        combat.arcana->SelectTarget(neutral->GetId());
        neutral->SetPosition(Arcana::Villages()[1].center);
        combat.Player().state.cooldown = 0;
        combat.arcana->Attack();
        check(combat.Player().state.cooldown == 0 && combat.arcana->attackSeconds == 0,
              "out_of_range_selection_does_not_redirect_attack");
        neutral->SetPosition({origin.x + 1, origin.y + 1});
        combat.arcana->Cast();
        combat.arcana->Update(1.3f);
        check(neutral->state.health == neutralHealth - Arcana::FireballDamage &&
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
    world.Log(L"routine combat or resource update", MessageKind::Routine);
    check(world.messages.empty(), "routine_messages_do_not_cover_gameplay");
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
              world.Population(Species::Deer) == 14 && world.Population(Species::Goat) == 15 &&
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
          "combustion_unlocks_fireball_without_changing_mana_capacity");
    world.Player().SetPosition(world.Safe(world.arcana->outpost));
    world.Interact();
    check(world.arcana->State().step == 7, "opening_quest_sequence");

    world.Damage(world.Player(), *beast, Arcana::BasicAttackDamage);
    world.Damage(world.Player(), *beast, Arcana::BasicAttackDamage);
    world.SetAction(*beast, Action::Rest);
    world.Act(*beast, .55f);
    check(!beast->state.dead && beast->state.health == 60,
          "two_pebble_hits_and_no_combat_regeneration");
    world.Damage(world.Player(), *beast, Arcana::BasicAttackDamage);
    check(beast->state.dead, "third_pebble_hit_defeats_basic_monster");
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
    check(ArcanaLostHouseSelfTest(), "lost_house_act_two_regressions");
    check(ArcanaMiniQuestSelfTest(), "village_mini_quest_regressions");
    check(ArcanaFaunaSelfTest(), "fauna_pack_and_bleeding_regressions");
    check(ArcanaMageSelfTest(), "mage_ammunition_fireball_and_mana_regressions");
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
    legacy.replace(legacy.find("ARCANA_PROGRESS_7"),
                   std::string("ARCANA_PROGRESS_7").size(),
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

bool Lena::World::ArcanaLostHouseSelfTest()
{
    using Arcana::LostHouseStage;
    int failed = 0;
    auto check = [&](bool condition, const char* name)
    {
        std::cout << "[LostHouseCheck] " << (condition ? "PASS " : "FAIL ") << name << '\n';
        failed += condition ? 0 : 1;
    };
    World world(true);
    const auto population = world.people.size();
    auto progress = world.arcana->State();
    progress.step = 7;
    progress.combustion = true;
    progress.events.nextRaid = 600;
    progress.events.nextHunt.fill(600);
    world.arcana->Restore(progress);
    auto find = [&](const char* key) -> Person*
    {
        for (auto id : world.people)
        {
            auto* p = world.Find(id);
            if (p && p->key == key)
            {
                return p;
            }
        }
        return nullptr;
    };
    auto visit = [&](size_t site)
    {
        world.Player().SetPosition(world.arcana->RecordPosition(site));
        world.Interact();
    };
    auto talk = [&](const char* key, size_t site)
    {
        auto* p = find(key);
        if (!p)
        {
            check(false, "required_record_contact");
            return;
        }
        p->indoors = false;
        p->SetVisible(true);
        p->SetPosition(world.arcana->RecordPosition(site));
        world.Player().SetPosition(p->Position());
        world.Interact();
    };
    bool accessible = true;
    for (size_t site = 0; site < Arcana::RecordSites().size(); ++site)
    {
        accessible = accessible && world.Walkable(world.arcana->RecordPosition(site));
    }
    check(accessible && world.arcana->QuestSite() == 0, "act_two_starts_at_connected_arsen_site");
    visit(6);
    check(world.arcana->State().lostHouse.stage == LostHouseStage::ArsenContact &&
              world.arcana->State().lostHouse.records == 0,
          "central_archive_cannot_skip_village_records");
    auto* remi = find("arcana:arsen:resident:4");
    if (!remi)
    {
        check(false, "arsen_contact_exists");
        return false;
    }
    remi->indoors = false;
    world.Damage(world.Player(), *remi, 1000);
    visit(0);
    check(remi->state.dead && world.arcana->State().lostHouse.stage == LostHouseStage::ArsenLedger,
          "dead_contact_leaves_physical_note_without_resurrection");
    visit(0);
    visit(0);
    check(world.arcana->State().lostHouse.records == 1 &&
              world.arcana->State().lostHouse.stage == LostHouseStage::KardinContact,
          "arsen_record_collected_once_before_kardin");
    if (auto* contact = find("arcana:kardin:resident:4"))
    {
        contact->indoors = true;
        contact->SetVisible(false);
        contact->SetPosition(contact->home);
        world.Decide(*contact);
        world.arcana->ManageHousing(*contact, 1.f / 60);
        check(!contact->indoors && contact->state.action == Action::Work &&
                  Distance(contact->Position(), contact->home) < .001f,
              "active_record_contact_leaves_home_without_teleport");
    }
    talk("arcana:kardin:resident:4", 1);
    visit(2);
    check(world.arcana->State().lostHouse.stage == LostHouseStage::CaravanBattle &&
              world.arcana->State().lostHouse.records == 1,
          "caravan_record_is_locked_by_combat");
    std::map<Actor::Id, RenderPoint> before;
    for (auto id : world.people)
    {
        before[id] = world.Find(id)->Position();
    }
    world.arcana->Update(1);
    auto enemies = world.arcana->State().lostHouse.enemies;
    bool noTeleport = world.people.size() == population && enemies.size() == 3;
    for (const auto& enemy : enemies)
    {
        noTeleport =
            noTeleport && Distance(before.at(enemy.id), world.Find(enemy.id)->Position()) < .001f;
    }
    check(noTeleport, "encounter_recruits_three_existing_actors_without_teleport");
    if (enemies.size() != 3)
    {
        return false;
    }
    for (auto id : world.people)
    {
        auto* p = world.Find(id);
        if (p->beast && std::none_of(enemies.begin(),
                                     enemies.end(),
                                     [&](const Arcana::RecordEnemy& enemy)
                                     {
                                         return enemy.id == id;
                                     }))
        {
            world.Damage(world.Player(), *p, 1000);
            break;
        }
    }
    check(std::none_of(world.arcana->State().lostHouse.enemies.begin(),
                       world.arcana->State().lostHouse.enemies.end(),
                       [](const Arcana::RecordEnemy& enemy)
                       {
                           return enemy.defeated;
                       }),
          "unrelated_monster_death_does_not_advance_encounter");
    world.Damage(world.Player(), *world.Find(enemies[0].id), 1000);
    const auto journal = world.arcana->QuestJournal();
    check(world.arcana->State().lostHouse.enemies[0].defeated &&
              world.arcana->State().lostHouse.stage == LostHouseStage::CaravanBattle &&
              world.arcana->Objective().find(L"1/3") != std::wstring::npos && journal.size() >= 6,
          "journal_reports_records_and_partial_combat_progress");

    wchar_t directory[MAX_PATH]{}, file[MAX_PATH]{};
    const auto length = GetTempPathW(MAX_PATH, directory);
    if (!length || length >= MAX_PATH || !GetTempFileNameW(directory, L"a2q", 0, file))
    {
        check(false, "temporary_act_two_save_path");
        return false;
    }
    check(world.Save(file), "save_mid_encounter");
    World loaded(true);
    check(loaded.Load(file) &&
              loaded.arcana->State().lostHouse.stage == LostHouseStage::CaravanBattle &&
              loaded.arcana->State().lostHouse.enemies.size() == 3 &&
              loaded.arcana->State().lostHouse.enemies[0].defeated,
          "load_preserves_record_and_generation_bound_combat_progress");
    std::string saved;
    {
        std::ifstream input(file, std::ios::binary);
        saved.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    }
    const auto extension = saved.find("ARCANA_LOST_HOUSE_1");
    const auto firstEnemy = saved.find('\n', extension) + 1;
    if (extension != std::string::npos && firstEnemy < saved.size())
    {
        auto corrupt = saved;
        const auto lineEnd = corrupt.find('\n', firstEnemy);
        corrupt.replace(firstEnemy, lineEnd - firstEnemy, std::to_string(enemies[0].id) + " 999 1");
        {
            std::ofstream output(file, std::ios::binary | std::ios::trunc);
            output << corrupt;
        }
        const auto unchanged = loaded.Player().Position();
        check(!loaded.Load(file) && Distance(loaded.Player().Position(), unchanged) < .001f &&
                  loaded.arcana->State().lostHouse.enemies.size() == 3 &&
                  loaded.arcana->State().lostHouse.enemies[0].generation == enemies[0].generation,
              "invalid_quest_enemy_generation_rejected_atomically");
    }
    for (size_t i = 1; i < enemies.size(); ++i)
    {
        auto* helper = i == 2 ? find("leon_01") : nullptr;
        if (helper && !helper->state.dead)
        {
            helper->indoors = false;
            helper->SetVisible(true);
            world.Damage(*helper, *world.Find(enemies[i].id), 1000);
        }
        else
        {
            world.Damage(world.Player(), *world.Find(enemies[i].id), 1000);
        }
    }
    check(world.arcana->State().lostHouse.stage == LostHouseStage::CaravanLedger,
          "player_and_npc_supported_defeats_unlock_caravan_record");
    world.minutes += .1;
    world.arcana->Update(1);
    check(world.arcana->State().lostHouse.stage == LostHouseStage::CaravanLedger,
          "replacement_generations_do_not_restart_finished_encounter");
    visit(2);
    talk("arcana:elysia_outpost:resident:4", 3);
    check(world.arcana->State().lostHouse.records == 3 &&
              world.arcana->State().lostHouse.stage == LostHouseStage::MemorialInspect,
          "elysia_requires_kardin_transport_record");
    visit(4);
    world.arcana->Update(1);
    enemies = world.arcana->State().lostHouse.enemies;
    check(enemies.size() == 2, "memorial_investigation_starts_second_encounter");
    for (const auto& enemy : enemies)
    {
        world.Damage(world.Player(), *world.Find(enemy.id), 1000);
    }
    visit(4);
    check(world.arcana->State().lostHouse.records == 7 &&
              world.arcana->State().lostHouse.stage == LostHouseStage::BelheimContact,
          "three_village_records_unlock_central_city_visit");
    talk("arcana:belheim:resident:4", 5);
    visit(6);
    visit(6);
    check(world.arcana->State().lostHouse.stage == LostHouseStage::Complete &&
              world.arcana->State().lostHouse.records == 7 && world.people.size() == population,
          "central_archive_finishes_act_two_without_duplicate_rewards");
    check(world.Save(file) && loaded.Load(file) &&
              loaded.arcana->State().lostHouse.stage == LostHouseStage::Complete,
          "completed_act_two_survives_full_save_load");
    std::stringstream snapshot;
    world.arcana->Write(snapshot);
    auto invalidRecords = snapshot.str();
    const auto recordTag = invalidRecords.find("ARCANA_LOST_HOUSE_1 11 7 0");
    if (recordTag != std::string::npos)
    {
        invalidRecords.replace(recordTag,
                               std::string("ARCANA_LOST_HOUSE_1 11 7 0").size(),
                               "ARCANA_LOST_HOUSE_1 11 1 0");
        std::stringstream invalid(invalidRecords);
        Arcana::Progress rejected;
        check(!world.arcana->Read(invalid, rejected, world.minutes),
              "incomplete_records_cannot_claim_act_two_completion");
    }
    auto legacy = snapshot.str();
    legacy.replace(legacy.find("ARCANA_PROGRESS_7"),
                   std::string("ARCANA_PROGRESS_7").size(),
                   "ARCANA_PROGRESS_3");
    legacy.erase(legacy.find("ARCANA_LOST_HOUSE_1"));
    std::stringstream oldSave(legacy);
    Arcana::Progress migrated;
    check(world.arcana->Read(oldSave, migrated, world.minutes) && migrated.step == 7 &&
              migrated.lostHouse.stage == LostHouseStage::ArsenContact &&
              migrated.lostHouse.records == 0,
          "pre_act_two_save_enters_new_chapter_without_resetting_act_one");
    DeleteFileW(file);
    DeleteFileW((std::wstring(file) + L".tmp").c_str());
    std::cout << "[LostHouseCheck] failures=" << failed << '\n';
    return failed == 0;
}

bool Lena::World::ArcanaMiniQuestSelfTest()
{
    using Arcana::MiniQuestKind;
    using Arcana::MiniQuestStatus;
    int failed = 0;
    auto check = [&](bool condition, const char* name)
    {
        std::cout << "[MiniQuestCheck] " << (condition ? "PASS " : "FAIL ") << name << '\n';
        failed += condition ? 0 : 1;
    };
    check(Arcana::MiniQuestChance(0) < Arcana::MiniQuestChance(300) &&
              Arcana::MiniQuestChance(300) < Arcana::MiniQuestChance(599),
          "generation_probability_increases_with_wait");
    World generated(true);
    const auto population = generated.people.size();
    auto setup = generated.arcana->State();
    setup.events.nextRaid = 600;
    setup.events.nextHunt.fill(600);
    setup.miniQuests.waiting.fill(599);
    generated.arcana->Restore(setup);
    generated.arcana->Update(1);
    check(generated.arcana->State().miniQuests.quests.size() == 5 &&
              generated.arcana->QuestPageCount() == 1,
          "ten_minutes_forces_one_offer_per_village_without_remote_journal_reveal");
    bool markers = true;
    for (const auto& q : generated.arcana->State().miniQuests.quests)
    {
        markers = markers && generated.arcana->MiniQuestMarker(*generated.Find(q.giver)) >= 2;
    }
    check(markers, "offered_quests_mark_their_npc");
    setup = generated.arcana->State();
    setup.towns[0] = generated.town;
    setup.miniQuests.waiting.fill(599);
    generated.arcana->Restore(setup);
    generated.arcana->Update(1);
    std::array<int, 5> perVillage{};
    for (const auto& q : generated.arcana->State().miniQuests.quests)
    {
        ++perVillage[q.village];
    }
    check(std::all_of(perVillage.begin(),
                      perVillage.end(),
                      [](int count)
                      {
                          return count == 2;
                      }),
          "each_village_can_hold_two_quests");
    generated.arcana->Update(60);
    check(generated.arcana->State().miniQuests.quests.size() == 10 &&
              generated.people.size() == population,
          "full_boards_stop_generation_without_spawning_npcs");

    World world(true);
    auto find = [&](const char* key) -> Person*
    {
        for (auto id : world.people)
        {
            auto* p = world.Find(id);
            if (p->key == key)
            {
                return p;
            }
        }
        return nullptr;
    };
    auto* hunter = find("arcana:arsen:resident:6");
    auto* sender = find("arcana:kardin:resident:6");
    auto* addressee = find("arcana:elysia_outpost:resident:6");
    auto* supplier = find("arcana:north_refuge:resident:6");
    auto* recipient = find("arcana:belheim:resident:6");
    if (!hunter || !sender || !addressee || !supplier || !recipient)
    {
        check(false, "mini_quest_fixture_npcs_exist");
        return false;
    }
    auto fixture = world.arcana->State();
    fixture.towns[0] = world.town;
    fixture.events.nextRaid = 600;
    fixture.events.nextHunt.fill(600);
    fixture.miniQuests.nextId = 4;
    fixture.miniQuests.quests = {
        {1, 1, hunter->GetId(), 0, MiniQuestKind::Hunt, MiniQuestStatus::Offered, 0, 3, 12, false},
        {2,
         2,
         sender->GetId(),
         addressee->GetId(),
         MiniQuestKind::Letter,
         MiniQuestStatus::Offered,
         0,
         1,
         8,
         true},
        {3,
         4,
         supplier->GetId(),
         recipient->GetId(),
         MiniQuestKind::Parcel,
         MiniQuestStatus::Offered,
         0,
         1,
         8,
         true}};
    for (auto& town : fixture.towns)
    {
        town.treasury = 100;
    }
    for (const auto& q : fixture.miniQuests.quests)
    {
        fixture.towns[q.village].treasury -= q.reward;
    }
    supplier->state.food = 2; // One additional meal is already reserved in the quest cargo.
    world.arcana->Restore(fixture);
    auto speak = [&](Person& p)
    {
        p.indoors = false;
        p.SetVisible(true);
        world.Player().SetPosition(p.Position());
        world.Interact();
    };
    auto quest = [&](std::uint64_t id) -> const Arcana::MiniQuest*
    {
        for (const auto& q : world.arcana->State().miniQuests.quests)
        {
            if (q.id == id)
            {
                return &q;
            }
        }
        return nullptr;
    };
    speak(*hunter);
    const float coins = world.Player().state.coins;
    int kills = 0;
    for (auto id : world.people)
    {
        auto* p = world.Find(id);
        if (p->beast && !p->state.dead && kills < 3)
        {
            p->SetPosition(world.Safe({-32, -78}));
            world.Damage(world.Player(), *p, 1000);
            ++kills;
        }
    }
    check(quest(1) && quest(1)->status == MiniQuestStatus::Ready && quest(1)->count == 3 &&
              world.Player().state.coins == coins && world.arcana->MiniQuestMarker(*hunter) == 3,
          "local_hunt_credits_require_acceptance_and_reward_waits_for_return");
    speak(*hunter);
    check(!quest(1) && world.Player().state.coins == coins + 12,
          "hunt_return_pays_escrow_once_and_frees_slot");
    speak(*hunter);
    check(!quest(1) && world.Player().state.coins <= coins + 12,
          "repeated_interaction_cannot_duplicate_reward");
    speak(*sender);
    world.Player().SetPosition(addressee->Position());
    world.arcana->Update(1);
    check(quest(2) && quest(2)->status == MiniQuestStatus::Active && quest(2)->cargo,
          "proximity_alone_does_not_deliver_letter");
    speak(*addressee);
    check(quest(2) && quest(2)->status == MiniQuestStatus::Ready && !quest(2)->cargo,
          "letter_requires_physical_recipient_interaction");
    speak(*supplier);
    const float food = recipient->state.food;
    speak(*recipient);
    check(quest(3) && quest(3)->status == MiniQuestStatus::Ready && !quest(3)->cargo &&
              recipient->state.food == food + 1 && supplier->state.food == 2,
          "parcel_transfers_reserved_food_once");
    speak(*supplier);
    fixture = world.arcana->State();
    fixture.towns[0] = world.town;
    fixture.miniQuests.nextId = 5;
    fixture.miniQuests.quests.push_back({4,
                                         4,
                                         supplier->GetId(),
                                         recipient->GetId(),
                                         MiniQuestKind::Parcel,
                                         MiniQuestStatus::Offered,
                                         0,
                                         1,
                                         8,
                                         true});
    fixture.towns[4].treasury -= 8;
    supplier->state.food -= 1;
    world.arcana->Restore(fixture);
    speak(*supplier);
    const float playerFood = world.Player().state.food;
    const double treasury = world.arcana->Town(4).treasury;
    world.Damage(world.Player(), *supplier, 1000);
    world.arcana->Update(1);
    check(!quest(4) && supplier->state.dead && world.Player().state.food == playerFood + 1 &&
              world.arcana->Town(4).treasury == treasury + 8,
          "giver_death_cancels_without_losing_player_cargo_or_treasury_escrow");

    wchar_t directory[MAX_PATH]{}, file[MAX_PATH]{};
    const auto length = GetTempPathW(MAX_PATH, directory);
    if (!length || length >= MAX_PATH || !GetTempFileNameW(directory, L"mnq", 0, file))
    {
        check(false, "temporary_mini_quest_save_path");
        return false;
    }
    check(world.Save(file), "save_mini_quest_progress");
    World loaded(true);
    check(loaded.Load(file) && loaded.arcana->State().miniQuests.quests.size() == 1 &&
              loaded.arcana->State().miniQuests.quests.front().status == MiniQuestStatus::Ready &&
              loaded.arcana->QuestPageCount() == 2,
          "full_save_load_preserves_reward_pending_delivery_and_journal_page");
    std::stringstream snapshot;
    world.arcana->Write(snapshot);
    auto legacy = snapshot.str();
    legacy.replace(legacy.find("ARCANA_PROGRESS_7"),
                   std::string("ARCANA_PROGRESS_7").size(),
                   "ARCANA_PROGRESS_4");
    legacy.erase(legacy.find("ARCANA_MINI_QUESTS_1"));
    std::stringstream oldSave(legacy);
    Arcana::Progress migrated;
    check(world.arcana->Read(oldSave, migrated, world.minutes) &&
              migrated.miniQuests.quests.empty(),
          "pre_mini_quest_progress_remains_readable");
    DeleteFileW(file);
    DeleteFileW((std::wstring(file) + L".tmp").c_str());
    std::cout << "[MiniQuestCheck] failures=" << failed << '\n';
    return failed == 0;
}

bool Lena::World::ArcanaFaunaSelfTest()
{
    int failed = 0;
    auto check = [&](bool condition, const char* name)
    {
        std::cout << "[FaunaCheck] " << (condition ? "PASS " : "FAIL ") << name << '\n';
        failed += condition ? 0 : 1;
    };
    World world(true);
    std::array<std::vector<Person*>, 10> packs;
    Person* boar = nullptr;
    Person* goat = nullptr;
    for (auto id : world.people)
    {
        auto* p = world.Find(id);
        if (p->wolfPack >= 0)
        {
            packs[p->wolfPack].push_back(p);
        }
        if (p->species == Species::Boar)
        {
            boar = p;
        }
        if (p->species == Species::Goat)
        {
            goat = p;
        }
    }
    check(world.Population(Species::Deer) == 14 && world.Population(Species::Goat) == 15 &&
              world.Population(Species::Wolf) == 40 && world.Population(Species::Boar) == 60,
          "four_species_preserve_wildlife_and_monster_totals");
    bool grouped = true;
    for (const auto& pack : packs)
    {
        grouped = grouped && pack.size() == 4;
        for (auto* p : pack)
        {
            grouped = grouped && p->beast && world.Walkable(p->Position()) &&
                      Distance(p->Position(), pack.front()->Position()) <= 7;
        }
    }
    check(grouped, "ten_four_wolf_packs_spawn_together");
    if (!grouped || !boar || !goat)
    {
        return false;
    }
    auto* wolf = packs[0][0];
    check(world.arcana->MovementSpeed(*wolf) > world.arcana->MovementSpeed(*boar) &&
              world.arcana->AttackDamage(*boar) > world.arcana->AttackDamage(*wolf),
          "wolves_are_fast_and_boars_hit_harder");
    const auto anchor = wolf->Position();
    world.Player().SetPosition(world.Safe({anchor.x + 2, anchor.y}));
    world.RebuildIndex();
    for (auto* member : packs[0])
    {
        world.Decide(*member);
    }
    check(std::all_of(packs[0].begin(),
                      packs[0].end(),
                      [&](const Person* p)
                      {
                          return p->state.action == Action::Attack &&
                                 p->state.target == world.playerId;
                      }),
          "cohesive_pack_shares_a_combat_target");
    world.Damage(world.Player(), *packs[0][2], 1000);
    world.Damage(world.Player(), *packs[0][3], 1000);
    world.Decide(*wolf);
    world.Decide(*packs[0][1]);
    check(wolf->state.action != Action::Attack && packs[0][1]->state.action != Action::Attack,
          "fewer_than_three_wolves_regroup_instead_of_solo_attacks");
    world.Player().state.health = 100;
    world.Damage(*wolf, world.Player(), 8);
    world.arcana->Update(1);
    check(std::abs(world.Player().state.health - 90) < .001f &&
              world.arcana->BleedingNow(world.playerId),
          "wolf_hit_adds_two_damage_per_second_bleeding");
    world.arcana->Update(.4f);
    world.Damage(*wolf, world.Player(), 8);
    world.arcana->Update(.6f);
    check(std::abs(world.Player().state.health - 80) < .001f &&
              world.arcana->State().bleeding.size() == 1,
          "repeated_bites_refresh_without_stacking_or_resetting_tick");
    const auto originalGeneration = wolf->state.generation;
    world.Damage(world.Player(), *wolf, 1000);
    const float before = world.Player().state.health;
    world.arcana->Update(1);
    check(wolf->state.dead && std::abs(world.Player().state.health - (before - 2)) < .001f,
          "bleeding_continues_after_attacking_wolf_dies");
    world.minutes += .1;
    world.arcana->Update(1);
    check(wolf->state.generation > originalGeneration &&
              world.arcana->State().bleeding.at(world.playerId).sourceGeneration ==
                  originalGeneration,
          "respawned_wolf_does_not_own_previous_generations_bleed");
    const float selfHealth = wolf->state.health;
    world.Damage(*wolf, *wolf, 1);
    check(!world.arcana->BleedingNow(wolf->GetId()) && wolf->state.health == selfHealth - 1,
          "starvation_or_self_damage_does_not_apply_wolf_bite_effect");
    world.Decide(*goat);
    check(goat->profile == "herbivore" && goat->state.action != Action::Attack &&
              goat->state.action != Action::Hunt,
          "goat_uses_herbivore_behavior");

    wchar_t directory[MAX_PATH]{}, file[MAX_PATH]{};
    const auto length = GetTempPathW(MAX_PATH, directory);
    if (!length || length >= MAX_PATH || !GetTempFileNameW(directory, L"fna", 0, file))
    {
        check(false, "temporary_fauna_save_path");
        return false;
    }
    check(world.Save(file), "save_active_bleeding");
    World loaded(true);
    check(loaded.Load(file) && loaded.arcana->BleedingNow(loaded.playerId),
          "active_bleeding_survives_full_save_load");
    loaded.Player().state.health = 1;
    loaded.arcana->Update(1);
    check(loaded.Player().state.dead && !loaded.facts.empty() &&
              loaded.facts.back().actor == wolf->GetId() &&
              loaded.facts.back().actorGeneration == originalGeneration &&
              !loaded.arcana->BleedingNow(loaded.playerId),
          "bleeding_death_records_original_attacker_generation_and_clears_status");
    std::stringstream snapshot;
    world.arcana->Write(snapshot);
    auto legacy = snapshot.str();
    legacy.replace(legacy.find("ARCANA_PROGRESS_7"),
                   std::string("ARCANA_PROGRESS_7").size(),
                   "ARCANA_PROGRESS_5");
    legacy.erase(legacy.find("ARCANA_FAUNA_1"));
    std::stringstream oldSave(legacy);
    Arcana::Progress migrated;
    check(world.arcana->Read(oldSave, migrated, world.minutes) && migrated.bleeding.empty(),
          "pre_fauna_progress_remains_readable");
    DeleteFileW(file);
    DeleteFileW((std::wstring(file) + L".tmp").c_str());
    std::cout << "[FaunaCheck] failures=" << failed << '\n';
    return failed == 0;
}

bool Lena::World::ArcanaMageSelfTest()
{
    int failed = 0;
    auto check = [&](bool condition, const char* name)
    {
        std::cout << "[MageCheck] " << (condition ? "PASS " : "FAIL ") << name << '\n';
        failed += condition ? 0 : 1;
    };
    World world(true);
    auto& module = *world.arcana;
    auto& player = world.Player();
    for (auto id : world.people)
    {
        if (id != world.playerId)
        {
            world.Find(id)->SetActive(false);
        }
    }
    player.state.manaMax = 100;
    player.state.manaCurrent = 100;
    for (int shot = 0; shot < 5; ++shot)
    {
        player.state.cooldown = 0;
        module.Attack();
    }
    check(module.State().mage.pebbles == 0 && player.state.manaCurrent == 90,
          "five_pebbles_spend_exactly_ten_mana");
    player.state.cooldown = 0;
    module.Attack();
    module.Cast();
    check(module.State().mage.pebbles == 0 && player.state.manaCurrent == 90,
          "empty_ammunition_and_unlearned_fireball_do_not_spend_mana");
    check(!module.StoneSupplies().empty(), "world_has_reusable_stone_supplies");
    if (module.StoneSupplies().empty())
    {
        return false;
    }
    bool remote = false;
    for (int y = -100; y <= 100 && !remote; y += 10)
    {
        for (int x = -100; x <= 100 && !remote; x += 10)
        {
            const RenderPoint point{static_cast<float>(x), static_cast<float>(y)};
            if (world.Walkable(point))
            {
                player.SetPosition(point);
                remote = module.NearbyStone() < 0;
            }
        }
    }
    check(remote && !module.ReloadPebbles(), "cannot_reload_away_from_stone_supplies");
    player.SetPosition(module.StoneSupplies().front().position);
    check(module.ReloadPebbles() && module.State().mage.pebbles == 5 &&
              player.state.manaCurrent == 90 && module.State().mage.manaIdle == 0,
          "nearby_stones_refill_five_without_mana_cost_or_timer_change");
    check(!module.ReloadPebbles(), "full_ammunition_does_not_consume_interaction");
    module.Update(4.5f);
    check(player.state.manaCurrent == 90, "mana_does_not_recover_during_first_five_seconds");
    module.Update(.5f);
    check(player.state.manaCurrent == 90, "mana_recovery_starts_after_five_second_boundary");
    module.Update(.25f);
    const float firstRecovery = player.state.manaCurrent - 90;
    module.Update(.25f);
    const float secondRecovery = player.state.manaCurrent - 90 - firstRecovery;
    check(firstRecovery > 0 && secondRecovery > firstRecovery,
          "successive_equal_intervals_recover_progressively_more_mana");
    player.state.manaCurrent = 0;
    module.Attack();
    check(module.State().mage.pebbles == 5 && module.State().mage.manaIdle == 5,
          "insufficient_mana_does_not_spend_ammunition_or_restart_recovery");
    module.Update(1);
    check(player.state.manaCurrent > 2 && player.state.manaCurrent < 3,
          "empty_mana_starts_near_two_per_second_and_accelerates");
    player.state.manaCurrent = 2;
    module.Attack();
    check(player.state.manaCurrent == 0 && module.State().mage.pebbles == 4 &&
              module.State().mage.manaIdle == 0,
          "successful_attack_restarts_mana_recovery_delay");

    auto recovery = module.State();
    recovery.mage.manaIdle = Arcana::ManaRecoveryDelay;
    module.Restore(recovery);
    player.state.manaCurrent = 15;
    module.Update(1);
    const float wholeStep = player.state.manaCurrent;
    module.Restore(recovery);
    player.state.manaCurrent = 15;
    for (int i = 0; i < 100; ++i)
    {
        module.Update(.01f);
    }
    check(std::abs(player.state.manaCurrent - wholeStep) < .001f,
          "accelerating_recovery_is_independent_of_update_interval");
    module.Update(100);
    check(player.state.manaCurrent == player.state.manaMax,
          "long_recovery_never_exceeds_maximum_mana");
    Person* pursuer = nullptr;
    for (auto id : world.people)
    {
        if (world.Find(id)->beast)
        {
            pursuer = world.Find(id);
            break;
        }
    }
    check(pursuer != nullptr, "mana_recovery_combat_test_has_a_pursuer");
    if (!pursuer)
    {
        return false;
    }
    pursuer->SetActive(true);
    pursuer->SetPosition(player.Position());
    pursuer->state.action = Action::Chase;
    pursuer->state.target = world.playerId;
    player.state.manaCurrent = 20;
    module.Update(1);
    check(player.state.manaCurrent == 20 && module.State().mage.manaIdle == 0,
          "nearby_enemy_pursuit_blocks_mana_recovery_and_resets_delay");
    pursuer->SetActive(false);
    player.state.aggressor = pursuer->GetId();
    player.state.threatSeconds = 10;
    module.Update(4.5f);
    check(player.state.manaCurrent == 20, "leaving_combat_requires_five_seconds_of_rest");
    module.Update(1);
    check(player.state.manaCurrent > 20 && module.State().mage.manaIdle == 5,
          "inactive_aggressor_does_not_block_post_combat_recovery");

    auto learned = module.State();
    learned.step = 6;
    learned.combustion = true;
    learned.mage.pebbles = 0;
    learned.towns[0] = world.town;
    module.Restore(learned);
    player.state.cooldown = 0;
    player.state.manaCurrent = 30;
    module.Cast();
    bool fireball = false;
    for (const auto* actor : world.scene.Root().Children())
    {
        fireball = fireball || (!actor->IsPendingDestroy() && actor->Name() == "ArcanaFireball");
    }
    check(fireball && player.state.manaCurrent == 20 && module.State().mage.pebbles == 0 &&
              module.State().mage.manaIdle == 0,
          "learned_fireball_spends_ten_mana_without_stones_or_a_target");
    module.ReloadPebbles();
    for (int shot = 0; shot < 2; ++shot)
    {
        player.state.cooldown = 0;
        module.Attack();
    }
    module.Update(.25f);
    std::stringstream snapshot;
    module.Write(snapshot);
    Arcana::Progress restored;
    check(module.Read(snapshot, restored, world.minutes) && restored.mage.pebbles == 3 &&
              std::abs(restored.mage.manaIdle - .25f) < .001f && restored.combustion,
          "partial_ammunition_and_recovery_delay_round_trip");
    auto legacy = snapshot.str();
    legacy.replace(legacy.find("ARCANA_PROGRESS_7"),
                   std::string("ARCANA_PROGRESS_7").size(),
                   "ARCANA_PROGRESS_6");
    legacy.erase(legacy.find("ARCANA_MAGE_1"));
    std::stringstream oldSave(legacy);
    Arcana::Progress migrated;
    check(module.Read(oldSave, migrated, world.minutes) && migrated.mage.pebbles == 5 &&
              migrated.mage.manaIdle == 0 && migrated.combustion,
          "previous_progress_defaults_to_five_pebbles_and_preserves_fire_magic");
    auto corrupt = snapshot.str();
    corrupt.replace(corrupt.find("ARCANA_MAGE_1"), std::string::npos, "ARCANA_MAGE_1 6 0\n");
    std::stringstream invalid(corrupt);
    Arcana::Progress rejected;
    check(!module.Read(invalid, rejected, world.minutes), "rejects_ammunition_above_capacity");
    {
        World growth(true);
        std::vector<Person*> boars, wolves;
        const auto arena = growth.Safe({40, -40});
        const auto distant = growth.Safe({140, 0});
        for (auto id : growth.people)
        {
            auto* p = growth.Find(id);
            if (p->species == Species::Boar)
            {
                boars.push_back(p);
            }
            if (p->species == Species::Wolf)
            {
                wolves.push_back(p);
            }
            p->SetPosition(distant);
        }
        growth.Player().SetPosition(arena);
        growth.messages.clear();
        const float initialMana = growth.Player().state.manaCurrent;
        auto absorb = [&](Person& source)
        {
            source.SetPosition(arena);
            growth.RebuildIndex();
            growth.Damage(growth.Player(), source, 1000);
            growth.Interact();
            check(source.state.absorbed, "credited_corpse_is_absorbed_once");
            source.SetPosition(distant);
        };
        check(boars.size() >= 17 && wolves.size() >= 5, "mana_growth_test_sources_exist");
        if (boars.size() < 17 || wolves.size() < 5)
        {
            return false;
        }
        for (int i = 0; i < 10; ++i)
        {
            absorb(*boars[i]);
        }
        check(growth.Player().state.manaMax == 80 &&
                  growth.Player().state.manaCurrent == initialMana,
              "ten_boars_raise_starting_capacity_to_eighty_without_refilling_mana");
        for (int i = 10; i < 15; ++i)
        {
            absorb(*boars[i]);
        }
        check(growth.Player().state.manaMax == Arcana::BoarManaLimit,
              "boars_cannot_raise_capacity_above_one_hundred");
        absorb(*wolves[0]);
        absorb(*boars[15]);
        check(growth.Player().state.manaMax == 105,
              "wolf_unlocks_growth_above_boar_cap_and_boar_never_reduces_it");
        for (int i = 1; i < 5; ++i)
        {
            absorb(*wolves[i]);
        }
        check(growth.Player().state.manaMax == Arcana::WolfManaLimit && growth.messages.empty(),
              "wolves_and_boars_cap_at_one_hundred_twenty_without_mana_notifications");
        auto pending = growth.arcana->State();
        Arcana::Remnant remnant;
        remnant.slot = boars[16]->GetId();
        remnant.position = arena;
        remnant.minute = growth.minutes;
        remnant.mana = boars[16]->state.manaMax;
        pending.remnants.push_back(remnant);
        pending.towns[0] = growth.town;
        growth.arcana->Restore(pending);
        growth.Player().state.manaMax = 98;
        growth.Interact();
        check(growth.Player().state.manaMax == 100 && growth.arcana->State().remnants.empty(),
              "detached_boar_remnant_uses_source_species_and_clamps_partial_gain");
        pending = growth.arcana->State();
        remnant.slot = wolves[0]->GetId();
        pending.remnants.push_back(remnant);
        growth.arcana->Restore(pending);
        growth.Player().state.manaMax = 118;
        growth.Interact();
        check(growth.Player().state.manaMax == 120 && growth.arcana->State().remnants.empty() &&
                  growth.messages.empty(),
              "detached_wolf_remnant_shares_total_cap_and_silent_absorption");
        growth.Player().state.manaMax = 200;
        growth.Player().state.manaCurrent = 180;
        growth.arcana->Restore(growth.arcana->State());
        check(growth.Player().state.manaMax == 120 && growth.Player().state.manaCurrent == 120,
              "restored_legacy_capacity_and_current_mana_respect_new_total_cap");
    }
    std::cout << "[MageCheck] failures=" << failed << '\n';
    return failed == 0;
}
