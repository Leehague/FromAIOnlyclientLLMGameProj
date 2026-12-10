#include "managers/QuestManager.h"
#include "managers/DataManager.h"
#include "managers/EconomyManager.h"
#include "managers/EntityManager.h"
#include "managers/AudioManager.h"
#include "managers/SaveManager.h"
#include "core/GameManager.h"

#include <algorithm>

bool QuestManager::Init() {
    Reset();
    return true;
}

void QuestManager::Shutdown() {
    m_progress.clear();
}

void QuestManager::Reset() {
    m_progress.clear();
    m_triggeredAlertEvents.clear();
    m_worldFlags.clear();
    for (const auto& q : GameManager::Get().Data().GetAllQuests()) {
        QuestProgress qp;
        qp.questId = q.id;
        qp.status = QuestStatus::NotStarted;
        qp.counts.assign(q.objectives.size(), 0);
        m_progress.push_back(std::move(qp));
    }
}

QuestProgress* QuestManager::FindProgressMutable(const std::string& questId) {
    for (auto& qp : m_progress) {
        if (qp.questId == questId) return &qp;
    }
    return nullptr;
}

const QuestProgress* QuestManager::GetQuestProgress(const std::string& questId) const {
    for (const auto& qp : m_progress) {
        if (qp.questId == questId) return &qp;
    }
    return nullptr;
}

QuestStatus QuestManager::GetQuestStatus(const std::string& questId) const {
    const auto* qp = GetQuestProgress(questId);
    return qp ? qp->status : QuestStatus::NotStarted;
}

bool QuestManager::NpcHasReadyTurnIn(const std::string& npcId) const {
    const auto& data = GameManager::Get().Data();
    for (const auto& q : data.GetAllQuests()) {
        if (q.GetTurnInNpcId() == npcId && GetQuestStatus(q.id) == QuestStatus::ReadyToTurnIn) {
            return true;
        }
    }
    return false;
}

bool QuestManager::NpcHasAvailableOffer(const std::string& npcId) const {
    const auto& data = GameManager::Get().Data();
    for (const auto& q : data.GetAllQuests()) {
        if (q.giverNpcId != npcId) continue;
        if (GetQuestStatus(q.id) != QuestStatus::NotStarted) continue;
        if (q.prereqQuestId.empty() || GetQuestStatus(q.prereqQuestId) == QuestStatus::Completed) {
            return true;
        }
    }
    return false;
}

bool QuestManager::NpcIsActiveTalkTarget(const std::string& npcId) const {
    std::string qid;
    size_t oidx = 0;
    return FindActiveTalkObjective(npcId, qid, oidx);
}

bool QuestManager::FindActiveTalkObjective(const std::string& npcId, std::string& outQuestId, size_t& outObjIdx) const {
    auto list = FindAllActiveTalkObjectives(npcId);
    if (list.empty()) return false;
    outQuestId = list[0].questId;
    outObjIdx = list[0].objectiveIndex;
    return true;
}

std::vector<QuestManager::ActiveTalkObjectiveRef> QuestManager::FindAllActiveTalkObjectives(const std::string& npcId) const {
    std::vector<ActiveTalkObjectiveRef> out;
    const auto& data = GameManager::Get().Data();
    for (const auto& qp : m_progress) {
        if (qp.status != QuestStatus::Active) continue;
        const QuestSpec* spec = data.GetQuestSpec(qp.questId);
        if (!spec) continue;
        for (size_t i = 0; i < spec->objectives.size() && i < qp.counts.size(); ++i) {
            if (spec->objectives[i].type == "talk" &&
                spec->objectives[i].targetId == npcId &&
                qp.counts[i] < spec->objectives[i].requiredCount) {
                out.push_back(ActiveTalkObjectiveRef{qp.questId, i});
            }
        }
    }
    return out;
}

