#include "stdafx.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "ArcanaWorld.h"
#include "Profiler.h"
#include <algorithm>
#include <istream>
#include <ostream>
#include <set>

namespace Arcana
{
    namespace
    {
        const char* const Contacts[] = {"arcana:belheim:resident:4",
                                        "arcana:arsen:resident:4",
                                        "arcana:kardin:resident:4",
                                        "arcana:elysia_outpost:resident:4"};
        constexpr int ContactSites[] = {5, 0, 1, 3};
        const wchar_t* const ContactNames[] = {L"벨하임 서기관 에드릭",
                                               L"아르센 기록상 레미",
                                               L"카르딘 운송인 도란",
                                               L"엘리시아 기록지기 마라"};

        int ContactVillage(LostHouseStage stage)
        {
            switch (stage)
            {
            case LostHouseStage::ArsenContact:
                return 1;
            case LostHouseStage::KardinContact:
                return 2;
            case LostHouseStage::ElysiaContact:
                return 3;
            case LostHouseStage::BelheimContact:
                return 0;
            default:
                return -1;
            }
        }

        bool Battle(LostHouseStage stage)
        {
            return stage == LostHouseStage::CaravanBattle ||
                   stage == LostHouseStage::MemorialBattle;
        }

        int Defeated(const LostHouseProgress& quest)
        {
            return static_cast<int>(std::count_if(quest.enemies.begin(),
                                                  quest.enemies.end(),
                                                  [](const RecordEnemy& enemy)
                                                  {
                                                      return enemy.defeated;
                                                  }));
        }
    } // namespace

    const std::array<RecordSite, 7>& RecordSites()
    {
        static const std::array<RecordSite, 7> sites = {
            {{{-23, -87}, L"아르센 장부 열람대", "table"},
             {{82, 38}, L"카르딘 운송 창구", "table"},
             {{56.86f, 22.82f}, L"카르딘 길목의 유실 화물", "crate_open"},
             {{12, 88}, L"엘리시아 추모 기록 창구", "table"},
             {{10.05f, 48.15f}, L"엘리시아 옛 추모터", "rock_02"},
             {{7, 13}, L"벨하임 기록보관소 접수처", "table"},
             {{15, 8}, L"벨하임 봉인 문서함", "chest_rigged"}}};
        return sites;
    }

    RenderPoint Module::RecordPosition(size_t site) const
    {
        return world.Safe(RecordSites().at(site).position);
    }

    void Module::SetupLostHouse()
    {
        for (int village = 0; village < 4; ++village)
        {
            if (auto* p = Named(Contacts[village]))
            {
                p->displayName = ContactNames[village];
                p->work = RecordPosition(ContactSites[village]);
            }
        }
    }

    int Module::QuestSite() const
    {
        if (progress.step < 7)
        {
            return -1;
        }
        switch (progress.lostHouse.stage)
        {
        case LostHouseStage::ArsenContact:
        case LostHouseStage::ArsenLedger:
            return 0;
        case LostHouseStage::KardinContact:
            return 1;
        case LostHouseStage::CaravanBattle:
        case LostHouseStage::CaravanLedger:
            return 2;
        case LostHouseStage::ElysiaContact:
            return 3;
        case LostHouseStage::MemorialInspect:
        case LostHouseStage::MemorialBattle:
        case LostHouseStage::MemorialLedger:
            return 4;
        case LostHouseStage::BelheimContact:
            return 5;
        case LostHouseStage::BelheimArchive:
            return 6;
        default:
            return -1;
        }
    }

    RenderPoint Module::QuestDestination() const
    {
        const int village = ContactVillage(progress.lostHouse.stage);
        if (village >= 0)
        {
            const auto* contact = Named(Contacts[village]);
            if (contact && !contact->state.dead && !contact->state.detained &&
                !contact->state.surrendered && !Sheltering(*contact))
            {
                return contact->indoors ? contact->home : contact->Position();
            }
        }
        const int site = QuestSite();
        return site >= 0 ? RecordPosition(site) : world.Player().Position();
    }

