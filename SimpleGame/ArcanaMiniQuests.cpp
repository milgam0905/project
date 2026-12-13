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
#include <set>

namespace Arcana
{
    namespace
    {
        bool Available(const Lena::Person* p)
        {
            return p && !p->state.dead && !p->state.detained && !p->state.surrendered;
        }

        bool Eligible(const Lena::Person* p)
        {
            // Preserve authored story contacts, guards, travelling merchants and the lord.
            return Available(p) && p->species == Lena::Species::Human && p->settlement >= 0 &&
                   p->settlement < 5 && !p->courier && p->role != Lena::Role::Bandit &&
                   p->role != Lena::Role::Guard && p->household >= 0 &&
                   p->key.find(":resident:") != std::string::npos &&
                   p->key != "arcana:" + Villages()[p->settlement].id + ":resident:4";
        }

        unsigned Random(MiniQuestBoard& board, unsigned limit)
        {
            board.random = board.random * 1664525u + 1013904223u;
            return limit ? (board.random >> 8) % limit : 0;
        }

        const wchar_t* KindName(MiniQuestKind kind)
        {
            switch (kind)
            {
            case MiniQuestKind::Hunt:
                return L"마을 외곽의 마수";
            case MiniQuestKind::Letter:
                return L"답장을 기다리는 편지";
            default:
                return L"이웃에게 보낼 보급 꾸러미";
            }
        }
    } // namespace

    float MiniQuestChance(float waitingSeconds)
    {
        return .01f + .24f * std::clamp(waitingSeconds / 600.f, 0.f, 1.f);
    }

    int Module::MiniQuestMarker(const Lena::Person& p) const
    {
        if (!Available(&p))
        {
            return 0;
        }
        int marker = 0;
        for (const auto& q : progress.miniQuests.quests)
        {
            if (q.giver == p.GetId())
            {
                marker = std::max(marker,
                                  q.status == MiniQuestStatus::Offered ? 2
                                  : q.status == MiniQuestStatus::Ready ? 3
                                                                       : 1);
            }
            if (q.recipient == p.GetId() && q.status == MiniQuestStatus::Active)
            {
                marker = 3;
            }
        }
        return marker;
    }

    bool Module::MiniQuestDuty(const Lena::Person& p) const
    {
        return MiniQuestMarker(p) != 0;
    }

    bool Module::DecideMiniQuest(Lena::Person& p)
    {
        if (MiniQuestDuty(p) && p.state.threatSeconds <= 0 && p.state.health > 25 &&
            p.state.hunger < 90 && p.state.thirst < 90 && p.state.report == 0 && p.state.fear < 80)
        {
            world.SetAction(p, Lena::Action::Work);
            return true;
        }
        return false;
    }

    bool Module::CreateMiniQuest(int village)
    {
        auto& board = progress.miniQuests;
        if (std::count_if(board.quests.begin(),
                          board.quests.end(),
                          [&](const MiniQuest& q)
                          {
                              return q.village == village;
                          }) >= 2)
        {
            return false;
        }
        auto busy = [&](Actor::Id id)
        {
            return std::any_of(board.quests.begin(),
                               board.quests.end(),
                               [&](const MiniQuest& q)
                               {
                                   return q.giver == id;
                               });
        };
        std::vector<Lena::Person*> givers, recipients;
        for (auto id : world.people)
        {
            auto* p = world.Find(id);
            if (Eligible(p) && !progress.events.assignments.count(id))
            {
                recipients.push_back(p);
                if (p->settlement == village && !busy(id))
                {
                    givers.push_back(p);
                }
            }
        }
        if (givers.empty())
        {
            Profiler::Count("quest.mini.generation_deferred_no_npc");
            return false;
        }
        auto* giver = givers[Random(board, static_cast<unsigned>(givers.size()))];
        MiniQuest quest;
        quest.id = board.nextId;
        quest.village = village;
        quest.giver = giver->GetId();
        quest.kind = static_cast<MiniQuestKind>(Random(board, 3));
        const bool hunting =
            std::any_of(board.quests.begin(),
                        board.quests.end(),
                        [&](const MiniQuest& q)
                        {
                            return q.village == village && q.kind == MiniQuestKind::Hunt;
                        });
        if (quest.kind == MiniQuestKind::Hunt && hunting)
        {
            quest.kind = MiniQuestKind::Letter;
        }
        if (quest.kind == MiniQuestKind::Parcel && giver->state.food < 1)
        {
            quest.kind = MiniQuestKind::Letter;
        }
        if (quest.kind != MiniQuestKind::Hunt)
        {
            std::vector<Lena::Person*> preferred;
            for (auto* p : recipients)
            {
                if (p != giver && (quest.kind == MiniQuestKind::Letter ? p->settlement != village
                                                                       : p->settlement == village))
                {
                    preferred.push_back(p);
                }
            }
            if (preferred.empty())
            {
                for (auto* p : recipients)
                {
                    if (p != giver)
                    {
                        preferred.push_back(p);
                    }
                }
            }
            if (preferred.empty())
            {
                quest.kind = MiniQuestKind::Hunt;
                if (hunting)
                {
                    return false;
                }
            }
            else
            {
                quest.recipient =
                    preferred[Random(board, static_cast<unsigned>(preferred.size()))]->GetId();
            }
        }
        quest.required = quest.kind == MiniQuestKind::Hunt ? 3 : 1;
        quest.cargo = quest.kind != MiniQuestKind::Hunt;
        if (quest.kind == MiniQuestKind::Parcel)
        {
            giver->state.food -= 1;
        }
        const float requested = quest.kind == MiniQuestKind::Hunt ? 12.f : 8.f;
        quest.reward =
            static_cast<float>(std::min(static_cast<double>(requested), Town(village).treasury));
        Town(village).treasury -= quest.reward;
        ++board.nextId;
        board.quests.push_back(quest);
        giver->state.decision = 0;
        if (auto* recipient = world.Find(quest.recipient))
        {
            recipient->state.decision = 0;
        }
        Profiler::Count("quest.mini.generated");
        return true;
    }