bool QuestManager::HasActiveGatherObjective(const std::string& gatherKey) const {
    const auto& data = GameManager::Get().Data();
    for (const auto& qp : m_progress) {
        if (qp.status != QuestStatus::Active) continue;
        const QuestSpec* spec = data.GetQuestSpec(qp.questId);
        if (!spec) continue;
        for (size_t i = 0; i < spec->objectives.size() && i < qp.counts.size(); ++i) {
            if (spec->objectives[i].type == "gather" &&
                spec->objectives[i].targetId == gatherKey &&
                qp.counts[i] < spec->objectives[i].requiredCount) {
                return true;
            }
        }
    }
    return false;
}

bool QuestManager::HasActiveStealthObjective(const std::string& stealthTargetId) const {
    const auto& data = GameManager::Get().Data();
    for (const auto& qp : m_progress) {
        if (qp.status != QuestStatus::Active) continue;
        const QuestSpec* spec = data.GetQuestSpec(qp.questId);
        if (!spec) continue;
        for (size_t i = 0; i < spec->objectives.size() && i < qp.counts.size(); ++i) {
            if (spec->objectives[i].type == "stealth" &&
                spec->objectives[i].targetId == stealthTargetId &&
                qp.counts[i] < spec->objectives[i].requiredCount) {
                return true;
            }
        }
    }
    return false;
}

bool QuestManager::SetWorldFlag(const std::string& flag, const std::string& toastKey) {
    if (flag.empty()) return false;
    bool inserted = m_worldFlags.insert(flag).second;
    if (inserted) {
        if (!toastKey.empty()) {
            const auto& data = GameManager::Get().Data();
            GameManager::Get().AddToast(data.GetText(toastKey), RED, 4.2f);
        }
        GameManager::Get().Entities().RefreshMonsterAggressionStates();
        GameManager::Get().Audio().SyncBgmImmediate();
    }
    return inserted;
}

void QuestManager::ClearWorldFlag(const std::string& flag) {
    if (flag.empty()) return;
    if (m_worldFlags.erase(flag) > 0) {
        GameManager::Get().Entities().RefreshMonsterAggressionStates();
        GameManager::Get().Audio().SyncBgmImmediate();
    }
}

bool QuestManager::HasWorldFlag(const std::string& flag) const {
    return !flag.empty() && m_worldFlags.count(flag) > 0;
}

std::string QuestManager::FindRelevantQuestForNpc(const std::string& npcId) const {
    const auto& data = GameManager::Get().Data();
    // 1. Ready to turn in (uses turnInNpcId if specified, otherwise giverNpcId)
    for (const auto& q : data.GetAllQuests()) {
        if (q.GetTurnInNpcId() == npcId && GetQuestStatus(q.id) == QuestStatus::ReadyToTurnIn) {
            return q.id;
        }
    }
    // 2. Available to accept
    for (const auto& q : data.GetAllQuests()) {
        if (q.giverNpcId != npcId) continue;
        if (GetQuestStatus(q.id) != QuestStatus::NotStarted) continue;
        if (q.prereqQuestId.empty() || GetQuestStatus(q.prereqQuestId) == QuestStatus::Completed) {
            return q.id;
        }
    }
    // 3. Currently active
    for (const auto& q : data.GetAllQuests()) {
        if ((q.giverNpcId == npcId || q.GetTurnInNpcId() == npcId) &&
            GetQuestStatus(q.id) == QuestStatus::Active) {
            return q.id;
        }
    }
    return "";
}

bool QuestManager::AcceptQuest(const std::string& questId) {
    const auto& data = GameManager::Get().Data();
    const QuestSpec* spec = data.GetQuestSpec(questId);
    QuestProgress* qp = FindProgressMutable(questId);
    if (!spec || !qp || qp->status != QuestStatus::NotStarted) return false;

    qp->status = QuestStatus::Active;
    GameManager::Get().AddToast(data.FormatText("toast.quest_accepted", {spec->title}), GOLD, 2.8f);
    if (!spec->onAcceptWorldFlag.empty()) {
        SetWorldFlag(spec->onAcceptWorldFlag, spec->worldFlagToastKey);
    }
    SyncItemObjectives();
    SyncRetroactiveNamedKills(questId);
    GameManager::Get().Save().TriggerAutoSave();
    return true;
}

