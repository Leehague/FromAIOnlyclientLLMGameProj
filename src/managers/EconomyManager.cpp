#include "managers/EconomyManager.h"
#include "managers/DataManager.h"
#include "managers/EntityManager.h"
#include "managers/QuestManager.h"
#include "managers/SkillManager.h"
#include "managers/SaveManager.h"
#include "core/GameManager.h"

#include <algorithm>

bool EconomyManager::Init() {
    Reset();
    return true;
}

void EconomyManager::Shutdown() {
    m_inventory.clear();
}

void EconomyManager::Reset() {
    const auto& pSpec = GameManager::Get().Data().GetPlayerSpec();
    m_gold = pSpec.startGold;
    m_inventory.clear();
    m_equippedWeaponId.clear();
    m_equippedArmorId.clear();
    m_weaponEnhanceLevel = 0;
    m_armorEnhanceLevel = 0;

    for (const auto& entry : pSpec.startItems) {
        AddItem(entry.itemId, entry.count);
    }
}

void EconomyManager::AddGold(int amount) {
    if (amount <= 0) return;
    m_gold += amount;
}

bool EconomyManager::SpendGold(int amount) {
    if (amount < 0 || m_gold < amount) return false;
    m_gold -= amount;
    return true;
}

void EconomyManager::AddItem(const std::string& itemId, int count) {
    if (count <= 0) return;
    bool updated = false;
    for (auto& slot : m_inventory) {
        if (slot.itemId == itemId) {
            slot.count += count;
            updated = true;
            break;
        }
    }
    if (!updated) {
        m_inventory.push_back(InventorySlot{itemId, count});
    }
    if (const auto* spec = GameManager::Get().Data().GetItemSpec(itemId)) {
        if (spec->passiveRelic) {
            GameManager::Get().Entities().RecalculatePlayerStats();
        }
    }
    GameManager::Get().Quests().SyncItemObjectives();
}

bool EconomyManager::RemoveItem(const std::string& itemId, int count) {
    if (count <= 0) return true;
    for (auto it = m_inventory.begin(); it != m_inventory.end(); ++it) {
        if (it->itemId == itemId) {
            if (it->count < count) return false;
            it->count -= count;
            if (it->count <= 0) {
                m_inventory.erase(it);
            }
            GameManager::Get().Quests().SyncItemObjectives();
            return true;
        }
    }
    return false;
}

int EconomyManager::GetItemCount(const std::string& itemId) const {
    for (const auto& slot : m_inventory) {
        if (slot.itemId == itemId) return slot.count;
    }
    return 0;
}

bool EconomyManager::BuyItem(const std::string& itemId) {
    const auto& data = GameManager::Get().Data();
    const ItemSpec* spec = data.GetItemSpec(itemId);
    if (!spec) return false;
    if (m_gold < spec->price) {
        GameManager::Get().AddToast(data.FormatText("toast.gold_insufficient", {std::to_string(spec->price)}), RED, 2.0f);
        return false;
    }

    // Prevent buying duplicate equipment already owned
    if ((spec->type == ItemType::Weapon || spec->type == ItemType::Armor) && GetItemCount(itemId) > 0) {
        GameManager::Get().AddToast(data.GetText("toast.already_owned_gear"), ORANGE, 2.0f);
        return false;
    }

    SpendGold(spec->price);
    AddItem(itemId, 1);

    // Auto-equip newly bought weapon/armor for smooth RPG flow
    if (spec->type == ItemType::Weapon || spec->type == ItemType::Armor) {
        UseOrEquipItem(itemId);
        GameManager::Get().AddToast(data.FormatText("toast.bought_and_equipped", {spec->name}), GOLD, 2.4f);
    } else {
        GameManager::Get().AddToast(data.FormatText("toast.bought_item", {spec->name}), GREEN, 2.0f);
    }
    GameManager::Get().Save().TriggerAutoSave();
    return true;
}