    bool Module::LostHouseContact(const Lena::Person& person) const
    {
        const int village = ContactVillage(progress.lostHouse.stage);
        return progress.step >= 7 && village >= 0 && person.key == Contacts[village] &&
               !person.state.dead && !person.state.detained && !person.state.surrendered;
    }

    bool Module::LostHouseEnemy(const Lena::Person& person) const
    {
        return std::any_of(progress.lostHouse.enemies.begin(),
                           progress.lostHouse.enemies.end(),
                           [&](const RecordEnemy& enemy)
                           {
                               return !enemy.defeated && enemy.id == person.GetId() &&
                                      enemy.generation == person.state.generation;
                           });
    }

    bool Module::DecideLostHouse(Lena::Person& person)
    {
        using namespace Lena;
        if (LostHouseEnemy(person))
        {
            const auto target = RecordPosition(QuestSite());
            const auto& player = world.Player();
            if (!player.state.dead && Distance(person.Position(), player.Position()) <= 9 &&
                world.Visible(person.Position(), player.Position()))
            {
                world.SetAction(person, Action::Attack, world.playerId);
            }
            else
            {
                person.state.destination = target;
                world.SetAction(person, Action::Travel);
            }
            return true;
        }
        if (LostHouseContact(person) && person.state.threatSeconds <= 0 &&
            person.state.health > 25 && person.state.hunger < 90 && person.state.thirst < 90)
        {
            world.SetAction(person, Action::Work);
            return true;
        }
        return false;
    }

    std::wstring Module::QuestTitle() const
    {
        return progress.step < 7 ? L"1막 · 재가 된 집" : L"2막 · 사라진 가문의 기록";
    }

    std::wstring Module::LostHouseObjective() const
    {
        switch (progress.lostHouse.stage)
        {
        case LostHouseStage::ArsenContact:
            return L"아르센 시장의 기록상 레미에게 은빛 문장을 보여주기 [E]";
        case LostHouseStage::ArsenLedger:
            return L"아르센 장부 열람대에서 지워진 매입 장부 조사 [E]";
        case LostHouseStage::KardinContact:
            return L"카르딘 시장의 운송인 도란에게 장부의 운송 번호 확인 [E]";
        case LostHouseStage::CaravanBattle:
            return L"카르딘 진입로의 유실 화물로 이동해 마수 3마리 격퇴 (" +
                   std::to_wstring(Defeated(progress.lostHouse)) + L"/3)";
        case LostHouseStage::CaravanLedger:
            return L"카르딘 진입로의 유실 화물에서 봉인된 운송 기록 회수 [E]";
        case LostHouseStage::ElysiaContact:
            return L"엘리시아 시장의 기록지기 마라에게 운송 기록을 보여주기 [E]";
        case LostHouseStage::MemorialInspect:
            return L"엘리시아 북쪽 진입로의 옛 추모터에서 지워진 이름 조사 [E]";
        case LostHouseStage::MemorialBattle:
            return L"옛 추모터에 모여든 마수 2마리 격퇴 (" +
                   std::to_wstring(Defeated(progress.lostHouse)) + L"/2)";
        case LostHouseStage::MemorialLedger:
            return L"옛 추모터의 보관함에서 가문의 추모 기록 회수 [E]";
        case LostHouseStage::BelheimContact:
            return L"기록 3종을 가지고 벨하임 시장의 서기관 에드릭과 대화 [E]";
        case LostHouseStage::BelheimArchive:
            return L"벨하임 봉인 문서함에서 왕실 말소 명령과 세 기록 대조 [E]";
        default:
            return L"2막 완료 · 다음 이야기: 신의 목소리를 듣는 자들 (미구현)";
        }
    }

