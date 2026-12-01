// The cheat menu: rows in the SDK's menu (F5), each calling the SDK's game API. Nothing here knows
// a title address; the bindings, the hooks and the menu panel itself live in gta6-mod-sdk.
#include <victory_mod_sdk.h>

#include "vehicle_names.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {

constexpr const char* mod_version = "0.14.0";

const victory_mod_host_api* host_api = nullptr;
const victory_game_api* game = nullptr;
const victory_menu_api* menu = nullptr;

constexpr float teleport_height = 1.0f; // above the ground under the waypoint
constexpr int money_step_small = 1000;
constexpr int money_step_large = 100000;
constexpr int money_amount_max = 1000000000;
constexpr uint32_t weapon_rounds = 500; // given with each weapon

int world_hour = 12;
bool world_hour_read = false;
int money_amount = 10000;
uint32_t selected_weapon = 0;

// What the two lines under the title show, refreshed twice a second while the menu is open.
float info_timer = 0.0f;
victory_wallet wallet{};
victory_game_result wallet_result = VICTORY_GAME_NO_PLAYER;
victory_vec3 player_position{};
bool player_position_valid = false;

// A weapon give in flight, then the wait to see the weapon equipped.
bool weapon_give_pending = false;
float weapon_check_timer = 0.0f;
victory_weapon_info weapon_checked{};

// The vehicle models that can be spawned right now, named and sorted.
struct spawnable_model {
    uint32_t id;
    const char* name; // nullptr when the title has no display name for it
};
std::array<spawnable_model, 96> models{};
size_t model_count = 0;
size_t selected_model = 0;
float models_timer = 0.0f;
bool spawn_pending = false;

void set_status(victory_menu_tone tone, const char* format, ...) {
    char text[200];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    menu->set_status(tone, text);
}

// "$1,234,567" (or "-$1,234").
void format_money(char* out, size_t size, int64_t value) {
    char digits[32];
    const bool negative = value < 0;
    const uint64_t magnitude = negative ? 0ULL - static_cast<uint64_t>(value) : static_cast<uint64_t>(value);
    std::snprintf(digits, sizeof(digits), "%llu", static_cast<unsigned long long>(magnitude));
    const size_t length = std::strlen(digits);
    char grouped[48];
    size_t cursor = 0;
    for (size_t i = 0; i < length; ++i) {
        if (i != 0 && (length - i) % 3 == 0) {
            grouped[cursor++] = ',';
        }
        grouped[cursor++] = digits[i];
    }
    grouped[cursor] = '\0';
    std::snprintf(out, size, "%s$%s", negative ? "-" : "", grouped);
}

bool locked(victory_game_feature feature, char* out, size_t size) {
    if (game->available(feature)) {
        return false;
    }
    std::snprintf(out, size, "LOCKED");
    return true;
}

void refresh_info() {
    wallet_result = game->wallet(&wallet);
    player_position_valid = game->player_position(&player_position) == VICTORY_GAME_OK;
}

// ---------------------------------------------------------------------------
// Info lines
// ---------------------------------------------------------------------------

void VICTORY_MOD_CALL wallet_line(void*, char* out, size_t size) {
    if (wallet_result != VICTORY_GAME_OK) {
        std::snprintf(out, size, "Wallet: %s",
            wallet_result == VICTORY_GAME_NO_PLAYER ? "no local player yet" : "locked");
        return;
    }
    char cash[48];
    char bank[48];
    format_money(cash, sizeof(cash), wallet.cash);
    format_money(bank, sizeof(bank), wallet.bank);
    if (wallet.accounts > 0) {
        char accounts[48];
        format_money(accounts, sizeof(accounts), wallet.accounts);
        std::snprintf(out, size, "Cash %s     Bank %s     Accounts %s", cash, bank, accounts);
    } else {
        std::snprintf(out, size, "Cash %s     Bank %s", cash, bank);
    }
}

