#pragma once

#include "core/IManager.h"
#include "core/Types.h"
#include <nlohmann/json.hpp>
#include <string>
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

    // Finds the most relevant quest to display when talking to an NPC
    std::string FindRelevantQuestForNpc(const std::string& npcId) const;
    bool NpcHasReadyTurnIn(const std::string& npcId) const;
    bool NpcHasAvailableOffer(const std::string& npcId) const;
    bool NpcIsActiveTalkTarget(const std::string& npcId) const;
    bool HasActiveGatherObjective(const std::string& gatherKey) const;

    bool AcceptQuest(const std::string& questId);
    bool CompleteQuest(const std::string& questId);
    void NotifyTargetKilled(const std::string& targetId);
    void NotifyNpcTalked(const std::string& npcId);
    void NotifyGathered(const std::string& gatherKey);
    void NotifyPuzzleSolved(const std::string& puzzleTargetId);
    void NotifyClueFound(const std::string& clueTargetId);
    void NotifyEscortCompleted(const std::string& escortTargetId);
    void NotifyStealthCleared(const std::string& stealthTargetId);
    void NotifyStealthAlerted(const std::string& alertEventId);
    bool IsStealthAlertTriggered(const std::string& alertEventId) const;
    void SyncItemObjectives();

    // Memento / Snapshot serialization (ID-keyed for forward compatibility)
    nlohmann::json Serialize() const;
    void Deserialize(const nlohmann::json& j);

private:
    void NotifyObjectiveProgress(const std::string& objType, const std::string& targetId, int delta = 1);
    QuestProgress* FindProgressMutable(const std::string& questId);
    std::vector<QuestProgress> m_progress;
    std::vector<std::string> m_triggeredAlertEvents;
};