    std::vector<std::wstring> Module::QuestJournal() const
    {
        if (progress.step < 7)
        {
            return {Objective()};
        }
        const auto records = progress.lostHouse.records;
        std::vector<std::wstring> lines = {
            L"방문 순서: 아르센 → 카르딘 → 엘리시아 → 벨하임",
            L"가문 기록 수집 " +
                std::to_wstring((records & 1) + ((records >> 1) & 1) + ((records >> 2) & 1)) +
                L" / 3",
            std::wstring(records & 1 ? L"[완료] " : L"[미수집] ") + L"아르센: 지워진 매입 장부",
            std::wstring(records & 2 ? L"[완료] " : L"[미수집] ") + L"카르딘: 봉인된 운송 기록",
            std::wstring(records & 4 ? L"[완료] " : L"[미수집] ") + L"엘리시아: 가문의 추모 기록",
            L"현재 목표: " + Objective()};
        if (progress.lostHouse.stage == LostHouseStage::Complete)
        {
            lines.push_back(
                L"발견: 가문은 자연법칙을 통한 마법 효율을 연구하다 왕실 기록에서 지워졌다.");
        }
        else
        {
            lines.push_back(L"미니맵의 금색 표식이 현재 조사 대상입니다.");
            if (Battle(progress.lostHouse.stage))
            {
                lines.push_back(L"금색 마름모가 붙은 마수가 전투 목표입니다.");
            }
        }
        return lines;
    }

    bool Module::InteractLostHouse()
    {
        using namespace Lena;
        auto& quest = progress.lostHouse;
        const int site = QuestSite();
        if (site < 0)
        {
            return false;
        }
        if (quest.records != 7 && (Near(RecordPosition(5)) || Near(RecordPosition(6))))
        {
            world.Log(
                L"보관소 안내: 아르센·카르딘·엘리시아의 사본이 모두 있어야 말소 기록을 열람할 수 있다. [J]에서 남은 기록을 확인하자.",
                MessageKind::Quest);
            return true;
        }
        const int village = ContactVillage(quest.stage);
        if (village >= 0)
        {
            const auto* contact = Named(Contacts[village]);
            const bool unavailable = !contact || contact->state.dead || contact->state.detained ||
                                     contact->state.surrendered || Sheltering(*contact);
            const bool talk = !unavailable && !contact->indoors && Near(contact->Position(), 2.5f);
            if (!talk && !(unavailable && Near(RecordPosition(site))))
            {
                if (Near(RecordPosition(site)))
                {
                    world.Log(std::wstring(ContactNames[village]) +
                                  L"의 창구다. [J]와 미니맵의 금색 표식을 따라 담당자를 만나자.",
                              MessageKind::Quest);
                    return true;
                }
                return false;
            }
            if (!talk)
            {
                world.Log(
                    L"담당자의 자리가 비어 있다. 창구에 남겨진 쪽지를 읽었다. 죽은 이는 돌아오지 않지만 기록은 남는다.",
                    MessageKind::Item);
            }
            switch (quest.stage)
            {
            case LostHouseStage::ArsenContact:
                world.Log(
                    L"레미의 기록: 그 문장은 지워진 가문의 것이군. 매입 장부부터 보게. 종이는 사람보다 오래 버티지만, 외상은 더 오래 버틴다네.",
                    MessageKind::Dialogue);
                quest.stage = LostHouseStage::ArsenLedger;
                break;
            case LostHouseStage::KardinContact:
                world.Log(
                    L"도란의 기록: 장부의 번호는 우리 운송편이오. 마수 때문에 길목에 화물을 두고 왔소. 봉인된 기록통은 그 안에 있소.",
                    MessageKind::Dialogue);
                quest.stage = LostHouseStage::CaravanBattle;
                break;
            case LostHouseStage::ElysiaContact:
                world.Log(
                    L"마라의 기록: 운송된 것은 금이 아니라 연구 수첩과 죽은 이들의 이름이었어요. 북쪽 옛 추모터를 살펴보세요. 이름을 복원한다고 그 사람이 돌아오는 것은 아니에요.",
                    MessageKind::Dialogue);
                quest.stage = LostHouseStage::MemorialInspect;
                break;
            case LostHouseStage::BelheimContact:
                if (quest.records != 7)
                {
                    return false;
                }
                world.Log(
                    L"에드릭의 기록: 세 마을의 기록이 같은 가문을 가리키는군요. 봉인 문서함을 열람하세요. 왕실은 그 이름뿐 아니라 연구까지 지웠습니다.",
                    MessageKind::Dialogue);
                quest.stage = LostHouseStage::BelheimArchive;
                break;
            default:
                return false;
            }
            Profiler::Count("quest.act2.contact_visits");
            return true;
        }
        if (!Near(RecordPosition(site)))
        {
            return false;
        }
        switch (quest.stage)
        {
        case LostHouseStage::ArsenLedger:
            quest.records |= 1;
            quest.stage = LostHouseStage::KardinContact;
            world.Log(
                L"매입 장부 획득 (1/3): 가문은 연료·금속·유리 기구를 샀다. 납품지는 카르딘. 문장 옆에 부모 수첩과 같은 공기 흐름 도식이 있다.",
                MessageKind::Item);
            break;
        case LostHouseStage::CaravanLedger:
            quest.records |= 2;
            quest.enemies.clear();
            quest.stage = LostHouseStage::ElysiaContact;
            world.Log(
                L"운송 기록 획득 (2/3): 실험 재료와 연구자의 기록은 엘리시아 추모소로 옮겨졌다. 사망자 명부의 한 가문만 이름이 긁혀 있다.",
                MessageKind::Item);
            break;
        case LostHouseStage::MemorialInspect:
            quest.stage = LostHouseStage::MemorialBattle;
            world.Log(
                L"추모터 조사: 지워진 문장 아래 기록 보관함을 찾았다. 주변 마수의 움직임이 거세졌다. 먼저 길을 확보해야 한다.",
                MessageKind::Quest);
            break;
        case LostHouseStage::MemorialLedger:
            quest.records |= 4;
            quest.enemies.clear();
            quest.stage = LostHouseStage::BelheimContact;
            world.Log(
                L"추모 기록 획득 (3/3): 가문은 마법 효율을 연구했다. 이름을 지우라는 명령은 벨하임에서 내려왔다. 이제 세 기록을 들고 중앙 도시로 가자.",
                MessageKind::Item);
            break;
        case LostHouseStage::BelheimArchive:
            if (quest.records != 7)
            {
                return false;
            }
            quest.stage = LostHouseStage::Complete;
            world.Log(
                L"사라진 가문의 기록 완료: 자연법칙으로 마법을 이해하려던 가문은 왕실 기록에서 말소되었다. 부모의 수첩은 그 연구의 일부다. 명령에는 '신의 목소리'라는 검열 표지가 남아 있다.",
                MessageKind::Quest);
            break;
        default:
            world.Log(Objective(), MessageKind::Quest);
            return true;
        }
        Profiler::Count("quest.act2.investigations");
        return true;
    }