void VICTORY_MOD_CALL position_line(void*, char* out, size_t size) {
    if (player_position_valid) {
        std::snprintf(out, size, "Position  %.1f, %.1f, %.1f", player_position.x, player_position.y, player_position.z);
    } else {
        std::snprintf(out, size, "Position  --");
    }
}

// ---------------------------------------------------------------------------
// Teleport
// ---------------------------------------------------------------------------

void VICTORY_MOD_CALL teleport_activate(void*) {
    victory_vec3 target{};
    switch (game->waypoint(&target)) {
    case VICTORY_GAME_OK:
        break;
    case VICTORY_GAME_NO_WAYPOINT:
        set_status(VICTORY_MENU_BAD, "No waypoint set: place one on the map first");
        return;
    case VICTORY_GAME_UNAVAILABLE:
        set_status(VICTORY_MENU_BAD, "Teleport locked: unsupported title build");
        return;
    default:
        set_status(VICTORY_MENU_BAD, "Teleport: waypoint is unreadable");
        return;
    }
    target.z += teleport_height;
    victory_vec3 from{};
    const bool from_known = game->player_position(&from) == VICTORY_GAME_OK;
    switch (game->teleport_player(&target)) {
    case VICTORY_GAME_OK: {
        const float distance = from_known ? std::hypot(target.x - from.x, target.y - from.y) : 0.0f;
        set_status(VICTORY_MENU_GOOD, "Teleported %.0f m to the waypoint (%.0f, %.0f, %.0f)", distance, target.x,
            target.y, target.z);
        break;
    }
    case VICTORY_GAME_NO_PLAYER:
        set_status(VICTORY_MENU_BAD, "Teleport: no local player yet; load into story mode first");
        break;
    case VICTORY_GAME_NOT_ON_FOOT:
        set_status(VICTORY_MENU_BAD, "Teleport works on foot only (vehicle or animation detected)");
        break;
    case VICTORY_GAME_OUT_OF_WORLD:
        set_status(VICTORY_MENU_BAD, "Teleport: waypoint is outside the world");
        break;
    default:
        set_status(VICTORY_MENU_BAD, "Teleport failed: the player body could not be moved");
        break;
    }
    refresh_info();
}

void VICTORY_MOD_CALL teleport_value(void*, char* out, size_t size) {
    locked(VICTORY_GAME_FEATURE_PLAYER, out, size);
}

// ---------------------------------------------------------------------------
// God mode, unlimited ammo and jam their guns
// ---------------------------------------------------------------------------

void VICTORY_MOD_CALL god_activate(void*) {
    const bool on = !game->god_mode();
    if (game->set_god_mode(on) != VICTORY_GAME_OK) {
        set_status(VICTORY_MENU_BAD, "God mode locked: damage code does not match build 6AF783D4");
        return;
    }
    victory_counters counters{};
    game->god_mode_counters(&counters);
    set_status(on ? VICTORY_MENU_GOOD : VICTORY_MENU_INFO, "God mode %s (%u of %u hits blocked)", on ? "ON" : "OFF",
        counters.acted, counters.seen);
}

void VICTORY_MOD_CALL god_value(void*, char* out, size_t size) {
    if (locked(VICTORY_GAME_FEATURE_GOD_MODE, out, size)) {
        return;
    }
    if (game->god_mode()) {
        victory_counters counters{};
        game->god_mode_counters(&counters);
        std::snprintf(out, size, "ON  (%u/%u blocked)", counters.acted, counters.seen);
    } else {
        std::snprintf(out, size, "OFF");
    }
}

void VICTORY_MOD_CALL ammo_activate(void*) {
    const bool on = !game->unlimited_ammo();
    if (game->set_unlimited_ammo(on) != VICTORY_GAME_OK) {
        set_status(VICTORY_MENU_BAD, "Unlimited ammo locked: ammo code does not match build 6AF783D4");
        return;
    }
    set_status(VICTORY_MENU_GOOD, on ? "Unlimited ammo ON: your own weapons stop counting down" : "Unlimited ammo OFF");
}

