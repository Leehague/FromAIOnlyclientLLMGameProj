#include "managers/EconomyManager.h"
#include "managers/DataManager.h"
#include "managers/EntityManager.h"
#include "managers/QuestManager.h"
#include "managers/SkillManager.h"
#include "managers/SaveManager.h"
#include "managers/AudioManager.h"
#include "core/GameManager.h"

#include <algorithm>

bool EconomyManager::Init() {
    Reset();
    return true;
}

void EconomyManager::Update(float dt) {
    if (m_consumableCooldownTimer > 0.0f) {
        m_consumableCooldownTimer = std::max(0.0f, m_consumableCooldownTimer - dt);
    }
}

void EconomyManager::Shutdown() {
    m_inventory.clear();
}

void EconomyManager::PopulateDefaultQuickSlots() {
    m_quickItemSlots.fill("");
    const auto& data = GameManager::Get().Data();
    int idx = 0;
    for (const auto& item : data.GetAllItems()) {
        if (item.type != ItemType::Consumable) continue;
        if (idx >= kQuickItemSlotCount) break;
        m_quickItemSlots[static_cast<size_t>(idx++)] = item.id;
    }
}

void EconomyManager::Reset() {
    const auto& pSpec = GameManager::Get().Data().GetPlayerSpec();
    m_gold = pSpec.startGold;
    m_inventory.clear();
    m_equippedWeaponId.clear();
    m_equippedArmorId.clear();
    m_weaponEnhanceLevel = 0;
    m_armorEnhanceLevel = 0;
    m_consumableCooldownTimer = 0.0f;
    PopulateDefaultQuickSlots();

    for (const auto& entry : pSpec.startItems) {
        AddItem(entry.itemId, entry.count);
    }
}

void EconomyManager::AddGold(int amount) {
    if (amount <= 0) return;
    m_gold += amount;
}