bool QuestManager::CompleteQuest(const std::string& questId, int choiceIndex) {
    const auto& data = GameManager::Get().Data();
    const QuestSpec* spec = data.GetQuestSpec(questId);
    QuestProgress* qp = FindProgressMutable(questId);
    if (!spec || !qp || qp->status != QuestStatus::ReadyToTurnIn) return false;

    auto& eco = GameManager::Get().Economy();
    auto& ent = GameManager::Get().Entities();

    // Verify and consume any "deliver" item objectives before completing
    for (const auto& obj : spec->objectives) {
        if (obj.type == "deliver" && eco.GetItemCount(obj.targetId) < obj.requiredCount) {
            SyncItemObjectives();
            GameManager::Get().AddToast(data.FormatText("toast.quest_deliver_missing", {obj.targetName}), RED, 2.6f);
            return false;
        }
    }
    for (const auto& obj : spec->objectives) {
        if (obj.type == "deliver") {
            eco.RemoveItem(obj.targetId, obj.requiredCount);
        }
    }

    qp->status = QuestStatus::Completed;

    if (spec->rewardGold > 0) eco.AddGold(spec->rewardGold);
    if (spec->rewardExp > 0) ent.GainExp(spec->rewardExp);
    if (!spec->rewardItemId.empty() && spec->rewardItemCount > 0) {
        eco.AddItem(spec->rewardItemId, spec->rewardItemCount);
    }
    if (spec->rewardStatPoints > 0) {
        ent.GrantStatPoints(spec->rewardStatPoints, false);
    }
    if (!spec->rewardBonusStats.empty()) {
        ent.GrantPermanentBonusStats(spec->rewardBonusStats, true);
    }

    // Moral Choice Resolution (선업 / 악업 Karma sub-quests)
    if (!spec->choices.empty()) {
        size_t idx = (choiceIndex >= 0 && static_cast<size_t>(choiceIndex) < spec->choices.size())
            ? static_cast<size_t>(choiceIndex) : 0;
        const auto& ch = spec->choices[idx];
        if (ch.bonusGold > 0) eco.AddGold(ch.bonusGold);
        if (ch.goodKarmaDelta != 0 || ch.evilKarmaDelta != 0) {
            ent.GrantKarma(ch.goodKarmaDelta, ch.evilKarmaDelta, true);
        }
        if (!ch.resultText.empty()) {
            GameManager::Get().AddToast(ch.resultText, ch.goodKarmaDelta >= ch.evilKarmaDelta ? LIME : ORANGE, 3.6f);
        }
    }

    GameManager::Get().Audio().PlaySfx("sfx_quest_complete");
    GameManager::Get().AddToast(
        data.FormatText("toast.quest_completed", {spec->title, std::to_string(spec->rewardGold)}),
        GOLD, 3.2f);
    if (!spec->onCompleteWorldFlag.empty()) {
        SetWorldFlag(spec->onCompleteWorldFlag, spec->worldFlagToastKey);
    }
    SyncItemObjectives();
    SyncRetroactiveNamedKills(questId);
    GameManager::Get().Save().TriggerAutoSave();
    return true;
}

void QuestManager::MarkQuestReadyOrAutoComplete(QuestProgress& qp, const QuestSpec& spec) {
    const auto& data = GameManager::Get().Data();
    qp.status = QuestStatus::ReadyToTurnIn;
    if (spec.autoComplete && spec.choices.empty()) {
        if (CompleteQuest(spec.id)) {
            if (!spec.dialogueComplete.empty()) {
                GameManager::Get().AddToast(spec.dialogueComplete, LIME, 4.2f);
            }
            return;
        }
    }
    GameManager::Get().AddToast(data.FormatText("toast.quest_ready", {spec.title}), LIME, 3.5f);
}