void VICTORY_MOD_CALL punch_activate(void*) {
    if (!VICTORY_GAME_API_HAS(game, one_punch_counters)) {
        set_status(VICTORY_MENU_BAD, "One punch needs a newer gta6-mod-sdk host; update gta6-mod-sdk.dll");
        return;
    }
    const bool on = !game->one_punch();
    if (game->set_one_punch(on) != VICTORY_GAME_OK) {
        set_status(VICTORY_MENU_BAD, "One punch locked: damage code does not match build 6AF783D4");
        return;
    }
    set_status(VICTORY_MENU_GOOD, on ? "One punch ON: whoever you hit goes down" : "One punch OFF");
}

void VICTORY_MOD_CALL punch_value(void*, char* out, size_t size) {
    if (!VICTORY_GAME_API_HAS(game, one_punch_counters)) {
        std::snprintf(out, size, "NEEDS NEWER SDK");
        return;
    }
    if (locked(VICTORY_GAME_FEATURE_GOD_MODE, out, size)) {
        return;
    }
    if (game->one_punch()) {
        victory_counters counters{};
        game->one_punch_counters(&counters);
        std::snprintf(out, size, "ON  (%u/%u lethal)", counters.acted, counters.seen);
    } else {
        std::snprintf(out, size, "OFF");
    }
}

// The jam calls came after the first hosts: an older host has no such members.
bool jam_supported() {
    return VICTORY_GAME_API_HAS(game, jam_guns_counters);
}

void VICTORY_MOD_CALL jam_activate(void*) {
    if (!jam_supported()) {
        set_status(VICTORY_MENU_BAD, "Jam their guns needs a newer gta6-mod-sdk host; update gta6-mod-sdk.dll");
        return;
    }
    const bool on = !game->jam_guns();
    if (game->set_jam_guns(on) != VICTORY_GAME_OK) {
        set_status(VICTORY_MENU_BAD, "Jam their guns locked: ammo code does not match build 6AF783D4");
        return;
    }
    set_status(VICTORY_MENU_GOOD, on ? "Jam their guns ON: everyone else's gun runs dry" : "Jam their guns OFF");
}

void VICTORY_MOD_CALL jam_value(void*, char* out, size_t size) {
    if (!jam_supported()) {
        std::snprintf(out, size, "NEEDS NEWER SDK");
        return;
    }
    if (locked(VICTORY_GAME_FEATURE_UNLIMITED_AMMO, out, size)) {
        return;
    }
    if (game->jam_guns()) {
        victory_counters counters{};
        game->jam_guns_counters(&counters);
        std::snprintf(out, size, "ON  (%u/%u emptied)", counters.acted, counters.seen);
    } else {
        std::snprintf(out, size, "OFF");
    }
}

void VICTORY_MOD_CALL ammo_value(void*, char* out, size_t size) {
    if (locked(VICTORY_GAME_FEATURE_UNLIMITED_AMMO, out, size)) {
        return;
    }
    if (game->unlimited_ammo()) {
        victory_counters counters{};
        game->unlimited_ammo_counters(&counters);
        std::snprintf(out, size, "ON  (%u/%u held)", counters.acted, counters.seen);
    } else {
        std::snprintf(out, size, "OFF");
    }
}

// ---------------------------------------------------------------------------
// Wanted: one setting out of three
// ---------------------------------------------------------------------------

constexpr const char* wanted_descriptions[3] = {
    "The police behave as the game intends.",
    "Cops who see you still give you stars and can report your gun. They never learn your face or clothes.",
    "Crimes are not filed; a running chase ends. A watching cop still gives one blinking star. Heat zones stay.",
};