void EconomyManager::DevAdjustGold(int delta) {
    m_gold = std::max(0, m_gold + delta);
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
    GameManager::Get().Audio().PlaySfx("sfx_coin");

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
        if (m_consumableCooldownTimer > 0.0f) {
            return false;
        }
        if (!spec->useSkillId.empty()) {
            if (!GameManager::Get().Skills().CastSkillFromItem(spec->useSkillId)) {
                return false;
            }
            RemoveItem(itemId, 1);
            m_consumableCooldownTimer = kConsumableGlobalCooldownSec;
            GameManager::Get().AddToast(data.FormatText("toast.item_skill_used", {spec->name}), Color{130, 238, 205, 255}, 2.4f);
            GameManager::Get().Save().TriggerAutoSave();
            return true;
        }
        if (player.hp >= player.maxHp) {
            GameManager::Get().AddToast(data.GetText("toast.hp_already_full"), SKYBLUE, 1.8f);
            return false;
        }
        RemoveItem(itemId, 1);
        m_consumableCooldownTimer = kConsumableGlobalCooldownSec;
        int before = player.hp;
        player.hp = std::min(player.maxHp, player.hp + spec->healHp);
        int healed = player.hp - before;
        GameManager::Get().Audio().PlaySfx("sfx_potion_drink");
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

const std::string& EconomyManager::GetQuickItemSlot(int slotIdx) const {
    static const std::string kEmpty;
    if (slotIdx < 0 || slotIdx >= kQuickItemSlotCount) return kEmpty;
    return m_quickItemSlots[static_cast<size_t>(slotIdx)];
}

bool EconomyManager::SetQuickItemSlot(int slotIdx, const std::string& itemId, bool showToast) {
    if (slotIdx < 0 || slotIdx >= kQuickItemSlotCount) return false;
    const auto& data = GameManager::Get().Data();
    if (!itemId.empty()) {
        const ItemSpec* spec = data.GetItemSpec(itemId);
        if (!spec || spec->type != ItemType::Consumable) return false;
    }
    m_quickItemSlots[static_cast<size_t>(slotIdx)] = itemId;
    if (showToast && !itemId.empty()) {
        if (const ItemSpec* spec = data.GetItemSpec(itemId)) {
            GameManager::Get().AddToast(
                data.FormatText("toast.quick_item_assigned", {std::to_string(slotIdx + 1), spec->name}),
                GOLD, 1.8f);
        }
    }
    return true;
}

bool EconomyManager::AssignConsumableToSlot(int slotIdx, const std::string& itemId, bool showToast) {
    if (slotIdx < 0 || slotIdx >= kQuickItemSlotCount) return false;
    const auto& data = GameManager::Get().Data();

    if (itemId.empty()) {
        if (m_quickItemSlots[static_cast<size_t>(slotIdx)].empty()) return false;
        m_quickItemSlots[static_cast<size_t>(slotIdx)].clear();
        if (showToast) {
            GameManager::Get().AddToast(
                data.FormatText("toast.quick_item_cleared", {std::to_string(slotIdx + 1)}),
                LIGHTGRAY, 1.6f);
        }
        return true;
    }

    const ItemSpec* spec = data.GetItemSpec(itemId);
    if (!spec || spec->type != ItemType::Consumable) return false;

    int existingIdx = FindQuickItemSlot(itemId);
    if (existingIdx == slotIdx) {
        if (showToast) {
            GameManager::Get().AddToast(
                data.FormatText("toast.quick_item_assigned", {std::to_string(slotIdx + 1), spec->name}),
                GOLD, 1.6f);
        }
        return true;
    }

    if (existingIdx >= 0) {
        // Swap positions so moving an item between slots never duplicates or drops another bound item
        std::swap(m_quickItemSlots[static_cast<size_t>(existingIdx)], m_quickItemSlots[static_cast<size_t>(slotIdx)]);
        if (showToast) {
            GameManager::Get().AddToast(
                data.FormatText("toast.quick_item_swapped", {
                    std::to_string(existingIdx + 1), std::to_string(slotIdx + 1), spec->name
                }),
                GOLD, 1.8f);
        }
        return true;
    }

    m_quickItemSlots[static_cast<size_t>(slotIdx)] = itemId;
    if (showToast) {
        GameManager::Get().AddToast(
            data.FormatText("toast.quick_item_assigned", {std::to_string(slotIdx + 1), spec->name}),
            GOLD, 1.8f);
    }
    return true;
}

int EconomyManager::FindQuickItemSlot(const std::string& itemId) const {
    if (itemId.empty()) return -1;
    for (int i = 0; i < kQuickItemSlotCount; ++i) {
        if (m_quickItemSlots[static_cast<size_t>(i)] == itemId) return i;
    }
    return -1;
}

bool EconomyManager::AssignConsumableToNextSlot(const std::string& itemId) {
    const auto& data = GameManager::Get().Data();
    const ItemSpec* spec = data.GetItemSpec(itemId);
    if (!spec || spec->type != ItemType::Consumable) return false;

    int cur = FindQuickItemSlot(itemId);
    int nextSlot = 0;
    if (cur >= 0) {
        nextSlot = (cur + 1) % kQuickItemSlotCount;
        // Swap with the target slot so both stay accessible
        std::swap(m_quickItemSlots[static_cast<size_t>(cur)], m_quickItemSlots[static_cast<size_t>(nextSlot)]);
    } else {
        // Prefer an empty slot first; otherwise replace slot 0
        nextSlot = -1;
        for (int i = 0; i < kQuickItemSlotCount; ++i) {
            if (m_quickItemSlots[static_cast<size_t>(i)].empty()) {
                nextSlot = i;
                break;
            }
        }
        if (nextSlot < 0) nextSlot = 0;
        m_quickItemSlots[static_cast<size_t>(nextSlot)] = itemId;
    }

    GameManager::Get().AddToast(
        data.FormatText("toast.quick_item_assigned", {std::to_string(nextSlot + 1), spec->name}),
        GOLD, 1.8f);
    return true;
}

bool EconomyManager::CycleQuickItemSlot(int slotIdx) {
    if (slotIdx < 0 || slotIdx >= kQuickItemSlotCount) return false;
    const auto& data = GameManager::Get().Data();

    std::vector<std::string> candidates;
    // All defined consumables in canonical data order
    for (const auto& item : data.GetAllItems()) {
        if (item.type == ItemType::Consumable) {
            candidates.push_back(item.id);
        }
    }
    if (candidates.empty()) return false;

    const std::string& cur = m_quickItemSlots[static_cast<size_t>(slotIdx)];
    size_t nextIdx = 0;
    for (size_t i = 0; i < candidates.size(); ++i) {
        if (candidates[i] == cur) {
            nextIdx = (i + 1) % candidates.size();
            break;
        }
    }

    return SetQuickItemSlot(slotIdx, candidates[nextIdx], true);
}

bool EconomyManager::UseQuickItemSlot(int slotIdx) {
    if (slotIdx < 0 || slotIdx >= kQuickItemSlotCount) return false;
    if (m_consumableCooldownTimer > 0.0f) return false;
    const std::string& itemId = m_quickItemSlots[static_cast<size_t>(slotIdx)];
    const auto& data = GameManager::Get().Data();
    if (itemId.empty()) return false;
    if (GetItemCount(itemId) <= 0) {
        if (const ItemSpec* spec = data.GetItemSpec(itemId)) {
            GameManager::Get().AddToast(data.FormatText("toast.quick_item_empty", {spec->name}), ORANGE, 1.5f);
        }
        return false;
    }
    return UseOrEquipItem(itemId);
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
    GameManager::Get().Audio().PlaySfx("sfx_enhance_success");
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
    GameManager::Get().Audio().PlaySfx("sfx_enhance_success");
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
    nlohmann::json qSlots = nlohmann::json::array();
    for (const auto& qid : m_quickItemSlots) {
        qSlots.push_back(qid);
    }
    j["quick_item_slots"] = std::move(qSlots);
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
    m_consumableCooldownTimer = 0.0f;
    PopulateDefaultQuickSlots();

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

    if (j.contains("quick_item_slots") && j["quick_item_slots"].is_array()) {
        const auto& arr = j["quick_item_slots"];
        for (int i = 0; i < kQuickItemSlotCount && i < static_cast<int>(arr.size()); ++i) {
            std::string qid = migrateItemId(arr[static_cast<size_t>(i)].get<std::string>());
            if (qid.empty()) {
                m_quickItemSlots[static_cast<size_t>(i)].clear();
            } else if (const ItemSpec* sp = data.GetItemSpec(qid); sp && sp->type == ItemType::Consumable) {
                m_quickItemSlots[static_cast<size_t>(i)] = qid;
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