bool EconomyManager::UseOrEquipItem(const std::string& itemId) {
    if (GetItemCount(itemId) <= 0) return false;
    const auto& data = GameManager::Get().Data();
    const ItemSpec* spec = data.GetItemSpec(itemId);
    if (!spec) return false;

    auto& entities = GameManager::Get().Entities();
    auto& player = entities.GetPlayerMutable();

    if (spec->type == ItemType::Consumable) {
        if (!spec->useSkillId.empty()) {
            if (!GameManager::Get().Skills().CastSkillFromItem(spec->useSkillId)) {
                return false;
            }
            RemoveItem(itemId, 1);
            GameManager::Get().AddToast(data.FormatText("toast.item_skill_used", {spec->name}), Color{130, 238, 205, 255}, 2.4f);
            GameManager::Get().Save().TriggerAutoSave();
            return true;
        }
        if (player.hp >= player.maxHp) {
            GameManager::Get().AddToast(data.GetText("toast.hp_already_full"), SKYBLUE, 1.8f);
            return false;
        }
        RemoveItem(itemId, 1);
        int before = player.hp;
        player.hp = std::min(player.maxHp, player.hp + spec->healHp);
        int healed = player.hp - before;
        GameManager::Get().AddToast(data.FormatText("toast.potion_used", {spec->name, std::to_string(healed)}), LIME, 1.8f);
        return true;
    }
    if (spec->type == ItemType::Weapon) {
        m_equippedWeaponId = itemId;
        entities.RecalculatePlayerStats();
        GameManager::Get().AddToast(data.FormatText("toast.equip_weapon", {spec->name}), GOLD, 2.0f);
        return true;
    }
    if (spec->type == ItemType::Armor) {
        m_equippedArmorId = itemId;
        entities.RecalculatePlayerStats();
        GameManager::Get().AddToast(data.FormatText("toast.equip_armor", {spec->name}), GOLD, 2.0f);
        return true;
    }
    return false;
}

bool EconomyManager::EnhanceWeapon() {
    const auto& data = GameManager::Get().Data();
    if (m_weaponEnhanceLevel >= kMaxEnhanceLevel) {
        GameManager::Get().AddToast(data.GetText("toast.enhance_max"), GOLD, 2.0f);
        return false;
    }
    int cost = GetWeaponEnhanceCost();
    if (!SpendGold(cost)) {
        GameManager::Get().AddToast(data.FormatText("toast.gold_insufficient", {std::to_string(cost)}), RED, 2.0f);
        return false;
    }
    m_weaponEnhanceLevel++;
    GameManager::Get().Entities().RecalculatePlayerStats();
    GameManager::Get().AddToast(
        data.FormatText("toast.enhance_weapon_ok", {std::to_string(m_weaponEnhanceLevel), std::to_string(m_weaponEnhanceLevel * 4)}),
        GOLD, 2.6f);
    GameManager::Get().Save().TriggerAutoSave();
    return true;
}

bool EconomyManager::EnhanceArmor() {
    const auto& data = GameManager::Get().Data();
    if (m_armorEnhanceLevel >= kMaxEnhanceLevel) {
        GameManager::Get().AddToast(data.GetText("toast.enhance_max"), GOLD, 2.0f);
        return false;
    }
    int cost = GetArmorEnhanceCost();
    if (!SpendGold(cost)) {
        GameManager::Get().AddToast(data.FormatText("toast.gold_insufficient", {std::to_string(cost)}), RED, 2.0f);
        return false;
    }
    m_armorEnhanceLevel++;
    GameManager::Get().Entities().RecalculatePlayerStats();
    GameManager::Get().AddToast(
        data.FormatText("toast.enhance_armor_ok", {
            std::to_string(m_armorEnhanceLevel),
            std::to_string(m_armorEnhanceLevel * 2),
            std::to_string(m_armorEnhanceLevel * 15)
        }),
        SKYBLUE, 2.6f);
    GameManager::Get().Save().TriggerAutoSave();
    return true;
}

int EconomyManager::GetEquipmentAtkBonus() const {
    int total = m_weaponEnhanceLevel * 4;
    const auto& data = GameManager::Get().Data();
    if (!m_equippedWeaponId.empty()) {
        if (const auto* w = data.GetItemSpec(m_equippedWeaponId)) total += w->atkBonus;
    }
    if (!m_equippedArmorId.empty()) {
        if (const auto* a = data.GetItemSpec(m_equippedArmorId)) total += a->atkBonus;
    }
    return total;
}