// Hide Clothes and Face only keeps the police from learning who the player is; it cannot make them
// forget. So while they are after the player, or know them here, it is skipped and the step goes
// on to the next setting in the direction asked for: Never wanted (which ends the chase, and
// leaves the title's heat zone behind) or back to Normal.
void set_wanted(victory_wanted_mode wanted, int direction) {
    if (!game->available(VICTORY_GAME_FEATURE_WANTED)) {
        set_status(VICTORY_MENU_BAD, "Wanted locked: crime code does not match build 6AF783D4");
        return;
    }
    victory_wanted_status wanted_status{};
    game->wanted_status(&wanted_status);
    bool skipped = false;
    if (wanted == VICTORY_WANTED_HIDE_IDENTITY && wanted_status.police_engaged) {
        skipped = true;
        wanted = direction < 0 ? VICTORY_WANTED_NORMAL : VICTORY_WANTED_NEVER;
    }
    if (wanted == game->wanted_mode()) {
        if (skipped) {
            set_status(VICTORY_MENU_BAD,
                "Hide Clothes and Face is not available: the police are already after you or know you here");
        }
        return;
    }
    game->set_wanted_mode(wanted);
    switch (wanted) {
    case VICTORY_WANTED_NORMAL:
        set_status(VICTORY_MENU_GOOD, "Wanted: Normal");
        break;
    case VICTORY_WANTED_HIDE_IDENTITY:
        set_status(VICTORY_MENU_GOOD, "Wanted: Hide Clothes and Face. Police cannot learn your face or clothes");
        break;
    case VICTORY_WANTED_NEVER:
        set_status(VICTORY_MENU_GOOD, skipped
            ? "Wanted: Never wanted. Hide Clothes and Face skipped, the police already know you"
            : "Wanted: Never wanted. Your crimes are not filed");
        break;
    }
}

// Left/Right stop at the ends; Enter goes round.
void step_wanted(int direction, bool wrap) {
    int next = static_cast<int>(game->wanted_mode()) + (direction < 0 ? -1 : 1);
    if (wrap) {
        next = (next + 3) % 3;
    } else if (next < 0 || next > 2) {
        return;
    }
    set_wanted(static_cast<victory_wanted_mode>(next), direction);
}

void VICTORY_MOD_CALL wanted_activate(void*) {
    step_wanted(1, true);
}

void VICTORY_MOD_CALL wanted_adjust(void*, int direction, int, int repeat) {
    if (!repeat) { // one step for each press; holding the key does not spin through
        step_wanted(direction, false);
    }
}

void VICTORY_MOD_CALL wanted_value(void*, char* out, size_t size) {
    if (locked(VICTORY_GAME_FEATURE_WANTED, out, size)) {
        return;
    }
    victory_wanted_status wanted_status{};
    const bool readable = game->wanted_status(&wanted_status) == VICTORY_GAME_OK;
    switch (game->wanted_mode()) {
    case VICTORY_WANTED_NEVER:
        std::snprintf(out, size, "<  Never wanted  (%u crimes, %u chases stopped)  >", wanted_status.crimes_dropped,
            wanted_status.chases_ended);
        break;
    case VICTORY_WANTED_HIDE_IDENTITY:
        std::snprintf(out, size, "<  Hide Clothes and Face  (%u wiped)  >", wanted_status.identity_wipes);
        break;
    default:
        if (!readable) {
            std::snprintf(out, size, "<  Normal  >");
        } else {
            std::snprintf(out, size, wanted_status.police_engaged ? "<  Normal  (level %d, police on you)  >"
                                                                 : "<  Normal  (level %d)  >", wanted_status.level);
        }
        break;
    }
}

const char* VICTORY_MOD_CALL wanted_describe(void*) {
    return wanted_descriptions[std::clamp(static_cast<int>(game->wanted_mode()), 0, 2)];
}

// ---------------------------------------------------------------------------
// Money
// ---------------------------------------------------------------------------