    void Module::UpdateLostHouse()
    {
        Profiler::Gauge("quest.act2.stage", static_cast<int>(progress.lostHouse.stage));
        Profiler::Gauge("quest.act2.records_mask", progress.lostHouse.records);
        Profiler::Gauge("quest.act2.encounter_defeated", Defeated(progress.lostHouse));
        if (progress.step < 7 || !Battle(progress.lostHouse.stage))
        {
            return;
        }
        Profiler::Scope scope("quest.act2.encounter_update");
        auto& quest = progress.lostHouse;
        if (!quest.enemies.empty() || !Near(RecordPosition(QuestSite()), 12))
        {
            return;
        }
        const auto rally = RecordPosition(QuestSite());
        const size_t needed = quest.stage == LostHouseStage::CaravanBattle ? 3 : 2;
        std::vector<Lena::Person*> candidates;
        for (auto id : world.people)
        {
            auto* p = world.Find(id);
            if (p && p->beast && p->wolfPack < 0 && !p->state.dead && !p->state.detained &&
                !p->state.surrendered && !progress.events.assignments.count(id))
            {
                candidates.push_back(p);
            }
        }
        std::sort(candidates.begin(),
                  candidates.end(),
                  [&](const Lena::Person* a, const Lena::Person* b)
                  {
                      const float da = Lena::Distance(a->Position(), rally),
                                  db = Lena::Distance(b->Position(), rally);
                      return da == db ? a->GetId() < b->GetId() : da < db;
                  });
        if (candidates.size() < needed)
        {
            Profiler::Count("quest.act2.encounter_recruit_deferred");
            return;
        }
        for (size_t i = 0; i < needed; ++i)
        {
            auto& person = *candidates[i];
            quest.enemies.push_back({person.GetId(), person.state.generation, false});
            scheduler->clear(person.key);
            person.state.decision = 0;
            DecideLostHouse(person);
        }
        world.Log(L"기록 주변의 마수 " + std::to_wstring(needed) +
                      L"마리가 움직이기 시작했다. 격퇴 후 [E]로 기록을 조사하자.",
                  Lena::MessageKind::Quest);
        Profiler::Count("quest.act2.encounters_started");
    }