    void Module::CancelMiniQuest(const MiniQuest& q)
    {
        Town(q.village).treasury += q.reward;
        if (q.kind == MiniQuestKind::Parcel && q.cargo)
        {
            auto* owner =
                q.status == MiniQuestStatus::Offered ? world.Find(q.giver) : &world.Player();
            if (owner)
            {
                owner->state.food += 1;
            }
        }
        if (q.status != MiniQuestStatus::Offered)
        {
            world.Log(std::wstring(KindName(q.kind)) +
                          L": 관련 NPC의 사망 또는 행동 불능으로 의뢰가 취소되었다.",
                      Lena::MessageKind::Quest);
        }
        Profiler::Count("quest.mini.cancelled");
    }

    void Module::UpdateMiniQuests(float dt)
    {
        auto& board = progress.miniQuests;
        board.pulse += dt;
        if (board.pulse < 1)
        {
            return;
        }
        Profiler::Scope scope("quest.mini.update");
        const float seconds = board.pulse;
        board.pulse = 0;
        for (auto it = board.quests.begin(); it != board.quests.end();)
        {
            if (!Available(world.Find(it->giver)) ||
                (it->recipient && !Available(world.Find(it->recipient))))
            {
                CancelMiniQuest(*it);
                it = board.quests.erase(it);
            }
            else
            {
                ++it;
            }
        }
        for (int village = 0; village < 5; ++village)
        {
            const auto count = std::count_if(board.quests.begin(),
                                             board.quests.end(),
                                             [&](const MiniQuest& q)
                                             {
                                                 return q.village == village;
                                             });
            if (count >= 2)
            {
                board.waiting[village] = board.roll[village] = 0;
                const auto prefix = "quest.mini.village_" + std::to_string(village);
                Profiler::Gauge((prefix + ".waiting_seconds").c_str(), 0);
                Profiler::Gauge((prefix + ".chance_per_roll").c_str(), 0);
                Profiler::Gauge((prefix + ".live_count").c_str(), 2);
                continue;
            }
            board.waiting[village] = std::min(600.f, board.waiting[village] + seconds);
            board.roll[village] += seconds;
            if (board.waiting[village] >= 600 || board.roll[village] >= 10)
            {
                board.roll[village] = 0;
                const bool forced = board.waiting[village] >= 600;
                if ((forced || Random(board, 1000000) <
                                   static_cast<unsigned>(MiniQuestChance(board.waiting[village]) *
                                                         1000000)) &&
                    CreateMiniQuest(village))
                {
                    board.waiting[village] = 0;
                    if (forced)
                    {
                        Profiler::Count("quest.mini.forced_after_ten_minutes");
                    }
                }
            }
            const auto prefix = "quest.mini.village_" + std::to_string(village);
            Profiler::Gauge((prefix + ".waiting_seconds").c_str(), board.waiting[village]);
            Profiler::Gauge((prefix + ".chance_per_roll").c_str(),
                            MiniQuestChance(board.waiting[village]));
            Profiler::Gauge((prefix + ".live_count").c_str(),
                            static_cast<double>(std::count_if(board.quests.begin(),
                                                              board.quests.end(),
                                                              [&](const MiniQuest& q)
                                                              {
                                                                  return q.village == village;
                                                              })));
        }
        Profiler::Gauge("quest.mini.live_count", static_cast<double>(board.quests.size()));
    }