void VICTORY_MOD_CALL money_activate(void*) {
    int64_t before = 0;
    int64_t after = 0;
    switch (game->add_cash(money_amount, &before, &after)) {
    case VICTORY_GAME_OK: {
        char before_text[48];
        char after_text[48];
        format_money(before_text, sizeof(before_text), before);
        format_money(after_text, sizeof(after_text), after);
        // The HUD counter itself only redraws on a real transaction.
        set_status(VICTORY_MENU_GOOD, "Cash %s -> %s (HUD counter updates on your next purchase)", before_text,
            after_text);
        break;
    }
    case VICTORY_GAME_UNAVAILABLE:
        set_status(VICTORY_MENU_BAD, "Money locked: wallet code does not match build 6AF783D4");
        break;
    case VICTORY_GAME_NO_PLAYER:
        set_status(VICTORY_MENU_BAD, "Money: no local player yet; load into story mode first");
        break;
    case VICTORY_GAME_NOT_READY:
        set_status(VICTORY_MENU_BAD, "Money: player inventory is not ready yet; try again in a moment");
        break;
    case VICTORY_GAME_NO_CASH_ITEM:
        set_status(VICTORY_MENU_BAD, "Money: the player holds no cash item (cash is $0?). Pick up or earn any cash first");
        break;
    case VICTORY_GAME_AT_LIMIT:
        set_status(VICTORY_MENU_INFO, "Cash is already at the cap");
        break;
    case VICTORY_GAME_FAULT:
        set_status(VICTORY_MENU_BAD, "Money disabled: the wallet faulted (see gta6-mod-sdk.log)");
        break;
    default:
        set_status(VICTORY_MENU_BAD, "Money blocked: the cash item could not be changed (see gta6-mod-sdk.log)");
        break;
    }
    refresh_info();
}

void VICTORY_MOD_CALL money_adjust(void*, int direction, int large, int) {
    const int step = large ? money_step_large : money_step_small;
    money_amount = std::clamp(money_amount + direction * step, money_step_small, money_amount_max);
}

void VICTORY_MOD_CALL money_value(void*, char* out, size_t size) {
    if (locked(VICTORY_GAME_FEATURE_WALLET, out, size)) {
        return;
    }
    char money[48];
    format_money(money, sizeof(money), money_amount);
    std::snprintf(out, size, "<  %s  >", money);
}

// ---------------------------------------------------------------------------
// Weapons
// ---------------------------------------------------------------------------

void VICTORY_MOD_CALL weapon_activate(void*) {
    if (!game->available(VICTORY_GAME_FEATURE_WEAPONS)) {
        set_status(VICTORY_MENU_BAD, "Weapons locked: loadout code does not match build 6AF783D4");
        return;
    }
    victory_weapon_info weapon{};
    if (game->weapon_info(selected_weapon, &weapon) != VICTORY_GAME_OK) {
        set_status(VICTORY_MENU_INFO, "The weapon list loads once you are in game");
        return;
    }
    if (game->give_weapon(weapon.type, weapon_rounds) != VICTORY_GAME_PENDING) {
        set_status(VICTORY_MENU_BAD, "%s cannot be given right now", weapon.name);
        return;
    }
    weapon_checked = weapon;
    weapon_give_pending = true;
    weapon_check_timer = 0.0f;
    set_status(VICTORY_MENU_INFO, "Giving %s...", weapon.name);
}

void VICTORY_MOD_CALL weapon_adjust(void*, int direction, int large, int) {
    const uint32_t count = game->weapon_count();
    if (!count) {
        return;
    }
    const uint32_t step = (std::min)(large ? 10u : 1u, count);
    selected_weapon = (selected_weapon % count + count + (direction > 0 ? step : count - step)) % count;
}

void VICTORY_MOD_CALL weapon_value(void*, char* out, size_t size) {
    if (locked(VICTORY_GAME_FEATURE_WEAPONS, out, size)) {
        return;
    }
    const uint32_t count = game->weapon_count();
    victory_weapon_info weapon{};
    if (!count || game->weapon_info(selected_weapon % count, &weapon) != VICTORY_GAME_OK) {
        std::snprintf(out, size, "loading...");
        return;
    }
    std::snprintf(out, size, "<  %s  (%u/%u)  >", weapon.name, selected_weapon % count + 1, count);
}

