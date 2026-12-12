#pragma once

#include "core/IManager.h"
#include "core/Types.h"
#include <nlohmann/json.hpp>
#include <array>
#include <string>
#include <vector>

// [Requirement 6] Economy system: Gold, Inventory, Equipment stats, Shop trading,
// and freely assignable 4-slot consumable quick bar with 0.4s global cooldown.
class EconomyManager : public IManager {
public:
    static constexpr int kQuickItemSlotCount = 4;
    static constexpr float kConsumableGlobalCooldownSec = 0.4f;

    const char* GetName() const override { return "EconomyManager"; }
    bool Init() override;
    void Update(float dt) override;
    void Render() override {}
    void Shutdown() override;

    void Reset();

    int GetGold() const { return m_gold; }
    void AddGold(int amount);
    bool SpendGold(int amount);

    void AddItem(const std::string& itemId, int count = 1);
    bool RemoveItem(const std::string& itemId, int count = 1);
    int GetItemCount(const std::string& itemId) const;
    const std::vector<InventorySlot>& GetInventory() const { return m_inventory; }

    bool BuyItem(const std::string& itemId);
    bool UseOrEquipItem(const std::string& itemId);

    // Freely assignable consumable quick-slot bar (slots 0..3, right-click cycle, 0.4s global CD)
    const std::string& GetQuickItemSlot(int slotIdx) const;
    bool SetQuickItemSlot(int slotIdx, const std::string& itemId, bool showToast = false);
    bool AssignConsumableToSlot(int slotIdx, const std::string& itemId, bool showToast = true);
    int FindQuickItemSlot(const std::string& itemId) const;
    bool AssignConsumableToNextSlot(const std::string& itemId);
    bool CycleQuickItemSlot(int slotIdx);
    bool UseQuickItemSlot(int slotIdx);
    float GetConsumableCooldown() const { return m_consumableCooldownTimer; }
    float GetConsumableCooldownMax() const { return kConsumableGlobalCooldownSec; }
    void ResetConsumableCooldown() { m_consumableCooldownTimer = 0.0f; }

    const std::string& GetEquippedWeaponId() const { return m_equippedWeaponId; }
    const std::string& GetEquippedArmorId() const { return m_equippedArmorId; }

    // Blacksmith equipment enhancement (+0 .. +5, persisted in save)
    static constexpr int kMaxEnhanceLevel = 5;
    int GetWeaponEnhanceLevel() const { return m_weaponEnhanceLevel; }
    int GetArmorEnhanceLevel() const { return m_armorEnhanceLevel; }
    int GetWeaponEnhanceCost() const { return 80 + m_weaponEnhanceLevel * 60; }
    int GetArmorEnhanceCost() const { return 80 + m_armorEnhanceLevel * 60; }
    bool EnhanceWeapon();
    bool EnhanceArmor();

    int GetEquipmentAtkBonus() const;
    int GetEquipmentDefBonus() const;
    int GetEquipmentHpBonus() const;
    std::unordered_map<std::string, float> GetEquipmentBonusStats() const;

    // Memento / Snapshot serialization
    nlohmann::json Serialize() const;
    void Deserialize(const nlohmann::json& j);

private:
#ifdef JANGBAEK_ENABLE_ADMIN_MODE
    friend class AdminToolModule;
#endif
    void PopulateDefaultQuickSlots();

    int m_gold = 0;
    std::vector<InventorySlot> m_inventory;
    std::array<std::string, kQuickItemSlotCount> m_quickItemSlots{};
    float m_consumableCooldownTimer = 0.0f;
    std::string m_equippedWeaponId;
    std::string m_equippedArmorId;
    int m_weaponEnhanceLevel = 0;
    int m_armorEnhanceLevel = 0;
};