    bool Module::InteractMiniQuest()
    {
        auto& quests = progress.miniQuests.quests;
        auto reachable = [&](Actor::Id id)
        {
            const auto* p = world.Find(id);
            return Available(p) && !p->indoors && !Sheltering(*p) && Near(p->Position(), 2.f);
        };
        // Returning a completed request takes precedence over accepting another nearby offer.
        for (auto it = quests.begin(); it != quests.end(); ++it)
        {
            if (it->status == MiniQuestStatus::Ready && reachable(it->giver))
            {
                world.Player().state.coins += it->reward;
                world.Log(std::wstring(KindName(it->kind)) + L" 완료: 보상 " +
                              std::to_wstring(static_cast<int>(it->reward)) + L"골드.",
                          Lena::MessageKind::Quest);
                quests.erase(it);
                Profiler::Count("quest.mini.completed");
                return true;
            }
        }
        for (auto& q : quests)
        {
            if (q.status == MiniQuestStatus::Active && q.kind != MiniQuestKind::Hunt &&
                reachable(q.recipient))
            {
                if (q.kind == MiniQuestKind::Parcel)
                {
                    world.Find(q.recipient)->state.food += 1;
                }
                q.cargo = false;
                q.count = 1;
                q.status = MiniQuestStatus::Ready;
                world.Log(L"배달을 마쳤다. 의뢰인에게 돌아가 [E]로 보상을 받자.",
                          Lena::MessageKind::Quest);
                Profiler::Count("quest.mini.delivered");
                return true;
            }
        }
        for (auto& q : quests)
        {
            if (q.status == MiniQuestStatus::Offered && reachable(q.giver))
            {
                q.status = MiniQuestStatus::Active;
                world.Log(world.Find(q.giver)->displayName + L": 부탁을 맡아주겠나? " +
                              std::wstring(KindName(q.kind)) +
                              L" 의뢰 수락. [J]에서 [Q/E]로 상세 확인.",
                          Lena::MessageKind::Dialogue);
                Profiler::Count("quest.mini.accepted");
                return true;
            }
        }
        return false;
    }

    void Module::MiniQuestDeath(const Lena::Person& victim)
    {
        if (!victim.beast || !victim.state.playerCredit)
        {
            return;
        }
        const int village = Location(victim.Position(), 1e9f);
        for (auto& q : progress.miniQuests.quests)
        {
            if (q.kind == MiniQuestKind::Hunt && q.status == MiniQuestStatus::Active &&
                q.village == village)
            {
                q.count = std::min(q.required, q.count + 1);
                if (q.count == q.required)
                {
                    q.status = MiniQuestStatus::Ready;
                    world.Log(L"마수 처치 의뢰 달성. 의뢰인에게 돌아가 보상을 받자.",
                              Lena::MessageKind::Quest);
                }
                Profiler::Count("quest.mini.hunt_credits");
            }
        }
    }

    const MiniQuest* Module::MiniQuestPage(size_t page) const
    {
        if (!page)
        {
            return nullptr;
        }
        for (const auto& q : progress.miniQuests.quests)
        {
            if (q.status != MiniQuestStatus::Offered && --page == 0)
            {
                return &q;
            }
        }
        return nullptr;
    }

    size_t Module::QuestPageCount() const
    {
        return 1 + static_cast<size_t>(std::count_if(progress.miniQuests.quests.begin(),
                                                     progress.miniQuests.quests.end(),
                                                     [](const MiniQuest& q)
                                                     {
                                                         return q.status !=
                                                                MiniQuestStatus::Offered;
                                                     }));
    }

    std::wstring Module::QuestPageTitle(size_t page) const
    {
        const auto* q = MiniQuestPage(page);
        return q ? L"미니 퀘스트 · " + std::wstring(KindName(q->kind)) : QuestTitle();
    }

    std::vector<std::wstring> Module::QuestPageJournal(size_t page) const
    {
        const auto* q = MiniQuestPage(page);
        if (!q)
        {
            return QuestJournal();
        }
        const auto* giver = world.Find(q->giver);
        const auto* recipient = world.Find(q->recipient);
        std::vector<std::wstring> rows = {
            L"의뢰 마을: " + Villages()[q->village].name,
            L"의뢰인: " + (giver ? giver->displayName : L"알 수 없음"),
            L"보상: " + std::to_wstring(static_cast<int>(q->reward)) + L"골드",
            L"진행: " + std::to_wstring(q->count) + L" / " + std::to_wstring(q->required)};
        if (q->status == MiniQuestStatus::Ready)
        {
            rows.push_back(L"목표 달성. 의뢰인에게 돌아가 [E]로 완료하세요.");
        }
        else if (q->kind == MiniQuestKind::Hunt)
        {
            rows.push_back(Villages()[q->village].name + L" 권역의 마수 3마리를 처치하세요.");
            rows.push_back(L"직접 전투에 기여한 처치만 집계됩니다. 일반 야생동물은 제외됩니다.");
        }
        else
        {
            rows.push_back(L"받는 사람: " + (recipient ? recipient->displayName : L"알 수 없음"));
            if (recipient)
            {
                rows.push_back(L"목적지: " + Villages()[recipient->settlement].name);
            }
            rows.push_back(q->kind == MiniQuestKind::Letter ? L"소지품: 봉인된 편지 1통"
                                                            : L"소지품: 보급 꾸러미 1개 (식량 1)");
            rows.push_back(L"받는 사람에게 직접 다가가 [E]로 전달하세요.");
        }
        return rows;
    }