// The give runs on the game's next update; the game then equips through a deferred transaction.
void update_weapon_give(float delta) {
    if (weapon_give_pending) {
        const victory_game_result result = game->give_weapon_result(nullptr);
        if (result == VICTORY_GAME_PENDING) {
            return;
        }
        weapon_give_pending = false;
        if (result == VICTORY_GAME_OK) {
            weapon_check_timer = 2.0f;
            set_status(VICTORY_MENU_INFO, "%s given, equipping...", weapon_checked.name);
        } else if (result == VICTORY_GAME_NO_PLAYER) {
            set_status(VICTORY_MENU_BAD, "No local player yet");
        } else {
            set_status(VICTORY_MENU_BAD, "Giving %s faulted; weapons disabled (see gta6-mod-sdk.log)",
                weapon_checked.name);
        }
        return;
    }
    if (weapon_check_timer <= 0.0f) {
        return;
    }
    const int equipped = game->weapon_equipped(weapon_checked.type);
    weapon_check_timer -= delta;
    if (equipped == 1) {
        weapon_check_timer = 0.0f;
        set_status(VICTORY_MENU_GOOD, "%s given and equipped, with ammunition", weapon_checked.name);
    } else if (weapon_check_timer <= 0.0f) {
        set_status(equipped == 0 ? VICTORY_MENU_BAD : VICTORY_MENU_INFO,
            equipped == 0 ? "%s is in your inventory but not equipped: 2 per category, drop one and give it again"
                          : "%s given",
            weapon_checked.name);
    }
}

// ---------------------------------------------------------------------------
// Vehicles (the row is hidden while the SDK keeps spawning switched off)
// ---------------------------------------------------------------------------

const char* vehicle_display_name(uint32_t hash) {
    const vehicle_name* begin = std::begin(vehicle_names);
    const vehicle_name* end = std::end(vehicle_names);
    const vehicle_name* it = std::lower_bound(begin, end, hash,
        [](const vehicle_name& entry, uint32_t key) { return entry.hash < key; });
    return it != end && it->hash == hash ? it->text : nullptr;
}

// Named vehicles alphabetically first, then the unnamed ones by model id.
void refresh_models() {
    const uint32_t previous_id = model_count ? models[selected_model].id : 0;
    size_t count = 0;
    const uint32_t available = game->vehicle_model_count();
    for (uint32_t i = 0; i < available && count < models.size(); ++i) {
        victory_vehicle_model model{};
        if (game->vehicle_model_info(i, &model) == VICTORY_GAME_OK) {
            models[count++] = {model.model_id, vehicle_display_name(model.name_hash)};
        }
    }
    std::sort(models.begin(), models.begin() + static_cast<ptrdiff_t>(count),
        [](const spawnable_model& a, const spawnable_model& b) {
            if ((a.name != nullptr) != (b.name != nullptr)) {
                return a.name != nullptr;
            }
            if (a.name && b.name) {
                return _stricmp(a.name, b.name) < 0;
            }
            return (a.id & 0x3FFFFF) < (b.id & 0x3FFFFF);
        });
    model_count = count;
    selected_model = 0;
    for (size_t i = 0; i < count; ++i) {
        if (models[i].id == previous_id) {
            selected_model = i;
        }
    }
}

int VICTORY_MOD_CALL spawn_visible(void*) {
    return game->available(VICTORY_GAME_FEATURE_VEHICLES);
}

void VICTORY_MOD_CALL spawn_activate(void*) {
    if (!model_count) {
        set_status(VICTORY_MENU_BAD, "No car model ready yet: the game has not placed parked cars since loading");
        return;
    }
    const spawnable_model& model = models[selected_model];
    if (game->spawn_vehicle(model.id) != VICTORY_GAME_PENDING) {
        set_status(VICTORY_MENU_BAD, "Vehicle spawning is not available");
        return;
    }
    spawn_pending = true;
    if (model.name) {
        set_status(VICTORY_MENU_INFO, "Spawning %s...", model.name);
    } else {
        set_status(VICTORY_MENU_INFO, "Spawning model %u...", model.id & 0x3FFFFF);
    }
}

void VICTORY_MOD_CALL spawn_adjust(void*, int direction, int, int) {
    if (model_count) {
        selected_model = (selected_model + model_count + (direction > 0 ? 1 : model_count - 1)) % model_count;
    }
}