void QuestManager::NotifyObjectiveProgress(const std::string& objType, const std::string& targetId, int delta) {
    if (delta <= 0) return;
    const auto& data = GameManager::Get().Data();
    for (auto& qp : m_progress) {
        if (qp.status != QuestStatus::Active) continue;
        const QuestSpec* spec = data.GetQuestSpec(qp.questId);
        if (!spec) continue;

        bool changed = false;
        bool allDone = true;
        for (size_t i = 0; i < spec->objectives.size() && i < qp.counts.size(); ++i) {
            const auto& obj = spec->objectives[i];
            if (obj.type == objType && obj.targetId == targetId && qp.counts[i] < obj.requiredCount) {
                qp.counts[i] = std::min(obj.requiredCount, qp.counts[i] + delta);
                changed = true;
                if (objType == "talk") {
                    GameManager::Get().AddToast(
                        data.FormatText("toast.quest_talk_progress", {obj.targetName}), SKYBLUE, 2.4f);
                } else if (objType == "gather") {
                    GameManager::Get().AddToast(
                        data.FormatText("toast.quest_gather_progress", {
                            obj.targetName, std::to_string(qp.counts[i]), std::to_string(obj.requiredCount)
                        }), LIME, 2.2f);
                }
                if (qp.counts[i] >= obj.requiredCount && !obj.rewardItemId.empty() && obj.rewardItemCount > 0) {
                    GameManager::Get().Economy().AddItem(obj.rewardItemId, obj.rewardItemCount);
                    const ItemSpec* rItem = data.GetItemSpec(obj.rewardItemId);
                    std::string itemName = rItem ? rItem->name : obj.rewardItemId;
                    GameManager::Get().AddToast(
                        data.FormatText("toast.quest_obj_item_gift", {itemName, std::to_string(obj.rewardItemCount)}),
                        GOLD, 3.0f);
                }
            }
            if (qp.counts[i] < obj.requiredCount) {
                allDone = false;
            }
        }

        if (changed && allDone) {
            MarkQuestReadyOrAutoComplete(qp, *spec);
        }
    }
}

void QuestManager::NotifyTargetKilled(const std::string& targetId) {
    NotifyObjectiveProgress("kill", targetId, 1);

    // Branching Stealth Resolution: if a stealth objective was compromised (captain alerted),
    // defeating its altKillTargetId (e.g. Podu Captain) completes the stealth objective!
    const auto& data = GameManager::Get().Data();
    for (auto& qp : m_progress) {
        if (qp.status != QuestStatus::Active) continue;
        const QuestSpec* spec = data.GetQuestSpec(qp.questId);
        if (!spec) continue;
        bool changed = false;
        bool allDone = true;
        for (size_t i = 0; i < spec->objectives.size() && i < qp.counts.size(); ++i) {
            const auto& obj = spec->objectives[i];
            if (obj.type == "stealth" && !obj.altKillTargetId.empty() &&
                obj.altKillTargetId == targetId && qp.counts[i] < obj.requiredCount) {
                qp.counts[i] = obj.requiredCount;
                changed = true;
                GameManager::Get().AddToast(data.FormatText("toast.stealth_combat_clear", {obj.targetName}), GOLD, 3.0f);
            }
            if (qp.counts[i] < obj.requiredCount) allDone = false;
        }
        if (changed && allDone) {
            MarkQuestReadyOrAutoComplete(qp, *spec);
        }
    }
}

void QuestManager::NotifyNpcTalked(const std::string& npcId) {
    NotifyObjectiveProgress("talk", npcId, 1);
}

void QuestManager::NotifyNpcTalkedForQuest(const std::string& questId, const std::string& npcId) {
    if (questId.empty()) {
        NotifyNpcTalked(npcId);
        return;
    }
    const auto& data = GameManager::Get().Data();
    QuestProgress* qp = FindProgressMutable(questId);
    if (!qp || qp->status != QuestStatus::Active) return;
    const QuestSpec* spec = data.GetQuestSpec(questId);
    if (!spec) return;

    bool changed = false;
    bool allDone = true;
    for (size_t i = 0; i < spec->objectives.size() && i < qp->counts.size(); ++i) {
        const auto& obj = spec->objectives[i];
        if (obj.type == "talk" && obj.targetId == npcId && qp->counts[i] < obj.requiredCount) {
            qp->counts[i] = std::min(obj.requiredCount, qp->counts[i] + 1);
            changed = true;
            GameManager::Get().AddToast(
                data.FormatText("toast.quest_talk_progress", {obj.targetName}), SKYBLUE, 2.4f);
            if (qp->counts[i] >= obj.requiredCount && !obj.rewardItemId.empty() && obj.rewardItemCount > 0) {
                GameManager::Get().Economy().AddItem(obj.rewardItemId, obj.rewardItemCount);
                const ItemSpec* rItem = data.GetItemSpec(obj.rewardItemId);
                std::string itemName = rItem ? rItem->name : obj.rewardItemId;
                GameManager::Get().AddToast(
                    data.FormatText("toast.quest_obj_item_gift", {itemName, std::to_string(obj.rewardItemCount)}),
                    GOLD, 3.0f);
            }
        }
        if (qp->counts[i] < obj.requiredCount) {
            allDone = false;
        }
    }
    if (changed && allDone) {
        MarkQuestReadyOrAutoComplete(*qp, *spec);
    }
}