    bool Module::MiniQuestMapTarget(size_t page, RenderPoint& point) const
    {
        const auto* q = MiniQuestPage(page);
        if (!q)
        {
            return false;
        }
        if (q->kind == MiniQuestKind::Hunt && q->status == MiniQuestStatus::Active)
        {
            return false;
        }
        const auto* p = world.Find(q->status == MiniQuestStatus::Ready ? q->giver : q->recipient);
        if (!p)
        {
            return false;
        }
        point = p->indoors ? p->home : p->Position();
        return true;
    }

    void Module::WriteMiniQuests(std::ostream& out) const
    {
        const auto& b = progress.miniQuests;
        out << "ARCANA_MINI_QUESTS_1 " << b.nextId << ' ' << b.random << ' ' << b.pulse << '\n';
        for (int i = 0; i < 5; ++i)
        {
            out << b.waiting[i] << ' ' << b.roll[i] << '\n';
        }
        out << b.quests.size() << '\n';
        for (const auto& q : b.quests)
        {
            out << q.id << ' ' << q.village << ' ' << q.giver << ' ' << q.recipient << ' '
                << static_cast<int>(q.kind) << ' ' << static_cast<int>(q.status) << ' ' << q.count
                << ' ' << q.required << ' ' << q.reward << ' ' << q.cargo << '\n';
        }
    }

    bool Module::ReadMiniQuests(std::istream& in, MiniQuestBoard& b) const
    {
        std::string tag;
        size_t count = 0;
        in >> tag >> b.nextId >> b.random >> b.pulse;
        if (!in || tag != "ARCANA_MINI_QUESTS_1" || b.nextId == 0 || b.nextId > 1000000000 ||
            !std::isfinite(b.pulse) || b.pulse < 0 || b.pulse >= 1.1f)
        {
            return false;
        }
        for (int i = 0; i < 5; ++i)
        {
            in >> b.waiting[i] >> b.roll[i];
            if (!in || !std::isfinite(b.waiting[i]) || b.waiting[i] < 0 || b.waiting[i] > 600 ||
                !std::isfinite(b.roll[i]) || b.roll[i] < 0 || b.roll[i] >= 10.1f)
            {
                return false;
            }
        }
        in >> count;
        if (!in || count > 10)
        {
            return false;
        }
        b.quests.clear();
        std::set<std::uint64_t> ids;
        std::set<Actor::Id> participants;
        std::array<unsigned, 5> population{}, hunting{};
        for (size_t i = 0; i < count; ++i)
        {
            MiniQuest q;
            int kind = 0, status = 0;
            in >> q.id >> q.village >> q.giver >> q.recipient >> kind >> status >> q.count >>
                q.required >> q.reward >> q.cargo;
            const auto* giver = world.Find(q.giver);
            const auto* recipient = world.Find(q.recipient);
            if (!in || q.id == 0 || q.id >= b.nextId || !ids.insert(q.id).second || q.village < 0 ||
                q.village >= 5 || kind < 0 || kind > 2 || status < 0 || status > 2 || !giver ||
                giver->species != Lena::Species::Human || giver->settlement != q.village ||
                !participants.insert(q.giver).second || ++population[q.village] > 2 ||
                !std::isfinite(q.reward) || q.reward < 0 || q.reward > 12)
            {
                return false;
            }
            q.kind = static_cast<MiniQuestKind>(kind);
            q.status = static_cast<MiniQuestStatus>(status);
            const bool hunt = q.kind == MiniQuestKind::Hunt;
            const bool ready = q.status == MiniQuestStatus::Ready;
            if (q.required != (hunt ? 3u : 1u) || q.count > q.required ||
                (ready != (q.count == q.required)) ||
                (q.status == MiniQuestStatus::Offered && q.count != 0) ||
                (hunt && (q.recipient != 0 || q.cargo || ++hunting[q.village] > 1)) ||
                (!hunt && (!recipient || recipient->species != Lena::Species::Human ||
                           recipient->settlement < 0 || recipient->settlement >= 5 ||
                           q.recipient == q.giver || q.cargo == ready)))
            {
                return false;
            }
            b.quests.push_back(q);
        }
        return true;
    }
} // namespace Arcana