void VICTORY_MOD_CALL spawn_value(void*, char* out, size_t size) {
    if (!model_count) {
        std::snprintf(out, size, "no model loaded");
        return;
    }
    const spawnable_model& model = models[selected_model];
    if (model.name) {
        std::snprintf(out, size, "<  %s  (%zu/%zu)  >", model.name, selected_model + 1, model_count);
    } else {
        std::snprintf(out, size, "<  model %u  (%zu/%zu)  >", model.id & 0x3FFFFF, selected_model + 1, model_count);
    }
}

void update_spawn() {
    if (!spawn_pending) {
        return;
    }
    const victory_game_result result = game->spawn_vehicle_result(nullptr);
    if (result == VICTORY_GAME_PENDING) {
        return;
    }
    spawn_pending = false;
    switch (result) {
    case VICTORY_GAME_OK:
        set_status(VICTORY_MENU_GOOD, "Vehicle spawned in front of you");
        break;
    case VICTORY_GAME_NO_SPACE:
        set_status(VICTORY_MENU_BAD, "Your last vehicles block the spot; move a few metres and try again");
        break;
    case VICTORY_GAME_NOT_READY:
        set_status(VICTORY_MENU_BAD, "Not ready yet: the game has not placed a parked car since loading; try again shortly");
        break;
    case VICTORY_GAME_INVALID_ARGUMENT:
        set_status(VICTORY_MENU_BAD, "No spawn data for this model any more; pick another one");
        break;
    case VICTORY_GAME_REFUSED:
        set_status(VICTORY_MENU_BAD, "The game refused this vehicle; try another model");
        break;
    case VICTORY_GAME_NO_PLAYER:
        set_status(VICTORY_MENU_BAD, "Spawn: no local player yet");
        break;
    default:
        set_status(VICTORY_MENU_BAD, "Vehicle spawn faulted (see gta6-mod-sdk.log); try again or pick another model");
        break;
    }
}

// ---------------------------------------------------------------------------
// Time of day
// ---------------------------------------------------------------------------

void VICTORY_MOD_CALL time_activate(void*) {
    switch (game->set_world_time(static_cast<uint32_t>(world_hour), 0)) {
    case VICTORY_GAME_OK:
        set_status(VICTORY_MENU_GOOD, "Time set to %02d:00", world_hour);
        break;
    case VICTORY_GAME_UNAVAILABLE:
        set_status(VICTORY_MENU_BAD, "World time locked: the game clock is not ready");
        break;
    default:
        set_status(VICTORY_MENU_BAD, "World time write failed: the game clock is unavailable");
        break;
    }
}

void VICTORY_MOD_CALL time_adjust(void*, int direction, int, int) {
    world_hour = (world_hour + direction + 24) % 24;
}

void VICTORY_MOD_CALL time_value(void*, char* out, size_t size) {
    if (!locked(VICTORY_GAME_FEATURE_WORLD_CLOCK, out, size)) {
        std::snprintf(out, size, "<  %02d:00  >", world_hour);
    }
}

// ---------------------------------------------------------------------------
// Callbacks
// ---------------------------------------------------------------------------

struct row {
    const char* label;
    const char* description;
    void(VICTORY_MOD_CALL* on_activate)(void*);
    void(VICTORY_MOD_CALL* on_adjust)(void*, int, int, int);
    void(VICTORY_MOD_CALL* value)(void*, char*, size_t);
    const char*(VICTORY_MOD_CALL* describe)(void*);
    int(VICTORY_MOD_CALL* visible)(void*);
};