void QuestManager::NotifyGathered(const std::string& gatherKey) {
    NotifyObjectiveProgress("gather", gatherKey, 1);
}

void QuestManager::NotifyPuzzleSolved(const std::string& puzzleTargetId) {
    NotifyObjectiveProgress("puzzle", puzzleTargetId, 1);
}

void QuestManager::NotifyClueFound(const std::string& clueTargetId) {
    NotifyObjectiveProgress("clue", clueTargetId, 1);
}

void QuestManager::NotifyEscortCompleted(const std::string& escortTargetId) {
    NotifyObjectiveProgress("escort", escortTargetId, 1);
}

void QuestManager::NotifyStealthCleared(const std::string& stealthTargetId) {
    const auto& data = GameManager::Get().Data();
    for (const auto& q : data.GetAllQuests()) {
        if (GetQuestStatus(q.id) != QuestStatus::Active) continue;
        for (const auto& obj : q.objectives) {
            if (obj.type == "stealth" && obj.targetId == stealthTargetId) {
                if (!obj.alertEventId.empty() && IsStealthAlertTriggered(obj.alertEventId)) {
                    GameManager::Get().AddToast(data.GetText("toast.stealth_must_defeat_captain"), RED, 2.8f);
                    return;
                }
            }
        }
    }
    NotifyObjectiveProgress("stealth", stealthTargetId, 1);
}

void QuestManager::NotifyStealthAlerted(const std::string& alertEventId) {
    if (alertEventId.empty()) return;
    if (!IsStealthAlertTriggered(alertEventId)) {
        m_triggeredAlertEvents.push_back(alertEventId);
    }
}

bool QuestManager::IsStealthAlertTriggered(const std::string& alertEventId) const {
    return std::find(m_triggeredAlertEvents.begin(), m_triggeredAlertEvents.end(), alertEventId) != m_triggeredAlertEvents.end();
}

void QuestManager::SyncItemObjectives() {
    const auto& data = GameManager::Get().Data();
    const auto& eco = GameManager::Get().Economy();
    for (auto& qp : m_progress) {
        if (qp.status != QuestStatus::Active && qp.status != QuestStatus::ReadyToTurnIn) continue;
        const QuestSpec* spec = data.GetQuestSpec(qp.questId);
        if (!spec) continue;

        bool hasDeliver = false;
        bool allDone = true;
        for (size_t i = 0; i < spec->objectives.size() && i < qp.counts.size(); ++i) {
            const auto& obj = spec->objectives[i];
            if (obj.type == "deliver") {
                hasDeliver = true;
                qp.counts[i] = std::min(obj.requiredCount, eco.GetItemCount(obj.targetId));
            }
            if (qp.counts[i] < obj.requiredCount) {
                allDone = false;
            }
        }
        if (!hasDeliver) continue;

        if (qp.status == QuestStatus::Active && allDone) {
            MarkQuestReadyOrAutoComplete(qp, *spec);
        } else if (qp.status == QuestStatus::ReadyToTurnIn && !allDone) {
            qp.status = QuestStatus::Active;
        }
    }
}