    void Module::RecordDeath(const Lena::Person& victim)
    {
        auto& quest = progress.lostHouse;
        if (!Battle(quest.stage))
        {
            return;
        }
        for (auto& enemy : quest.enemies)
        {
            if (!enemy.defeated && enemy.id == victim.GetId() &&
                enemy.generation == victim.state.generation)
            {
                enemy.defeated = true;
                Profiler::Count("quest.act2.encounter_defeats");
                if (Defeated(quest) == static_cast<int>(quest.enemies.size()))
                {
                    quest.stage = quest.stage == LostHouseStage::CaravanBattle
                                      ? LostHouseStage::CaravanLedger
                                      : LostHouseStage::MemorialLedger;
                    world.Log(L"조사 구간의 마수를 격퇴했다. 남겨진 기록을 [E]로 회수하자.",
                              Lena::MessageKind::Quest);
                }
                break;
            }
        }
    }

    void Module::WriteLostHouse(std::ostream& out) const
    {
        const auto& quest = progress.lostHouse;
        out << "ARCANA_LOST_HOUSE_1 " << static_cast<int>(quest.stage) << ' ' << quest.records
            << ' ' << quest.enemies.size() << '\n';
        for (const auto& enemy : quest.enemies)
        {
            out << enemy.id << ' ' << enemy.generation << ' ' << enemy.defeated << '\n';
        }
    }

    bool Module::ReadLostHouse(std::istream& in, LostHouseProgress& result, int step) const
    {
        std::string tag;
        int stage = 0;
        size_t count = 0;
        in >> tag >> stage >> result.records >> count;
        if (!in || tag != "ARCANA_LOST_HOUSE_1" || stage < 0 ||
            stage > static_cast<int>(LostHouseStage::Complete) || count > 3)
        {
            return false;
        }
        result.stage = static_cast<LostHouseStage>(stage);
        const unsigned expected = stage < 2 ? 0 : stage < 5 ? 1 : stage < 9 ? 3 : 7;
        const bool caravan = result.stage == LostHouseStage::CaravanBattle ||
                             result.stage == LostHouseStage::CaravanLedger;
        const bool memorial = result.stage == LostHouseStage::MemorialBattle ||
                              result.stage == LostHouseStage::MemorialLedger;
        const bool cleared = result.stage == LostHouseStage::CaravanLedger ||
                             result.stage == LostHouseStage::MemorialLedger;
        if (result.records != expected || (step < 7 && stage != 0) ||
            (count && !caravan && !memorial) || (count && count != (caravan ? 3u : 2u)) ||
            (cleared && count == 0))
        {
            return false;
        }
        result.enemies.clear();
        std::set<Actor::Id> ids;
        for (size_t i = 0; i < count; ++i)
        {
            RecordEnemy enemy;
            in >> enemy.id >> enemy.generation >> enemy.defeated;
            const auto* p = world.Find(enemy.id);
            if (!in || !p || !p->beast || enemy.generation > 1000000 ||
                !ids.insert(enemy.id).second || (cleared && !enemy.defeated) ||
                result.enemies.size() >= 3)
            {
                return false;
            }
            result.enemies.push_back(enemy);
        }
        return !(Battle(result.stage) && count && Defeated(result) == static_cast<int>(count));
    }
} // namespace Arcana