constexpr row rows[] = {
    {"Teleport to waypoint", "Moves you to the waypoint placed on the map.", teleport_activate, nullptr,
        teleport_value, nullptr, nullptr},
    {"God mode", "You take no damage. A vehicle you are in can still be damaged.", god_activate, nullptr, god_value,
        nullptr, nullptr},
    {"One punch", "Any hit you land on a person is lethal: fists, bullets, anything. It must land on them, not on a bike they ride.",
        punch_activate, nullptr, punch_value, nullptr, nullptr},
    {"Unlimited ammo", "Your own weapons stop counting down. Nobody else is affected.", ammo_activate, nullptr,
        ammo_value, nullptr, nullptr},
    {"Jam their guns",
        "Everyone else's gun runs dry after its next shot, and reloading does not help. Yours are not affected.",
        jam_activate, nullptr, jam_value, nullptr, nullptr},
    {"Wanted", wanted_descriptions[0], wanted_activate, wanted_adjust, wanted_value, wanted_describe, nullptr},
    {"Add money", "Adds the chosen amount to your cash. Missions may reject unbelievable sums.", money_activate,
        money_adjust, money_value, nullptr, nullptr},
    {"Give weapon", "Gives you the chosen weapon. Shift steps through the list ten at a time.", weapon_activate,
        weapon_adjust, weapon_value, nullptr, nullptr},
    {"Spawn vehicle", "Spawns the chosen vehicle next to you.", spawn_activate, spawn_adjust, spawn_value, nullptr,
        spawn_visible},
    {"Set time", "Sets the world clock to the chosen hour.", time_activate, time_adjust, time_value, nullptr, nullptr},
};

void VICTORY_MOD_CALL on_load(const victory_mod_host_api* host) {
    host_api = host;
    game = victory_mod_game(host);
    menu = victory_mod_menu(host);
    if (!game || !menu) {
        host->log(VICTORY_MOD_LOG_ERROR,
            "Cheat Menu needs a newer gta6-mod-sdk host (one with the game and menu APIs); update gta6-mod-sdk.dll");
        return;
    }
    menu->add_info(wallet_line, nullptr);
    menu->add_info(position_line, nullptr);
    for (const row& entry : rows) {
        victory_menu_item item{};
        item.struct_size = sizeof(item);
        item.label = entry.label;
        item.description = entry.description;
        item.on_activate = entry.on_activate;
        item.on_adjust = entry.on_adjust;
        item.value = entry.value;
        item.describe = entry.describe;
        item.visible = entry.visible;
        menu->add_item(&item);
    }
    char line[96];
    std::snprintf(line, sizeof(line), "Cheat Menu %s loaded; press F5 to toggle", mod_version);
    host->log(VICTORY_MOD_LOG_INFO, line);
}

void VICTORY_MOD_CALL on_frame(const victory_mod_frame* frame) {
    if (!game || !menu) {
        frame->draw_text(24.0f, 24.0f, 20.0f, 0xFF7A7AFF, "Cheat Menu needs a newer gta6-mod-sdk host");
        return;
    }
    const float delta = frame->delta_seconds;
    update_weapon_give(delta);
    update_spawn();
    if (!world_hour_read) { // start the Set time row at the game's own hour
        uint32_t hour = 0;
        if (game->world_time(&hour, nullptr) == VICTORY_GAME_OK && hour < 24) {
            world_hour = static_cast<int>(hour);
            world_hour_read = true;
        }
    }
    if (!menu->is_open()) {
        info_timer = 0.0f;
        return;
    }
    info_timer -= delta;
    if (info_timer <= 0.0f) {
        info_timer = 0.5f;
        refresh_info();
    }
    if (game->available(VICTORY_GAME_FEATURE_VEHICLES)) {
        models_timer -= delta;
        if (models_timer <= 0.0f) {
            models_timer = 2.0f;
            refresh_models();
        }
    }
}

void VICTORY_MOD_CALL on_unload() {
    if (host_api) {
        host_api->log(VICTORY_MOD_LOG_INFO, "Cheat Menu unloaded");
    }
    host_api = nullptr;
}

const victory_mod_descriptor descriptor = {
    sizeof(victory_mod_descriptor),
    VICTORY_MOD_SDK_ABI_VERSION,
    "Cheat Menu",
    mod_version,
    on_load,
    on_frame,
    on_unload,
};

} // namespace

VICTORY_MOD_EXPORT const victory_mod_descriptor* VICTORY_MOD_CALL victory_mod_query() {
    return &descriptor;
}