int EconomyManager::GetEquipmentDefBonus() const {
    int total = m_armorEnhanceLevel * 2;
    const auto& data = GameManager::Get().Data();
    if (!m_equippedWeaponId.empty()) {
        if (const auto* w = data.GetItemSpec(m_equippedWeaponId)) total += w->defBonus;
    }
    if (!m_equippedArmorId.empty()) {
        if (const auto* a = data.GetItemSpec(m_equippedArmorId)) total += a->defBonus;
    }
    return total;
}

int EconomyManager::GetEquipmentHpBonus() const {
    int total = m_armorEnhanceLevel * 15;
    const auto& data = GameManager::Get().Data();
    if (!m_equippedWeaponId.empty()) {
        if (const auto* w = data.GetItemSpec(m_equippedWeaponId)) total += w->hpBonus;
    }
    if (!m_equippedArmorId.empty()) {
        if (const auto* a = data.GetItemSpec(m_equippedArmorId)) total += a->hpBonus;
    }
    return total;
}

std::unordered_map<std::string, float> EconomyManager::GetEquipmentBonusStats() const {
    std::unordered_map<std::string, float> total;
    const auto& data = GameManager::Get().Data();
    auto accum = [&](const ItemSpec* spec) {
        if (!spec) return;
        for (const auto& kv : spec->bonusStats) {
            total[kv.first] += kv.second;
        }
    };
    if (!m_equippedWeaponId.empty()) accum(data.GetItemSpec(m_equippedWeaponId));
    if (!m_equippedArmorId.empty())  accum(data.GetItemSpec(m_equippedArmorId));
    for (const auto& slot : m_inventory) {
        if (slot.count <= 0) continue;
        const auto* spec = data.GetItemSpec(slot.itemId);
        if (spec && spec->passiveRelic) {
            accum(spec);
        }
    }
    return total;
}

nlohmann::json EconomyManager::Serialize() const {
    nlohmann::json j;
    j["gold"] = m_gold;
    j["equipped_weapon_id"] = m_equippedWeaponId;
    j["equipped_armor_id"] = m_equippedArmorId;
    j["weapon_enhance_level"] = m_weaponEnhanceLevel;
    j["armor_enhance_level"] = m_armorEnhanceLevel;
    nlohmann::json inv = nlohmann::json::array();
    for (const auto& slot : m_inventory) {
        inv.push_back({{"item_id", slot.itemId}, {"count", slot.count}});
    }
    j["inventory"] = std::move(inv);
    return j;
}

void EconomyManager::Deserialize(const nlohmann::json& j) {
    const auto& data = GameManager::Get().Data();
    m_gold = std::max(0, j.value("gold", data.GetPlayerSpec().startGold));
    m_inventory.clear();
    m_equippedWeaponId.clear();
    m_equippedArmorId.clear();
    m_weaponEnhanceLevel = std::clamp(j.value("weapon_enhance_level", 0), 0, kMaxEnhanceLevel);
    m_armorEnhanceLevel = std::clamp(j.value("armor_enhance_level", 0), 0, kMaxEnhanceLevel);

    auto migrateItemId = [](std::string id) -> std::string {
        if (id == "armor_ashen") return "armor_dragonscale";
        if (id == "ashen_crown") return "sansin_jade";
        return id;
    };

    if (j.contains("inventory") && j["inventory"].is_array()) {
        for (const auto& entry : j["inventory"]) {
            std::string id = migrateItemId(entry.value("item_id", ""));
            int cnt = entry.value("count", 0);
            if (!id.empty() && cnt > 0 && data.GetItemSpec(id) != nullptr) {
                AddItem(id, cnt);
            }
        }
    }

    std::string eqW = migrateItemId(j.value("equipped_weapon_id", ""));
    if (!eqW.empty() && GetItemCount(eqW) > 0 && data.GetItemSpec(eqW) != nullptr) {
        m_equippedWeaponId = eqW;
    }
    std::string eqA = migrateItemId(j.value("equipped_armor_id", ""));
    if (!eqA.empty() && GetItemCount(eqA) > 0 && data.GetItemSpec(eqA) != nullptr) {
        m_equippedArmorId = eqA;
    }
}