void QuestManager::SyncRetroactiveNamedKills(const std::string& questId) {
    const auto& data = GameManager::Get().Data();
    const auto& ent = GameManager::Get().Entities();
    for (auto& qp : m_progress) {
        if (qp.status != QuestStatus::Active) continue;
        if (!questId.empty() && qp.questId != questId) continue;
        const QuestSpec* spec = data.GetQuestSpec(qp.questId);
        if (!spec) continue;

        bool changed = false;
        bool allDone = true;
        std::string matchedNamedName;
        for (size_t i = 0; i < spec->objectives.size() && i < qp.counts.size(); ++i) {
            const auto& obj = spec->objectives[i];
            if (qp.counts[i] < obj.requiredCount) {
                std::string matchedId;
                if (obj.type == "kill" && ent.IsNamedMonsterDefeated(obj.targetId)) {
                    matchedId = obj.targetId;
                } else if (obj.type == "stealth" && !obj.altKillTargetId.empty() &&
                           ent.IsNamedMonsterDefeated(obj.altKillTargetId)) {
                    matchedId = obj.altKillTargetId;
                }
                if (!matchedId.empty()) {
                    qp.counts[i] = obj.requiredCount;
                    changed = true;
                    if (const MonsterSpec* msp = data.GetMonsterSpec(matchedId)) {
                        matchedNamedName = msp->name;
                    } else {
                        matchedNamedName = obj.targetName;
                    }
                }
            }
            if (qp.counts[i] < obj.requiredCount) {
                allDone = false;
            }
        }
        if (changed) {
            GameManager::Get().AddToast(
                data.FormatText("toast.quest_retroactive_named_clear", {matchedNamedName}),
                GOLD, 3.4f);
            if (allDone) {
                MarkQuestReadyOrAutoComplete(qp, *spec);
            }
        }
    }
}

static std::string QuestStatusToString(QuestStatus st) {
    switch (st) {
        case QuestStatus::Active:        return "active";
        case QuestStatus::ReadyToTurnIn: return "ready";
        case QuestStatus::Completed:     return "completed";
        default:                         return "not_started";
    }
}

static QuestStatus StringToQuestStatus(const std::string& s) {
    if (s == "active")    return QuestStatus::Active;
    if (s == "ready")     return QuestStatus::ReadyToTurnIn;
    if (s == "completed") return QuestStatus::Completed;
    return QuestStatus::NotStarted;
}

nlohmann::json QuestManager::Serialize() const {
    nlohmann::json j = nlohmann::json::object();
    for (const auto& qp : m_progress) {
        j[qp.questId] = {
            {"status", QuestStatusToString(qp.status)},
            {"counts", qp.counts}
        };
    }
    nlohmann::json flagsArr = nlohmann::json::array();
    for (const auto& fl : m_worldFlags) {
        flagsArr.push_back(fl);
    }
    j["_world_flags"] = flagsArr;
    return j;
}

void QuestManager::Deserialize(const nlohmann::json& j) {
    Reset();
    if (!j.is_object()) return;

    if (j.contains("_world_flags") && j["_world_flags"].is_array()) {
        for (const auto& fl : j["_world_flags"]) {
            if (fl.is_string()) {
                m_worldFlags.insert(fl.get<std::string>());
            }
        }
    }

    const auto& data = GameManager::Get().Data();
    for (auto& qp : m_progress) {
        const nlohmann::json* savedPtr = nullptr;
        if (j.contains(qp.questId) && j[qp.questId].is_object()) {
            savedPtr = &j[qp.questId];
        } else if (qp.questId == "q3_dokkaebi_king" && j.contains("q3_ashen_lord") && j["q3_ashen_lord"].is_object()) {
            // Backward-compatible save migration for renamed boss quest ID
            savedPtr = &j["q3_ashen_lord"];
        }
        if (!savedPtr) continue;
        const auto& saved = *savedPtr;
        qp.status = StringToQuestStatus(saved.value("status", "not_started"));

        const QuestSpec* spec = data.GetQuestSpec(qp.questId);
        if (saved.contains("counts") && saved["counts"].is_array()) {
            const auto& arr = saved["counts"];
            for (size_t i = 0; i < qp.counts.size() && i < arr.size(); ++i) {
                int c = std::max(0, arr[i].get<int>());
                if (spec && i < spec->objectives.size()) {
                    c = std::min(c, spec->objectives[i].requiredCount);
                }
                qp.counts[i] = c;
            }
        }
    }
}
