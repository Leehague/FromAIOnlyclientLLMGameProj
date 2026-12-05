#pragma once

#include "core/IManager.h"
#include "core/Types.h"
#include <nlohmann/json.hpp>
#include <string>
#include <unordered_set>
#include <vector>

// [Requirement 6] Quest state machine: Accept, track kill objectives, turn in & grant rewards.
class QuestManager : public IManager {
public:
    const char* GetName() const override { return "QuestManager"; }
    bool Init() override;
    void Update(float dt) override {}
    void Render() override {}
    void Shutdown() override;

    void Reset();

    QuestStatus GetQuestStatus(const std::string& questId) const;
    const QuestProgress* GetQuestProgress(const std::string& questId) const;
    const std::vector<QuestProgress>& GetAllProgress() const { return m_progress; }

    struct ActiveTalkObjectiveRef {
        std::string questId;
        size_t objectiveIndex = 0;
    };

    // Finds the most relevant quest to display when talking to an NPC
    std::string FindRelevantQuestForNpc(const std::string& npcId) const;
    bool NpcHasReadyTurnIn(const std::string& npcId) const;
    bool NpcHasAvailableOffer(const std::string& npcId) const;
    bool NpcIsActiveTalkTarget(const std::string& npcId) const;
    bool FindActiveTalkObjective(const std::string& npcId, std::string& outQuestId, size_t& outObjIdx) const;
    std::vector<ActiveTalkObjectiveRef> FindAllActiveTalkObjectives(const std::string& npcId) const;
    bool HasActiveGatherObjective(const std::string& gatherKey) const;
    bool HasActiveStealthObjective(const std::string& stealthTargetId) const;

    // World Trigger Flags (data-driven state shifts such as "hanyang_curfew_alert")
    bool SetWorldFlag(const std::string& flag, const std::string& toastKey = "");
    void ClearWorldFlag(const std::string& flag);
    bool HasWorldFlag(const std::string& flag) const;
    const std::unordered_set<std::string>& GetWorldFlags() const { return m_worldFlags; }

    bool AcceptQuest(const std::string& questId);
    bool CompleteQuest(const std::string& questId, int choiceIndex = -1);
    void NotifyTargetKilled(const std::string& targetId);
    void NotifyNpcTalked(const std::string& npcId);
    void NotifyNpcTalkedForQuest(const std::string& questId, const std::string& npcId);
    void NotifyGathered(const std::string& gatherKey);
    void NotifyPuzzleSolved(const std::string& puzzleTargetId);
    void NotifyClueFound(const std::string& clueTargetId);
    void NotifyEscortCompleted(const std::string& escortTargetId);
    void NotifyStealthCleared(const std::string& stealthTargetId);
    void NotifyStealthAlerted(const std::string& alertEventId);
    bool IsStealthAlertTriggered(const std::string& alertEventId) const;
    void SyncItemObjectives();
    void SyncRetroactiveNamedKills(const std::string& questId = "");

    // Memento / Snapshot serialization (ID-keyed for forward compatibility)
    nlohmann::json Serialize() const;
    void Deserialize(const nlohmann::json& j);

private:
    void MarkQuestReadyOrAutoComplete(QuestProgress& qp, const QuestSpec& spec);
    void NotifyObjectiveProgress(const std::string& objType, const std::string& targetId, int delta = 1);
    QuestProgress* FindProgressMutable(const std::string& questId);
    std::vector<QuestProgress> m_progress;
    std::vector<std::string> m_triggeredAlertEvents;
    std::unordered_set<std::string> m_worldFlags;
};
