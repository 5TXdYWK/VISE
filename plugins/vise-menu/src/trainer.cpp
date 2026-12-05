#include "trainer.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <sstream>
#include <string_view>
#include <unordered_map>

namespace vise_menu {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

constexpr uint32_t kProofBullet    = 0x01u;
constexpr uint32_t kProofFire      = 0x02u;
constexpr uint32_t kProofExplosion = 0x04u;
constexpr uint32_t kProofMelee     = 0x10u;

struct VehicleEntry {
    const char* model;
    const char* display;
    const char* category;
};

// All 110 binary-verified GTA VI 1.0.2.1 vehicle models across 14 categories
// (from re_vehicles_deep.json -> verified_vehicles).
constexpr std::array<VehicleEntry, 110> kVehicleCatalog = {{
    // Super (4)
    {"tempesta",         "Pegassi Tempesta",                    "veh_cat_super"},
    {"furia",            "Piccia Furia",                        "veh_cat_super"},
    {"zorrusso",         "Granforma Zorrusso",                  "veh_cat_super"},
    {"thrax",            "Truffade Thrax",                      "veh_cat_super"},
    // Sports (10)
    {"banshee",          "Bravado Banshee",                     "veh_cat_sports"},
    {"coquette4",        "Invetero Coquette D10",               "veh_cat_sports"},
    {"comet7",           "Pfister Comet S2",                    "veh_cat_sports"},
    {"italirsx",         "Grotti Itali RSX",                    "veh_cat_sports"},
    {"elegy",            "'90 Annis Elegy",                     "veh_cat_sports"},
    {"sultan",           "Emperor Sultan",                      "veh_cat_sports"},
    {"futo",             "'85 Karin Futo",                      "veh_cat_sports"},
    {"growler",          "Pfister Growler",                     "veh_cat_sports"},
    {"buffalo6",         "'19 Bravado Buffalo",                 "veh_cat_sports"},
    {"akane",            "Declasse Akane",                      "veh_cat_sports"},
    // Sports Classics (5)
    {"cheetah2",         "'95 Grotti Cheetah",                  "veh_cat_sports_classics"},
    {"infernus2",        "'96 Pegassi Infernus",                "veh_cat_sports_classics"},
    {"cometretro",       "'88 Pfister Comet",                   "veh_cat_sports_classics"},
    {"tornado4",         "Declasse Tornado (Variant)",          "veh_cat_sports_classics"},
    {"moocher",          "'83 Willard Moocher",                 "veh_cat_sports_classics"},
    // Muscle (7)
    {"gauntlet",         "Bravado Gauntlet",                    "veh_cat_muscle"},
    {"gauntlet4",        "Bravado Gauntlet Hellfire",           "veh_cat_muscle"},
    {"dominator7",       "Vapid Dominator ASP",                 "veh_cat_muscle"},
    {"peyote2",          "Vapid Peyote Gasser",                 "veh_cat_muscle"},
    {"picador",          "'72 Declasse Picador",                "veh_cat_muscle"},
    {"yosemite",         "'67 Declasse Yosemite",               "veh_cat_muscle"},
    {"blast",            "Mer-Can Blast",                       "veh_cat_muscle"},
    // SUVs (5)
    {"baller8",          "Gallivanter Baller ST-D",             "veh_cat_suvs"},
    {"contender",        "Karin Contender",                     "veh_cat_suvs"},
    {"hemming",          "Rugger Hemming",                      "veh_cat_suvs"},
    {"reclaimer",        "Vapid Reclaimer",                     "veh_cat_suvs"},
    {"reclaimerclassic", "'70 Vapid Reclaimer",                 "veh_cat_suvs"},
    // Off-Road (15)
    {"bison",            "Bravado Bison",                       "veh_cat_offroad"},
    {"bison900",         "'95 Bravado Bison 900",               "veh_cat_offroad"},
    {"bison1800",        "Bravado Bison 1800",                  "veh_cat_offroad"},
    {"bobcatxl",         "'84 Declasse Bobcat XL",              "veh_cat_offroad"},
    {"kamacho",          "Canis Kamacho",                       "veh_cat_offroad"},
    {"montagnepu",       "Vapid Montagne Pickup",               "veh_cat_offroad"},
    {"rebel",            "'84 Karin Rebel",                     "veh_cat_offroad"},
    {"riata",            "Vapid Riata",                         "veh_cat_offroad"},
    {"sandking_4dr",     "Vapid Sandking XL",                   "veh_cat_offroad"},
    {"sandkingxt",       "Vapid Sandking XT",                   "veh_cat_offroad"},
    {"walton",           "'81 Declasse Walton",                 "veh_cat_offroad"},
    {"swamp",            "Bravado Swamp Blaster",               "veh_cat_offroad"},
    {"insurgent",        "HVY Insurgent Pick-Up",               "veh_cat_offroad"},
    {"insurgent2",       "HVY Insurgent",                       "veh_cat_offroad"},
    {"dzy80",            "DZY 80",                              "veh_cat_offroad"},
    // Coupes & Sedans (4)
    {"cognoscenti",      "Enus Cognoscenti",                    "veh_cat_coupes_sedans"},
    {"stanierg2",        "Vapid Stanier G2",                    "veh_cat_coupes_sedans"},
    {"fortune",          "Rugger Fortune",                      "veh_cat_coupes_sedans"},
    {"cretacean",        "Rugger Cretacean",                    "veh_cat_coupes_sedans"},
    // Motorcycles (5)
    {"sanchez",          "Maibatsu Sanchez",                    "veh_cat_motorcycles"},
    {"eboost",           "Shift-E FAN-E",                       "veh_cat_motorcycles"},
    {"mobilityscooter",  "Boomazoom",                           "veh_cat_motorcycles"},
    {"double",           "Dinka Double-T",                      "veh_cat_motorcycles"},
    {"manchez",          "Maibatsu Manchez",                    "veh_cat_motorcycles"},
    // Boats (7)
    {"airgator",         "Airgator Airboat 09",                 "veh_cat_boats"},
    {"coastguard",       "Dingus Garda",                        "veh_cat_boats"},
    {"jetmax",           "Shitzu Jetmax",                       "veh_cat_boats"},
    {"kayak",            "Crest Kayak",                         "veh_cat_boats"},
    {"nepa",             "Dingus Nepa",                         "veh_cat_boats"},
    {"pontoon",          "Hulls Pontoon",                       "veh_cat_boats"},
    {"seacab",           "Hulls Seacab",                        "veh_cat_boats"},
    // Helicopters (4)
    {"annihilator",      "Western Annihilator",                 "veh_cat_helicopters"},
    {"buzzard",          "Bottcher Buzzard",                    "veh_cat_helicopters"},
    {"maverick",         "Buckingham Maverick",                 "veh_cat_helicopters"},
    {"cargobob",         "Hauners Cargobob",                    "veh_cat_helicopters"},
    // Planes (9)
    {"216cstreamer",     "Streamer 216-C",                      "veh_cat_planes"},
    {"dodo",             "Mammoth Dodo",                        "veh_cat_planes"},
    {"duster",           "Bottcher Duster",                     "veh_cat_planes"},
    {"jet",              "Bottcher 020",                        "veh_cat_planes"},
    {"jet2",             "Bottcher 015A",                       "veh_cat_planes"},
    {"mammatus",         "Lapwing Mammatus",                    "veh_cat_planes"},
    {"nimbus",           "Lapwing Nimbus",                      "veh_cat_planes"},
    {"shamal",           "Buckingham Shamal",                   "veh_cat_planes"},
    {"sprayer",          "Sprayer",                             "veh_cat_planes"},
    // Emergency (4)
    {"ambulance",        "Declasse Ambulance",                  "veh_cat_emergency"},
    {"fbi",              "FIB Buffalo",                         "veh_cat_emergency"},
    {"stockade",         "'99 Interstate Stockade",             "veh_cat_emergency"},
    {"brigade",          "Hauners Brigade",                     "veh_cat_emergency"},
    // Military (4)
    {"apc",              "Hauners APC",                         "veh_cat_military"},
    {"hydra",            "Mammoth Hydra",                       "veh_cat_military"},
    {"lazer",            "Hauners P-996 LAZER",                 "veh_cat_military"},
    {"rhino",            "Hauners Rhino Tank",                  "veh_cat_military"},
    // Utility / Vans / Trains (27)
    {"airbus",           "Whiffler Airport Bus",                "veh_cat_utility"},
    {"airmule",          "Airmule",                             "veh_cat_utility"},
    {"airtug",           "HVY Airtug",                          "veh_cat_utility"},
    {"bulldozer",        "HVY Bulldozer",                       "veh_cat_utility"},
    {"bus2",             "Whiffler Bus",                        "veh_cat_utility"},
    {"bus2_dmg",         "Whiffler Bus (Damaged)",              "veh_cat_utility"},
    {"bus2_frag",        "Whiffler Bus (Fragment)",             "veh_cat_utility"},
    {"coach",            "Whiffler Dashound",                   "veh_cat_utility"},
    {"crane",            "MTL CR5013",                          "veh_cat_utility"},
    {"dibnah",           "Calder Dibnah",                       "veh_cat_utility"},
    {"dump",             "Dump",                                "veh_cat_utility"},
    {"forklift",         "Lifta",                               "veh_cat_utility"},
    {"freighttrailer",   "Freight Trailer",                     "veh_cat_utility"},
    {"hauler",           "Cartright Hauler",                    "veh_cat_utility"},
    {"metromule",        "Metromule",                           "veh_cat_utility"},
    {"metrotrain2",      "Metrotrain",                          "veh_cat_utility"},
    {"mower",            "Jacksheepe Lawn Mower",               "veh_cat_utility"},
    {"packer",           "MTL Packer",                          "veh_cat_utility"},
    {"phantom3",         "'81 JoBuilt Phantom Custom",          "veh_cat_utility"},
    {"rentalbus",        "Brute Rental Bus",                    "veh_cat_utility"},
    {"telehandler",      "TH42 Telehandler",                    "veh_cat_utility"},
    {"trailergooseneck", "Gooseneck Trailer",                   "veh_cat_utility"},
    {"trailers",         "Trailers",                            "veh_cat_utility"},
    {"traileruld1",      "ULD Trailer",                         "veh_cat_utility"},
    {"train",            "AML 205",                             "veh_cat_utility"},
    {"traincar2",        "AML C2",                              "veh_cat_utility"},
    {"yakuruna",         "Calder Yakuruna",                     "veh_cat_utility"},
}};

struct WeaponEntry {
    const char* spec;
    const char* display;
    const char* category;
};

// All 68 binary-verified GTA VI 1.0.2.1 weaponspec_* entries
// (from re_combat_law_deep.json -> binary_constants.verified_weaponspecs).
constexpr std::array<WeaponEntry, 68> kWeaponCatalog = {{
    // Pistols (7)
    {"weaponspec_pistol_polymer_default",      "Klose K17",                 "weap_cat_pistols"},
    {"weaponspec_pistol_polymer_auto",         "Klose K17 MCD",             "weap_cat_pistols"},
    {"weaponspec_pistol_service_default",      "Duke 1922",                 "weap_cat_pistols"},
    {"weaponspec_pistol_military_default",     "Girardi ES9",               "weap_cat_pistols"},
    {"weaponspec_pistol_military_burst",       "Girardi ES18",              "weap_cat_pistols"},
    {"weaponspec_pistol_fiftycal_default",     "Fairview Kalinga .50",      "weap_cat_pistols"},
    {"weaponspec_pistol_tactical_default",     "Schlamm DRX",               "weap_cat_pistols"},
    // Revolvers (4)
    {"weaponspec_revolver_magnum_default",     "Duke Mustang .357",         "weap_cat_revolvers"},
    {"weaponspec_revolver_long_default",       "Hawk & Little Morgan",      "weap_cat_revolvers"},
    {"weaponspec_revolver_heavy_default",      "Scorpio Akulus",            "weap_cat_revolvers"},
    {"weaponspec_revolver_compact_default",    "Wortham WCR1",              "weap_cat_revolvers"},
    // SMGs (7)
    {"weaponspec_smg_micro_default",           "Wortham W-10",              "weap_cat_smgs"},
    {"weaponspec_smg_tactical_default",        "Deever Tech DSG",           "weap_cat_smgs"},
    {"weaponspec_smg_compact_default",         "Vom Feuer VF5",             "weap_cat_smgs"},
    {"weaponspec_smg_compact_short",           "Vom Feuer VF5C",            "weap_cat_smgs"},
    {"weaponspec_smg_assault_default",         "AdB PD-90",                 "weap_cat_smgs"},
    {"weaponspec_smg_heavy_default",           "BZI Vatra",                 "weap_cat_smgs"},
    {"weaponspec_smg_machine_default",         "Zhang Wu Type 9",           "weap_cat_smgs"},
    // Shotguns (8)
    {"weaponspec_shotgun_pumpaction_default",  "Fortune & Son Moreland 850","weap_cat_shotguns"},
    {"weaponspec_shotgun_pumpaction_short",    "Fortune & Son Gorse 425",   "weap_cat_shotguns"},
    {"weaponspec_shotgun_semiauto_default",    "Girardi AZ1200",            "weap_cat_shotguns"},
    {"weaponspec_shotgun_combat_default",      "Girardi Super400",          "weap_cat_shotguns"},
    {"weaponspec_shotgun_assault_default",     "Goodwin Comshot 12",        "weap_cat_shotguns"},
    {"weaponspec_shotgun_auto_default",        "Kozlov KVGA-12",            "weap_cat_shotguns"},
    {"weaponspec_shotgun_double_default",      "Mason & Keen Longshot",     "weap_cat_shotguns"},
    {"weaponspec_shotgun_double_short",        "Mason & Keen Shortstraw",   "weap_cat_shotguns"},
    // Assault & Tactical Rifles (9)
    {"weaponspec_autorifle_carbine_default",   "Duke 556",                  "weap_cat_rifles"},
    {"weaponspec_autorifle_assault_default",   "Kozlov KZ-59",              "weap_cat_rifles"},
    {"weaponspec_autorifle_assault_short",     "Kozlov Hind",               "weap_cat_rifles"},
    {"weaponspec_autorifle_battle_default",    "AdB FRA",                   "weap_cat_rifles"},
    {"weaponspec_autorifle_bullpup_default",   "Hillinger Heathen",         "weap_cat_rifles"},
    {"weaponspec_autorifle_special_default",   "Vom Feuer VF-G1",           "weap_cat_rifles"},
    {"weaponspec_tacrifle_carbine_default",    "Hawk & Little Mediator",    "weap_cat_rifles"},
    {"weaponspec_tacrifle_marksman_default",   "Hillinger M306",            "weap_cat_rifles"},
    {"weaponspec_tacrifle_hunting_default",    "Wortham W-14",              "weap_cat_rifles"},
    // Snipers (2)
    {"weaponspec_sniper_heavy_default",        "Fairview FF-50",            "weap_cat_snipers"},
    {"weaponspec_sniper_service_default",      "Fairview FF-SR",            "weap_cat_snipers"},
    // Heavy & Launchers (6)
    {"weaponspec_heavy_combatmg_default",      "AdB M350 Combat MG",        "weap_cat_heavy"},
    {"weaponspec_launched_rpg_default",        "Hauners H-AT RPG",          "weap_cat_heavy"},
    {"weaponspec_launched_grenade_default",    "Deever Tech GLR40",         "weap_cat_heavy"},
    {"weaponspec_launched_compactgl_default",  "Hillinger Boomer",          "weap_cat_heavy"},
    {"weaponspec_special_flaregun_default",    "Arras Flasher",             "weap_cat_heavy"},
    {"weaponspec_special_stungun_default",     "Coil Shocker",              "weap_cat_heavy"},
    // Thrown & Melee (16)
    {"weaponspec_thrown_grenade_default",      "Frag Grenade",              "weap_cat_thrown_melee"},
    {"weaponspec_thrown_flashbang_default",    "Flash Grenade",             "weap_cat_thrown_melee"},
    {"weaponspec_thrown_molotov_default",      "Molotov",                   "weap_cat_thrown_melee"},
    {"weaponspec_thrown_bomb_default",         "Sticky Bomb",               "weap_cat_thrown_melee"},
    {"weaponspec_melee_bat_default",           "Baseball Bat",              "weap_cat_thrown_melee"},
    {"weaponspec_melee_bat_metal",             "Aluminum Bat",              "weap_cat_thrown_melee"},
    {"weaponspec_melee_baton_default",         "Baton",                     "weap_cat_thrown_melee"},
    {"weaponspec_melee_knuckle_default",       "Brass Knuckles",            "weap_cat_thrown_melee"},
    {"weaponspec_melee_knife_default",         "Hunting Knife",             "weap_cat_thrown_melee"},
    {"weaponspec_melee_knife_combat",          "Combat Knife",              "weap_cat_thrown_melee"},
    {"weaponspec_melee_knife_edc",             "EDC Knife",                 "weap_cat_thrown_melee"},
    {"weaponspec_melee_knife_fillet",          "Fillet Knife",              "weap_cat_thrown_melee"},
    {"weaponspec_melee_knife_survival",        "Survival Knife",            "weap_cat_thrown_melee"},
    {"weaponspec_melee_knife_switchblade",     "Switchblade",               "weap_cat_thrown_melee"},
    {"weaponspec_melee_machete_default",       "Machete",                   "weap_cat_thrown_melee"},
    {"weaponspec_melee_poolcue_default",       "Pool Cue",                  "weap_cat_thrown_melee"},
    // Tools & Sports (9)
    {"weaponspec_tool_binoculars_default",     "Binoculars",                "weap_cat_tools_sports"},
    {"weaponspec_tool_camera_default",         "Camera",                    "weap_cat_tools_sports"},
    {"weaponspec_sports_fishingrod_default",   "Fishing Rod",               "weap_cat_tools_sports"},
    {"weaponspec_tool_flashlight_default",     "Flashlight",                "weap_cat_tools_sports"},
    {"weaponspec_tool_fuelcan_default",        "Gas Can",                   "weap_cat_tools_sports"},
    {"weaponspec_tool_detector_default",       "Metal Detector",            "weap_cat_tools_sports"},
    {"weaponspec_sports_basketball_default",   "Basketball",                "weap_cat_tools_sports"},
    {"weaponspec_sports_tennis_racket_default","Tennis Racket",             "weap_cat_tools_sports"},
    {"weaponspec_sports_volleyball_default",   "Volleyball",                "weap_cat_tools_sports"},
}};

struct PedModelEntry {
    const char* model;
    const char* display;
    const char* group;
};

// Binary-verified GTA VI 1.0.2.1 ped models from re_ped_world_deep.json.
constexpr std::array<PedModelEntry, 7> kPedModelCatalog = {{
    {"player_zero",      "Player Zero",       "protagonist"},
    {"player_one",       "Player One",        "protagonist"},
    {"player_two",       "Player Two",        "protagonist"},
    {"player_three",     "Player Three",      "protagonist"},
    {"a_c_alligator_01", "Leonida Alligator", "wildlife"},
    {"a_c_sharktiger",   "Tiger Shark",       "wildlife"},
    {"a_m_y_skater_01",  "Skater Civilian",   "civilian"},
}};

constexpr size_t kMaxCompanions = 8u;

// Fanned follow offsets relative to the player ped so up to 8 companions stay spaced out.
constexpr std::array<vise::Vec3, kMaxCompanions> kCompanionFollowOffsets = {{
    {-1.8f, -1.6f, 0.0f},
    { 1.8f, -1.6f, 0.0f},
    {-3.2f, -2.6f, 0.0f},
    { 3.2f, -2.6f, 0.0f},
    {-1.8f, -3.8f, 0.0f},
    { 1.8f, -3.8f, 0.0f},
    {-3.4f, -4.8f, 0.0f},
    { 3.4f, -4.8f, 0.0f},
}};

struct TeleportPreset {
    const char* name;
    const char* description;
    const char* tag;
    const char* section;
    float x;
    float y;
    float z;
    float heading;
    bool use_ground_sweep;
};

// Verified GTA VI 1.0.2.1 live gameplay coordinates + clean sky/explore sweeps.
// Ground presets run the multi-height GET_GROUND_Z_AND_NORMAL sweep so terrain
// collision always streams in cleanly before unfreezing.
constexpr std::array<TeleportPreset, 6> kTeleportPresets = {{
    {
        "Vice Keys / Waterfront",
        "Confirmed 1.0.2.1 live gameplay coordinates (-2275.58, -5708.98, 4.33) with safe ground-Z sweep.",
        "GROUND",
        "verified",
        -2275.58f, -5708.98f, 4.33f, 0.0f, true
    },
    {
        "South Coast / Beach",
        "Confirmed 1.0.2.1 live gameplay coordinates (-3066.57, -3686.25, 2.28) with safe ground-Z sweep.",
        "GROUND",
        "verified",
        -3066.57f, -3686.25f, 2.28f, 0.0f, true
    },
    {
        "Vice Keys Sky Overlook (350m)",
        "High-altitude sky drop at Z = 350m above verified Vice Keys / Waterfront coordinates.",
        "SKY",
        "sky",
        -2275.58f, -5708.98f, 350.0f, 0.0f, false
    },
    {
        "South Coast Sky Overlook (350m)",
        "High-altitude sky drop at Z = 350m above verified South Coast / Beach coordinates.",
        "SKY",
        "sky",
        -3066.57f, -3686.25f, 350.0f, 0.0f, false
    },
    {
        "Keys <-> South Coast Midpoint (Explore)",
        "Midpoint between verified gameplay sites (-2671, -4697) via safe ground-Z sweep (200m sky fallback).",
        "SWEEP",
        "explore",
        -2671.0f, -4697.0f, 200.0f, 0.0f, true
    },
    {
        "Map Origin (0, 0) (Sky / Sea Sweep)",
        "World origin (0, 0) via safe multi-height ground-Z sweep (200m sky fallback over water).",
        "SWEEP",
        "explore",
        0.0f, 0.0f, 200.0f, 0.0f, true
    },
}};

constexpr std::array<const char*, 14> kBeaufortLabels = {{
    "Auto",
    "0 Glass Calm",
    "1 Light Air",
    "2 Light Breeze",
    "3 Gentle",
    "4 Moderate",
    "5 Fresh",
    "6 Strong",
    "7 Near Gale",
    "8 Gale",
    "9 Strong Gale",
    "10 Storm",
    "11 Violent",
    "12 Hurricane",
}};

[[nodiscard]] const char* beaufort_label(int scale) noexcept {
    const int idx = std::clamp(scale + 1, 0, static_cast<int>(kBeaufortLabels.size()) - 1);
    return kBeaufortLabels[static_cast<size_t>(idx)];
}

struct WeatherPreset {
    const char* name;
    const char* display;
};

constexpr std::array<WeatherPreset, 12> kWeatherPresets = {{
    {"EXTRASUNNY", "Extra Sunny"},
    {"CLEAR",      "Clear"},
    {"CLOUDS",     "Clouds"},
    {"SMOG",       "Smog"},
    {"FOGGY",      "Foggy"},
    {"OVERCAST",   "Overcast"},
    {"RAIN",       "Rain"},
    {"THUNDER",    "Thunder"},
    {"CLEARING",   "Clearing"},
    {"NEUTRAL",    "Neutral"},
    {"HALLOWEEN",  "Halloween"},
    {"STORM",      "Storm"},
}};

struct TimecyclePreset {
    const char* name;
    const char* display;
};

// Binary-verified GTA VI 1.0.2.1 postfx / timecycle joaat32 symbols
// (from re_ped_world_deep.json -> verified_assets.postfx_and_timecycles).
constexpr std::array<TimecyclePreset, 7> kTimecyclePresets = {{
    {"uw_tc_mod",        "Underwater Tint"},
    {"underwater",       "Deep Underwater"},
    {"PhotoMode",        "Photo Mode"},
    {"Binoculars",       "Binoculars"},
    {"drunk",            "Drunk Haze"},
    {"player_healthlow", "Low Health"},
    {"damage",           "Damage Flash"},
}};

// Standard RAGE joaat32("DEFAULT_SCRIPTED_CAMERA").
constexpr uint32_t kDefaultScriptedCameraHash = 0x019286A9u;

constexpr std::array<int, 4> kToggleKeyVks = {
    VK_F4,     // 0x73
    VK_INSERT, // 0x2D
    VK_F5,     // 0x74
    VK_HOME,   // 0x24
};

constexpr std::array<float, 24> kWaypointSweepZ = {
    1000.0f, 950.0f, 900.0f, 850.0f, 800.0f, 750.0f,
    700.0f,  650.0f, 600.0f, 550.0f, 500.0f, 450.0f,
    400.0f,  350.0f, 300.0f, 250.0f, 200.0f, 150.0f,
    100.0f,  75.0f,  50.0f,  35.0f,  20.0f,  10.0f,
};

[[nodiscard]] bool handles_equal(vise::NativeHandle a, vise::NativeHandle b) noexcept {
    return a.lo == b.lo && a.hi == b.hi;
}

[[nodiscard]] bool key_down(int vk) noexcept {
    if (vk <= 0 || vk > 255) {
        return false;
    }
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

// Per-Trainer script-thread entity-tracking state (keeps Trainer ABI/header stable).
struct TrainerRuntimeExt {
    vise::NativeHandle noclip_entity{};
    vise::NativeHandle invisible_ped{};
    vise::NativeHandle no_gravity_ped{};
    vise::NativeHandle no_gravity_veh{};
    vise::NativeHandle god_mode_ped{};
    vise::NativeHandle god_mode_veh{};
    vise::NativeHandle no_ragdoll_ped{};
    vise::NativeHandle inf_stamina_ped{};
    vise::NativeHandle proofs_ped{};
    vise::NativeHandle fast_run_ped{};
    vise::NativeHandle top_speed_veh{};

    void clear_all() noexcept {
        *this = TrainerRuntimeExt{};
    }

    void clear_vehicle_refs(vise::NativeHandle veh) noexcept {
        if (!veh.valid()) {
            return;
        }
        if (handles_equal(noclip_entity, veh)) noclip_entity = {};
        if (handles_equal(no_gravity_veh, veh)) no_gravity_veh = {};
        if (handles_equal(god_mode_veh, veh)) god_mode_veh = {};
        if (handles_equal(top_speed_veh, veh)) top_speed_veh = {};
    }
};

std::mutex g_trainer_ext_mutex;
std::unordered_map<const Trainer*, std::unique_ptr<TrainerRuntimeExt>> g_trainer_exts;

TrainerRuntimeExt& runtime_ext(const Trainer* self) {
    std::lock_guard<std::mutex> lk(g_trainer_ext_mutex);
    auto& slot = g_trainer_exts[self];
    if (!slot) {
        slot = std::make_unique<TrainerRuntimeExt>();
    }
    return *slot;
}

void reset_runtime_ext(const Trainer* self) {
    std::lock_guard<std::mutex> lk(g_trainer_ext_mutex);
    auto it = g_trainer_exts.find(self);
    if (it != g_trainer_exts.end() && it->second) {
        it->second->clear_all();
    }
}

void erase_runtime_ext(const Trainer* self) {
    std::lock_guard<std::mutex> lk(g_trainer_ext_mutex);
    g_trainer_exts.erase(self);
}

void restore_entity_noclip_state(const natives::Invoker& inv, vise::NativeHandle ent) noexcept {
    if (!inv.ready() || !ent.valid() || !inv.call<bool>(natives::hash::DOES_ENTITY_EXIST, ent)) {
        return;
    }
    inv.call<void>(natives::hash::FREEZE_ENTITY_POSITION, ent, false);
    inv.call<void>(natives::hash::SET_ENTITY_COMPLETELY_DISABLE_COL, ent, true, true);
    inv.call<void>(natives::hash::SET_ENTITY_COLLISION, ent, true, true, true);
    inv.call<void>(natives::hash::SET_ENTITY_VELOCITY, ent, vise::Vec3{0.0f, 0.0f, 0.0f});
}

void restore_ped_visibility_state(const natives::Invoker& inv, vise::NativeHandle ped) noexcept {
    if (!inv.ready() || !ped.valid() || !inv.call<bool>(natives::hash::DOES_ENTITY_EXIST, ped)) {
        return;
    }
    inv.call<void>(natives::hash::SET_ENTITY_VISIBLE, ped, true);
    inv.call<void>(natives::hash::RESET_ENTITY_ALPHA, ped);
}

void restore_ped_gravity_state(const natives::Invoker& inv, vise::NativeHandle ped) noexcept {
    if (!inv.ready() || !ped.valid() || !inv.call<bool>(natives::hash::DOES_ENTITY_EXIST, ped)) {
        return;
    }
    inv.call<void>(natives::hash::SET_PED_GRAVITY, ped, true);
    inv.call<void>(natives::hash::SET_ENTITY_HAS_GRAVITY, ped, true);
}

void restore_veh_gravity_state(const natives::Invoker& inv, vise::NativeHandle veh) noexcept {
    if (!inv.ready() || !veh.valid() || !inv.call<bool>(natives::hash::DOES_ENTITY_EXIST, veh)) {
        return;
    }
    inv.call<void>(natives::hash::SET_VEHICLE_GRAVITY, veh, true);
    inv.call<void>(natives::hash::SET_ENTITY_HAS_GRAVITY, veh, true);
}

bool read_bounded_text_file(const std::filesystem::path& path, std::string& out_text) {
    constexpr std::uintmax_t kMaxConfigBytes = 1024u * 1024u;
    std::error_code ec;
    const auto sz = std::filesystem::file_size(path, ec);
    if (ec || sz > kMaxConfigBytes) {
        return false;
    }
    std::ifstream ifs(path);
    if (!ifs) {
        return false;
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    out_text = ss.str();
    return true;
}

[[nodiscard]] vise::Vec3 cam_rot_to_forward(vise::Vec3 rot_deg) noexcept {
    const float rx = rot_deg.x * kDegToRad;
    const float rz = rot_deg.z * kDegToRad;
    const float cos_x = std::cos(rx);
    return {
        -std::sin(rz) * cos_x,
         std::cos(rz) * cos_x,
         std::sin(rx),
    };
}

[[nodiscard]] std::string json_escape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:
                if (static_cast<unsigned char>(c) >= 0x20u) {
                    out.push_back(c);
                }
                break;
        }
    }
    return out;
}

[[nodiscard]] bool json_find_number(const std::string& json, std::string_view key, double& out) {
    std::string needle;
    needle.reserve(key.size() + 2);
    needle.push_back('"');
    needle.append(key);
    needle.push_back('"');

    size_t pos = json.find(needle);
    if (pos == std::string::npos) {
        return false;
    }
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) {
        return false;
    }
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n')) {
        ++pos;
    }
    if (pos >= json.size()) {
        return false;
    }
    char* end_ptr = nullptr;
    const double v = std::strtod(json.c_str() + pos, &end_ptr);
    if (end_ptr == json.c_str() + pos || !std::isfinite(v)) {
        return false;
    }
    out = v;
    return true;
}

[[nodiscard]] bool json_find_string(const std::string& json, std::string_view key, std::string& out) {
    std::string needle;
    needle.reserve(key.size() + 2);
    needle.push_back('"');
    needle.append(key);
    needle.push_back('"');

    size_t pos = json.find(needle);
    if (pos == std::string::npos) {
        return false;
    }
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) {
        return false;
    }
    pos = json.find('"', pos + 1);
    if (pos == std::string::npos) {
        return false;
    }
    ++pos;
    std::string result;
    while (pos < json.size()) {
        char c = json[pos++];
        if (c == '\\' && pos < json.size()) {
            char next = json[pos++];
            switch (next) {
                case 'n': result.push_back('\n'); break;
                case 'r': result.push_back('\r'); break;
                case 't': result.push_back('\t'); break;
                default:  result.push_back(next); break;
            }
        } else if (c == '"') {
            out = std::move(result);
            return true;
        } else {
            result.push_back(c);
        }
    }
    return false;
}

[[nodiscard]] MenuSettings sanitize_settings(MenuSettings s) noexcept {
    const MenuSettings defaults{};
    s.theme = std::clamp(s.theme, 0, static_cast<int>(ThemeId::Count) - 1);
    s.width = std::isfinite(s.width) ? std::clamp(s.width, 0.18f, 0.30f) : defaults.width;
    s.pos_x = std::isfinite(s.pos_x) ? std::clamp(s.pos_x, 0.01f, 0.75f) : defaults.pos_x;
    s.pos_y = std::isfinite(s.pos_y) ? std::clamp(s.pos_y, 0.01f, 0.40f) : defaults.pos_y;
    const bool valid_vk = std::find(kToggleKeyVks.begin(), kToggleKeyVks.end(), s.toggle_vk) != kToggleKeyVks.end();
    if (!valid_vk) {
        s.toggle_vk = VK_F4;
    }
    return s;
}

[[nodiscard]] int toggle_vk_to_index(int vk) noexcept {
    for (size_t i = 0; i < kToggleKeyVks.size(); ++i) {
        if (kToggleKeyVks[i] == vk) {
            return static_cast<int>(i);
        }
    }
    return 0;
}

MenuRow make_action(std::string label, std::string desc, std::function<void()> fn, std::string right_text = {}) {
    MenuRow r{};
    r.kind = RowKind::Action;
    r.label = std::move(label);
    r.description = std::move(desc);
    r.right_text = std::move(right_text);
    r.on_activate = std::move(fn);
    return r;
}

MenuRow make_submenu(std::string label, std::string desc, std::string target) {
    MenuRow r{};
    r.kind = RowKind::Submenu;
    r.label = std::move(label);
    r.description = std::move(desc);
    r.target_menu = std::move(target);
    return r;
}

MenuRow make_toggle(std::string label, std::string desc, bool val, std::function<void(bool)> fn) {
    MenuRow r{};
    r.kind = RowKind::Toggle;
    r.label = std::move(label);
    r.description = std::move(desc);
    r.bool_val = val;
    r.on_toggle = std::move(fn);
    return r;
}

MenuRow make_int_slider(std::string label, std::string desc, int val, int lo, int hi, int step,
                        std::function<void(int)> fn, std::function<void()> on_act = {},
                        std::string right_text = {}) {
    MenuRow r{};
    r.kind = RowKind::IntSlider;
    r.label = std::move(label);
    r.description = std::move(desc);
    r.right_text = std::move(right_text);
    r.int_val = val;
    r.int_min = lo;
    r.int_max = hi;
    r.int_step = step;
    r.on_int = std::move(fn);
    r.on_activate = std::move(on_act);
    return r;
}

MenuRow make_float_slider(std::string label, std::string desc, float val, float lo, float hi, float step,
                          std::string fmt, std::function<void(float)> fn) {
    MenuRow r{};
    r.kind = RowKind::FloatSlider;
    r.label = std::move(label);
    r.description = std::move(desc);
    r.float_val = val;
    r.float_min = lo;
    r.float_max = hi;
    r.float_step = step;
    r.float_fmt = std::move(fmt);
    r.on_float = std::move(fn);
    return r;
}

MenuRow make_choice(std::string label, std::string desc, std::vector<std::string> choices, int idx,
                    std::function<void(int)> fn) {
    MenuRow r{};
    r.kind = RowKind::Choice;
    r.label = std::move(label);
    r.description = std::move(desc);
    r.choices = std::move(choices);
    r.choice_index = idx;
    r.on_choice = std::move(fn);
    return r;
}

MenuRow make_section(std::string label) {
    MenuRow r{};
    r.kind = RowKind::SectionHeader;
    r.label = std::move(label);
    return r;
}

} // namespace

Trainer::Trainer() = default;

Trainer::~Trainer() {
    clear_crash_guard();
    erase_runtime_ext(this);
}

void Trainer::attach_host(const vise_host_api_v1* host) {
    host_ = host;
    inv_.bind(host);
    shutting_down_.store(false, std::memory_order_release);
    uptime_seconds_ = 0.0;
    reset_runtime_ext(this);
    load_saved_locations();
}

void Trainer::detach_host() {
    shutting_down_.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lk(queue_mutex_);
        action_queue_.clear();
    }
    pending_spawn_ = {};
    pending_ped_swap_ = {};
    pending_companion_ = {};
    pending_wp_ = {};
    companions_.clear();
    companion_prune_timer_ = 0.0;
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        bodyguard_.active_count = 0;
    }
    noclip_target_ = {};
    noclip_has_pos_ = false;
    freecam_handle_ = -1;
    freecam_pos_ = {};
    freecam_rot_ = {};
    prev_freecam_ = false;
    freecam_has_state_ = false;
    freecam_frozen_ent_ = {};
    last_veh_handle_ = {};
    last_spawned_veh_ = {};
    reset_runtime_ext(this);
    inv_.bind(nullptr);
    host_ = nullptr;
    clear_crash_guard();
}

void Trainer::set_toast_sink(std::function<void(std::string)> sink) {
    std::lock_guard<std::mutex> lk(sink_mutex_);
    toast_sink_ = std::move(sink);
}

void Trainer::set_settings_sink(std::function<void(const MenuSettings&)> sink) {
    std::lock_guard<std::mutex> lk(sink_mutex_);
    settings_sink_ = std::move(sink);
}

void Trainer::enqueue(std::function<void()> fn) {
    if (shutting_down_.load(std::memory_order_acquire)) {
        return;
    }
    std::lock_guard<std::mutex> lk(queue_mutex_);
    action_queue_.push_back(std::move(fn));
}

void Trainer::log(vise_log_level_t level, const std::string& msg) const {
    if (host_ != nullptr) {
        vise::Host(host_).log(level, msg);
    }
}

void Trainer::notify(std::string msg) {
    std::function<void(std::string)> sink;
    {
        std::lock_guard<std::mutex> lk(sink_mutex_);
        sink = toast_sink_;
    }
    if (sink) {
        sink(std::move(msg));
    }
}

bool Trainer::is_game_foreground() const noexcept {
    HWND fg = GetForegroundWindow();
    if (fg == nullptr || !IsWindowVisible(fg) || IsIconic(fg)) {
        return false;
    }
    DWORD fg_pid = 0;
    GetWindowThreadProcessId(fg, &fg_pid);
    return fg_pid != 0u && fg_pid == GetCurrentProcessId();
}

vise::NativeHandle Trainer::get_player_ped() const noexcept {
    if (!inv_.ready()) {
        return {};
    }
    const auto ped = inv_.call<vise::NativeHandle>(natives::hash::PLAYER_PED_ID);
    if (!ped.valid() || !inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, ped)) {
        return {};
    }
    return ped;
}

vise::NativeHandle Trainer::get_player_vehicle(vise::NativeHandle ped) const noexcept {
    if (!inv_.ready() || !ped.valid()) {
        return {};
    }
    const auto veh = inv_.call<vise::NativeHandle>(natives::hash::GET_VEHICLE_PED_IS_USING, ped, false);
    if (!veh.valid() || !inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, veh)) {
        return {};
    }
    return veh;
}

vise::NativeHandle Trainer::get_move_target(vise::NativeHandle ped) const noexcept {
    const auto veh = get_player_vehicle(ped);
    return veh.valid() ? veh : ped;
}

void Trainer::on_script_tick(double dt_seconds) {
    if (shutting_down_.load(std::memory_order_acquire)) {
        return;
    }
    const double dt = std::clamp(dt_seconds, 0.0, 0.25);
    uptime_seconds_ += dt;
    if (crash_guard_active_ && uptime_seconds_ >= 60.0) {
        clear_crash_guard();
    }

    // Drain queued UI actions first on the script thread.
    std::deque<std::function<void()>> pending;
    {
        std::lock_guard<std::mutex> lk(queue_mutex_);
        pending.swap(action_queue_);
    }

    const bool natives_ready = inv_.ready();
    if (!natives_ready) {
        std::lock_guard<std::mutex> hlk(hud_mutex_);
        hud_.natives_ready = false;
        hud_.in_vehicle = false;
        hud_.noclip_active = false;
        return;
    }

    for (auto& fn : pending) {
        if (fn) {
            fn();
        }
    }

    const auto ped = get_player_ped();
    if (!ped.valid()) {
        // Still expire pending async model requests so loading screens / respawns
        // never leak REQUEST_MODEL references.
        if (pending_spawn_.phase != SpawnPhase::Idle) {
            pending_spawn_.elapsed_sec += dt;
            const double limit = (pending_spawn_.phase == SpawnPhase::WaitingModel) ? 5.0 : 3.0;
            if (pending_spawn_.elapsed_sec > limit) {
                if (pending_spawn_.model_hash != 0u) {
                    inv_.call<void>(natives::hash::SET_MODEL_AS_NO_LONGER_NEEDED, pending_spawn_.model_hash);
                }
                pending_spawn_ = {};
            }
        }
        if (pending_ped_swap_.active) {
            pending_ped_swap_.elapsed_sec += dt;
            if (pending_ped_swap_.elapsed_sec > 5.0) {
                if (pending_ped_swap_.model_hash != 0u) {
                    inv_.call<void>(natives::hash::SET_MODEL_AS_NO_LONGER_NEEDED, pending_ped_swap_.model_hash);
                }
                pending_ped_swap_ = {};
            }
        }
        if (pending_companion_.phase != CompanionSpawnPhase::Idle) {
            pending_companion_.elapsed_sec += dt;
            const double limit = (pending_companion_.phase == CompanionSpawnPhase::WaitingModel) ? 5.0 : 3.0;
            if (pending_companion_.elapsed_sec > limit) {
                if (pending_companion_.model_hash != 0u) {
                    inv_.call<void>(natives::hash::SET_MODEL_AS_NO_LONGER_NEEDED, pending_companion_.model_hash);
                }
                pending_companion_ = {};
            }
        }
        std::lock_guard<std::mutex> hlk(hud_mutex_);
        hud_.natives_ready = true;
        hud_.in_vehicle = false;
        return;
    }

    advance_ped_model_swap(dt);
    advance_companion_spawn(ped, dt);
    advance_waypoint_teleport(ped);
    advance_vehicle_spawn(ped, dt);
    apply_self_tick(ped, dt);
    apply_companions_tick(ped, dt);
    apply_camera_tick(ped, dt);
    apply_population_tick();
    apply_wanted_tick(ped);
    apply_vehicle_tick(ped, dt);
    apply_weapon_tick(ped, dt);
    update_hud_snapshot(ped);
}

void Trainer::stop_noclip_unconditionally(vise::NativeHandle target, vise::NativeHandle ped) {
    auto& ext = runtime_ext(this);
    if (!inv_.ready()) {
        ext.noclip_entity = {};
        noclip_target_ = {};
        noclip_has_pos_ = false;
        return;
    }

    // Collect every distinct entity that may have been frozen/collision-disabled:
    // the tracked noclip_entity, legacy noclip_target_, explicit target, current ped,
    // and current player vehicle.
    std::array<vise::NativeHandle, 5> candidates{};
    std::size_t count = 0u;
    auto push_unique = [&](vise::NativeHandle ent) {
        if (!ent.valid()) {
            return;
        }
        for (std::size_t i = 0u; i < count; ++i) {
            if (handles_equal(candidates[i], ent)) {
                return;
            }
        }
        if (count < candidates.size()) {
            candidates[count++] = ent;
        }
    };

    push_unique(ext.noclip_entity);
    push_unique(noclip_target_);
    push_unique(target);
    push_unique(ped);
    if (ped.valid()) {
        push_unique(get_player_vehicle(ped));
    }

    for (std::size_t i = 0u; i < count; ++i) {
        restore_entity_noclip_state(inv_, candidates[i]);
    }

    ext.noclip_entity = {};
    noclip_target_ = {};
    noclip_has_pos_ = false;
}

void Trainer::apply_noclip_tick(vise::NativeHandle ped, double dt) {
    auto& ext = runtime_ext(this);
    bool noclip_enabled = false;
    float noclip_speed = 35.0f;
    bool freecam_enabled = false;
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        noclip_enabled = self_.noclip;
        noclip_speed = self_.noclip_speed;
        freecam_enabled = camera_.freecam;
    }

    const auto target = get_move_target(ped);

    if (!noclip_enabled) {
        if (prev_noclip_ || noclip_target_.valid() || ext.noclip_entity.valid()) {
            stop_noclip_unconditionally(target, ped);
            prev_noclip_ = false;
        }
        return;
    }

    // Do not fight an active waypoint ground-Z sweep while probing terrain.
    if (pending_wp_.active) {
        return;
    }

    // If the player entered/exited a vehicle or swapped ped mid-noclip, IMMEDIATELY
    // unfreeze + restore collision on the OLD entity before freezing the new one.
    const vise::NativeHandle tracked = ext.noclip_entity.valid() ? ext.noclip_entity : noclip_target_;
    if (tracked.valid() && !handles_equal(tracked, target)) {
        restore_entity_noclip_state(inv_, tracked);
        if (noclip_target_.valid() && !handles_equal(noclip_target_, tracked) &&
            !handles_equal(noclip_target_, target)) {
            restore_entity_noclip_state(inv_, noclip_target_);
        }
        ext.noclip_entity = {};
        noclip_target_ = {};
        noclip_has_pos_ = false;
    }

    if (!prev_noclip_ || !noclip_has_pos_) {
        noclip_pos_ = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, target, false);
        noclip_has_pos_ = true;
    }

    ext.noclip_entity = target;
    noclip_target_ = target;
    prev_noclip_ = true;

    inv_.call<void>(natives::hash::FREEZE_ENTITY_POSITION, target, true);
    inv_.call<void>(natives::hash::SET_ENTITY_COMPLETELY_DISABLE_COL, target, false, true);
    inv_.call<void>(natives::hash::SET_ENTITY_VELOCITY, target, vise::Vec3{0.0f, 0.0f, 0.0f});

    const auto cam_rot = inv_.call<vise::Vec3>(natives::hash::GET_GAMEPLAY_CAM_ROT, static_cast<int32_t>(2));
    const auto fwd = cam_rot_to_forward(cam_rot);
    const float yaw_rad = cam_rot.z * kDegToRad;
    const vise::Vec3 right{std::cos(yaw_rad), std::sin(yaw_rad), 0.0f};

    vise::Vec3 move{0.0f, 0.0f, 0.0f};
    float speed_mult = 1.0f;
    if (!freecam_enabled && is_game_foreground()) {
        if (key_down('W')) {
            move.x += fwd.x; move.y += fwd.y; move.z += fwd.z;
        }
        if (key_down('S')) {
            move.x -= fwd.x; move.y -= fwd.y; move.z -= fwd.z;
        }
        if (key_down('D')) {
            move.x += right.x; move.y += right.y;
        }
        if (key_down('A')) {
            move.x -= right.x; move.y -= right.y;
        }
        if (key_down(VK_SPACE)) {
            move.z += 1.0f;
        }
        if (key_down(VK_CONTROL)) {
            move.z -= 1.0f;
        }
        if (key_down(VK_SHIFT)) {
            speed_mult = 2.5f;
        } else if (key_down(VK_MENU)) {
            speed_mult = 0.35f;
        }
    }

    const float len = std::sqrt(move.x * move.x + move.y * move.y + move.z * move.z);
    if (len > 0.001f) {
        const float step = (noclip_speed * speed_mult * static_cast<float>(dt)) / len;
        noclip_pos_.x += move.x * step;
        noclip_pos_.y += move.y * step;
        noclip_pos_.z += move.z * step;
    }

    inv_.call<void>(natives::hash::SET_ENTITY_COORDS_HEADING_NO_OFF,
                    target, noclip_pos_, cam_rot.z, false, false, 0.0f);
}

void Trainer::stop_freecam_unconditionally(vise::NativeHandle ped) {
    if (!inv_.ready()) {
        freecam_handle_ = -1;
        prev_freecam_ = false;
        freecam_has_state_ = false;
        freecam_frozen_ent_ = {};
        return;
    }

    inv_.call<void>(natives::hash::RENDER_SCRIPT_CAMS,
                    false, false, static_cast<int32_t>(0), true, false, static_cast<int32_t>(0));

    if (freecam_handle_ >= 0) {
        if (inv_.call<bool>(natives::hash::DOES_CAM_EXIST, freecam_handle_)) {
            inv_.call<void>(natives::hash::SET_CAM_ACTIVE, freecam_handle_, false);
            inv_.call<void>(natives::hash::DESTROY_CAM, freecam_handle_, false);
        }
        freecam_handle_ = -1;
    }

    if (!pending_wp_.active) {
        inv_.call<void>(natives::hash::CLEAR_FOCUS);
    }

    bool noclip_active = false;
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        noclip_active = self_.noclip;
    }

    if (!noclip_active && !pending_wp_.active) {
        if (freecam_frozen_ent_.valid() &&
            inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, freecam_frozen_ent_)) {
            inv_.call<void>(natives::hash::FREEZE_ENTITY_POSITION, freecam_frozen_ent_, false);
        }
        if (ped.valid()) {
            const auto target = get_move_target(ped);
            if (target.valid() && !handles_equal(target, freecam_frozen_ent_) &&
                inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, target)) {
                inv_.call<void>(natives::hash::FREEZE_ENTITY_POSITION, target, false);
            }
        }
    }

    freecam_frozen_ent_ = {};
    prev_freecam_ = false;
    freecam_has_state_ = false;
}

void Trainer::apply_camera_tick(vise::NativeHandle ped, double dt) {
    CameraState cst{};
    bool noclip_active = false;
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        cst = camera_;
        noclip_active = self_.noclip;
    }

    if (!cst.freecam) {
        if (prev_freecam_ || freecam_handle_ >= 0 || freecam_frozen_ent_.valid()) {
            stop_freecam_unconditionally(ped);
        }
        return;
    }

    if (freecam_handle_ >= 0 && !inv_.call<bool>(natives::hash::DOES_CAM_EXIST, freecam_handle_)) {
        freecam_handle_ = -1;
        freecam_has_state_ = false;
    }

    const float fov = std::clamp(cst.fov, 20.0f, 120.0f);
    const float blur = std::clamp(cst.motion_blur, 0.0f, 1.0f);

    if (freecam_handle_ < 0 || !freecam_has_state_) {
        freecam_pos_ = inv_.call<vise::Vec3>(natives::hash::GET_GAMEPLAY_CAM_COORD);
        freecam_rot_ = inv_.call<vise::Vec3>(natives::hash::GET_GAMEPLAY_CAM_ROT, static_cast<int32_t>(2));
        freecam_rot_.x = std::clamp(freecam_rot_.x, -89.0f, 89.0f);
        freecam_rot_.y = 0.0f;

        const int32_t cam = inv_.call<int32_t>(
            natives::hash::CREATE_CAMERA_WITH_PARAMS,
            kDefaultScriptedCameraHash, freecam_pos_, freecam_rot_, fov, true, static_cast<int32_t>(2));
        if (cam < 0 || !inv_.call<bool>(natives::hash::DOES_CAM_EXIST, cam)) {
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                camera_.freecam = false;
            }
            notify("Failed to create scripted freecam");
            return;
        }

        freecam_handle_ = cam;
        inv_.call<void>(natives::hash::SET_CAM_ACTIVE, freecam_handle_, true);
        inv_.call<void>(natives::hash::RENDER_SCRIPT_CAMS,
                        true, false, static_cast<int32_t>(0), true, false, static_cast<int32_t>(0));
        inv_.call<void>(natives::hash::SET_CAM_MOTION_BLUR_STRENGTH, freecam_handle_, blur);
        last_freecam_fov_ = fov;
        last_freecam_blur_ = blur;
        freecam_has_state_ = true;
        prev_freecam_ = true;
    }

    // Freeze player entity while flying freecam so WASD doesn't walk the ped off cliffs.
    if (cst.freeze_player && !noclip_active && !pending_wp_.active && ped.valid()) {
        const auto move_ent = get_move_target(ped);
        if (freecam_frozen_ent_.valid() && !handles_equal(freecam_frozen_ent_, move_ent) &&
            inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, freecam_frozen_ent_)) {
            inv_.call<void>(natives::hash::FREEZE_ENTITY_POSITION, freecam_frozen_ent_, false);
        }
        if (move_ent.valid()) {
            inv_.call<void>(natives::hash::FREEZE_ENTITY_POSITION, move_ent, true);
            freecam_frozen_ent_ = move_ent;
        }
    } else if (freecam_frozen_ent_.valid() && !noclip_active && !pending_wp_.active) {
        if (inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, freecam_frozen_ent_)) {
            inv_.call<void>(natives::hash::FREEZE_ENTITY_POSITION, freecam_frozen_ent_, false);
        }
        freecam_frozen_ent_ = {};
    }

    const float dt_f = static_cast<float>(dt);
    vise::Vec3 move{0.0f, 0.0f, 0.0f};
    float speed_mult = 1.0f;

    if (is_game_foreground()) {
        const float look_step = std::clamp(cst.look_speed, 30.0f, 180.0f) * dt_f;
        if (key_down('I')) {
            freecam_rot_.x += look_step;
        }
        if (key_down('K')) {
            freecam_rot_.x -= look_step;
        }
        if (key_down('J')) {
            freecam_rot_.z += look_step;
        }
        if (key_down('L')) {
            freecam_rot_.z -= look_step;
        }
        if (key_down('Q')) {
            freecam_rot_.y -= look_step * 0.75f;
        }
        if (key_down('E')) {
            freecam_rot_.y += look_step * 0.75f;
        }
        if (key_down('R')) {
            freecam_rot_.y = 0.0f;
        }

        freecam_rot_.x = std::clamp(freecam_rot_.x, -89.0f, 89.0f);
        freecam_rot_.y = std::clamp(freecam_rot_.y, -85.0f, 85.0f);
        while (freecam_rot_.z > 180.0f)  freecam_rot_.z -= 360.0f;
        while (freecam_rot_.z < -180.0f) freecam_rot_.z += 360.0f;

        const auto fwd = cam_rot_to_forward(freecam_rot_);
        const float yaw_rad = freecam_rot_.z * kDegToRad;
        const vise::Vec3 right{std::cos(yaw_rad), std::sin(yaw_rad), 0.0f};

        if (key_down('W')) {
            move.x += fwd.x; move.y += fwd.y; move.z += fwd.z;
        }
        if (key_down('S')) {
            move.x -= fwd.x; move.y -= fwd.y; move.z -= fwd.z;
        }
        if (key_down('D')) {
            move.x += right.x; move.y += right.y;
        }
        if (key_down('A')) {
            move.x -= right.x; move.y -= right.y;
        }
        if (key_down(VK_SPACE)) {
            move.z += 1.0f;
        }
        if (key_down(VK_CONTROL)) {
            move.z -= 1.0f;
        }
        if (key_down(VK_SHIFT)) {
            speed_mult = 2.5f;
        } else if (key_down(VK_MENU)) {
            speed_mult = 0.35f;
        }
    }

    const float len = std::sqrt(move.x * move.x + move.y * move.y + move.z * move.z);
    if (len > 0.001f) {
        const float step = (std::clamp(cst.speed, 5.0f, 150.0f) * speed_mult * dt_f) / len;
        freecam_pos_.x += move.x * step;
        freecam_pos_.y += move.y * step;
        freecam_pos_.z += move.z * step;
    }

    // Verified GTA VI 1.0.2.1 4-cell SET_CAM_COORD and 5-cell SET_CAM_ROT.
    inv_.call<void>(natives::hash::SET_CAM_COORD, freecam_handle_, freecam_pos_, false);
    inv_.call<void>(natives::hash::SET_CAM_ROT, freecam_handle_, freecam_rot_, static_cast<int32_t>(2), false);

    if (std::fabs(fov - last_freecam_fov_) > 0.01f) {
        inv_.call<void>(natives::hash::SET_CAM_FOV, freecam_handle_, fov);
        last_freecam_fov_ = fov;
    }
    if (std::fabs(blur - last_freecam_blur_) > 0.005f) {
        inv_.call<void>(natives::hash::SET_CAM_MOTION_BLUR_STRENGTH, freecam_handle_, blur);
        last_freecam_blur_ = blur;
    }
    if (!pending_wp_.active) {
        inv_.call<void>(natives::hash::SET_FOCUS_POS_AND_VEL, freecam_pos_, vise::Vec3{0.0f, 0.0f, 0.0f});
    }
}

void Trainer::apply_population_tick() {
    PopulationState pst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        pst = pop_;
    }

    if (std::fabs(pst.traffic_density - 1.0f) > 0.01f) {
        inv_.call<void>(natives::hash::SET_VEHICLE_DENSITY_MULT_FRAME, pst.traffic_density);
        inv_.call<void>(natives::hash::SET_RANDOM_VEH_DENSITY_MULT_FRAME, pst.traffic_density);
    }
    if (std::fabs(pst.parked_density - 1.0f) > 0.01f) {
        inv_.call<void>(natives::hash::SET_PARKED_VEH_DENSITY_MULT_FRAME, pst.parked_density);
    }
    if (std::fabs(pst.ped_density - 1.0f) > 0.01f) {
        inv_.call<void>(natives::hash::SET_PED_DENSITY_MULT_FRAME, pst.ped_density);
    }
    if (std::fabs(pst.scenario_ped_density - 1.0f) > 0.01f) {
        inv_.call<void>(natives::hash::SET_SCENARIO_PED_DENSITY_FRAME, pst.scenario_ped_density);
    }
}

void Trainer::apply_self_tick(vise::NativeHandle ped, double dt) {
    auto& ext = runtime_ext(this);
    SelfState st{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        st = self_;
    }

    // God mode
    if (st.god_mode) {
        if (ext.god_mode_ped.valid() && !handles_equal(ext.god_mode_ped, ped) &&
            inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, ext.god_mode_ped)) {
            inv_.call<void>(natives::hash::SET_ENTITY_INVINCIBLE, ext.god_mode_ped, false);
        }
        inv_.call<void>(natives::hash::SET_ENTITY_INVINCIBLE, ped, true);
        ext.god_mode_ped = ped;
        prev_god_mode_ = true;
    } else if (prev_god_mode_ || ext.god_mode_ped.valid()) {
        if (ext.god_mode_ped.valid() && !handles_equal(ext.god_mode_ped, ped) &&
            inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, ext.god_mode_ped)) {
            inv_.call<void>(natives::hash::SET_ENTITY_INVINCIBLE, ext.god_mode_ped, false);
        }
        inv_.call<void>(natives::hash::SET_ENTITY_INVINCIBLE, ped, false);
        ext.god_mode_ped = {};
        prev_god_mode_ = false;
    }

    // Infinite health
    if (st.infinite_health) {
        int32_t max_hp = inv_.call<int32_t>(natives::hash::GET_PED_MAX_HEALTH, ped);
        if (max_hp < 200) {
            max_hp = 200;
        }
        const int32_t cur_hp = inv_.call<int32_t>(natives::hash::GET_ENTITY_HEALTH, ped);
        if (cur_hp < max_hp) {
            inv_.call<void>(natives::hash::SET_ENTITY_HEALTH, ped, max_hp, vise::NativeHandle{}, false, false);
        }
    }

    // Entity damage proofs bitmask
    const uint32_t proofs_mask =
        (st.bulletproof    ? kProofBullet    : 0u) |
        (st.fireproof      ? kProofFire      : 0u) |
        (st.explosionproof ? kProofExplosion : 0u) |
        (st.meleeproof     ? kProofMelee     : 0u);
    if (proofs_mask != 0u) {
        if (ext.proofs_ped.valid() && !handles_equal(ext.proofs_ped, ped) &&
            inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, ext.proofs_ped)) {
            inv_.call<void>(natives::hash::SET_ENTITY_PROOFS, ext.proofs_ped, static_cast<uint32_t>(0u), false);
        }
        inv_.call<void>(natives::hash::SET_ENTITY_PROOFS, ped, proofs_mask, false);
        ext.proofs_ped = ped;
        last_proofs_mask_ = proofs_mask;
    } else if (last_proofs_mask_ != 0u || ext.proofs_ped.valid()) {
        if (ext.proofs_ped.valid() && !handles_equal(ext.proofs_ped, ped) &&
            inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, ext.proofs_ped)) {
            inv_.call<void>(natives::hash::SET_ENTITY_PROOFS, ext.proofs_ped, static_cast<uint32_t>(0u), false);
        }
        inv_.call<void>(natives::hash::SET_ENTITY_PROOFS, ped, static_cast<uint32_t>(0u), false);
        ext.proofs_ped = {};
        last_proofs_mask_ = 0u;
    }

    // No ragdoll
    if (st.no_ragdoll) {
        if (ext.no_ragdoll_ped.valid() && !handles_equal(ext.no_ragdoll_ped, ped) &&
            inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, ext.no_ragdoll_ped)) {
            inv_.call<void>(natives::hash::SET_PED_CAN_RAGDOLL, ext.no_ragdoll_ped, true);
        }
        inv_.call<void>(natives::hash::SET_PED_CAN_RAGDOLL, ped, false);
        ext.no_ragdoll_ped = ped;
        prev_no_ragdoll_ = true;
    } else if (prev_no_ragdoll_ || ext.no_ragdoll_ped.valid()) {
        if (ext.no_ragdoll_ped.valid() && !handles_equal(ext.no_ragdoll_ped, ped) &&
            inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, ext.no_ragdoll_ped)) {
            inv_.call<void>(natives::hash::SET_PED_CAN_RAGDOLL, ext.no_ragdoll_ped, true);
        }
        inv_.call<void>(natives::hash::SET_PED_CAN_RAGDOLL, ped, true);
        ext.no_ragdoll_ped = {};
        prev_no_ragdoll_ = false;
    }

    // Invisible (track invisible_ped explicitly so toggling OFF or swapping ped model always restores)
    if (st.invisible) {
        if (ext.invisible_ped.valid() && !handles_equal(ext.invisible_ped, ped)) {
            restore_ped_visibility_state(inv_, ext.invisible_ped);
        }
        inv_.call<void>(natives::hash::SET_ENTITY_VISIBLE, ped, false);
        inv_.call<void>(natives::hash::SET_ENTITY_ALPHA, ped, static_cast<int32_t>(0), false);
        ext.invisible_ped = ped;
        prev_invisible_ = true;
    } else if (prev_invisible_ || ext.invisible_ped.valid()) {
        if (ext.invisible_ped.valid() && !handles_equal(ext.invisible_ped, ped)) {
            restore_ped_visibility_state(inv_, ext.invisible_ped);
        }
        restore_ped_visibility_state(inv_, ped);
        ext.invisible_ped = {};
        prev_invisible_ = false;
    }

    // Fast run multiplier
    if (st.fast_run_mult > 1.01f) {
        if (ext.fast_run_ped.valid() && !handles_equal(ext.fast_run_ped, ped) &&
            inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, ext.fast_run_ped)) {
            inv_.call<void>(natives::hash::SET_PED_MOVE_RATE_OVERRIDE, ext.fast_run_ped, 1.0f);
        }
        inv_.call<void>(natives::hash::SET_PED_MOVE_RATE_OVERRIDE, ped, st.fast_run_mult);
        ext.fast_run_ped = ped;
        last_fast_run_mult_ = st.fast_run_mult;
    } else if (last_fast_run_mult_ > 1.01f || ext.fast_run_ped.valid()) {
        if (ext.fast_run_ped.valid() && !handles_equal(ext.fast_run_ped, ped) &&
            inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, ext.fast_run_ped)) {
            inv_.call<void>(natives::hash::SET_PED_MOVE_RATE_OVERRIDE, ext.fast_run_ped, 1.0f);
        }
        inv_.call<void>(natives::hash::SET_PED_MOVE_RATE_OVERRIDE, ped, 1.0f);
        ext.fast_run_ped = {};
        last_fast_run_mult_ = 1.0f;
    }

    // Infinite stamina
    if (st.infinite_stamina) {
        if (ext.inf_stamina_ped.valid() && !handles_equal(ext.inf_stamina_ped, ped) &&
            inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, ext.inf_stamina_ped)) {
            inv_.call<void>(natives::hash::SET_STAMINA_DEPLETION_MULT, ext.inf_stamina_ped, 1.0f);
        }
        inv_.call<void>(natives::hash::RESTORE_PED_STAMINA, ped, 100.0f);
        inv_.call<void>(natives::hash::SET_STAMINA_DEPLETION_MULT, ped, 0.0f);
        ext.inf_stamina_ped = ped;
        prev_inf_stamina_ = true;
    } else if (prev_inf_stamina_ || ext.inf_stamina_ped.valid()) {
        if (ext.inf_stamina_ped.valid() && !handles_equal(ext.inf_stamina_ped, ped) &&
            inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, ext.inf_stamina_ped)) {
            inv_.call<void>(natives::hash::SET_STAMINA_DEPLETION_MULT, ext.inf_stamina_ped, 1.0f);
        }
        inv_.call<void>(natives::hash::SET_STAMINA_DEPLETION_MULT, ped, 1.0f);
        ext.inf_stamina_ped = {};
        prev_inf_stamina_ = false;
    }

    // Noclip (handles its own freeze/collision/unfreeze lifecycle)
    apply_noclip_tick(ped, dt);

    // Low / Zero Gravity & Super Jump (only when on foot and not in noclip)
    const bool in_veh = get_player_vehicle(ped).valid();
    const bool fg = is_game_foreground();
    const bool space_now = fg && key_down(VK_SPACE);
    const bool space_edge = space_now && !prev_space_down_;
    prev_space_down_ = space_now;

    if (super_jump_cooldown_ > 0.0) {
        super_jump_cooldown_ = std::max(0.0, super_jump_cooldown_ - dt);
    }

    if (st.low_gravity) {
        if (ext.no_gravity_ped.valid() && !handles_equal(ext.no_gravity_ped, ped)) {
            restore_ped_gravity_state(inv_, ext.no_gravity_ped);
        }
        inv_.call<void>(natives::hash::SET_PED_GRAVITY, ped, false);
        inv_.call<void>(natives::hash::SET_ENTITY_HAS_GRAVITY, ped, false);
        ext.no_gravity_ped = ped;
        prev_low_gravity_ = true;

        if (!in_veh && !st.noclip && space_now) {
            auto vel = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_VELOCITY, ped, static_cast<int32_t>(-1));
            vel.z = std::clamp(vel.z + 14.0f * static_cast<float>(dt), 2.8f, 9.5f);
            inv_.call<void>(natives::hash::SET_ENTITY_VELOCITY, ped, vel);
        }
    } else if (prev_low_gravity_ || ext.no_gravity_ped.valid()) {
        if (ext.no_gravity_ped.valid() && !handles_equal(ext.no_gravity_ped, ped)) {
            restore_ped_gravity_state(inv_, ext.no_gravity_ped);
        }
        restore_ped_gravity_state(inv_, ped);
        ext.no_gravity_ped = {};
        prev_low_gravity_ = false;
    }

    if (st.super_jump && !in_veh && !st.noclip && space_edge && super_jump_cooldown_ <= 0.0) {
        auto vel = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_VELOCITY, ped, static_cast<int32_t>(-1));
        const auto fwd = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_FORWARD_VECTOR, ped);
        vel.x += fwd.x * 3.5f;
        vel.y += fwd.y * 3.5f;
        vel.z = std::max(vel.z + 12.0f, 14.0f);
        inv_.call<void>(natives::hash::SET_ENTITY_VELOCITY, ped, vel);
        super_jump_cooldown_ = 0.35;
    }
}

void Trainer::apply_wanted_tick(vise::NativeHandle ped) {
    WantedState wst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        wst = wanted_;
    }

    if (wst.never_wanted) {
        inv_.call<void>(natives::hash::SET_MAX_WANTED_LEVEL, static_cast<int32_t>(0));
        inv_.call<void>(natives::hash::CLEAR_PLAYER_WANTED_LEVEL, ped);
        prev_never_wanted_ = true;
    } else if (prev_never_wanted_) {
        inv_.call<void>(natives::hash::SET_MAX_WANTED_LEVEL, static_cast<int32_t>(wst.max_wanted_level));
        prev_never_wanted_ = false;
    }

    if (wst.police_ignore) {
        inv_.call<void>(natives::hash::SET_POLICE_IGNORE_PLAYER, ped, true);
    }
    if (wst.crimes_no_stars) {
        inv_.call<void>(natives::hash::SET_WANTED_ACTION_IGNORED_FOR_PED, ped, true);
    }
}

void Trainer::apply_vehicle_tick(vise::NativeHandle ped, double dt) {
    auto& ext = runtime_ext(this);
    VehicleState vst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        vst = vehicle_;
    }

    const auto veh = get_player_vehicle(ped);

    // Restore tracked vehicle gravity / god mode even if the player has already
    // exited the vehicle when toggling OFF.
    if (!vst.no_gravity && (prev_veh_no_grav_ || ext.no_gravity_veh.valid())) {
        if (ext.no_gravity_veh.valid() && !handles_equal(ext.no_gravity_veh, veh)) {
            restore_veh_gravity_state(inv_, ext.no_gravity_veh);
        }
        if (veh.valid()) {
            restore_veh_gravity_state(inv_, veh);
        }
        ext.no_gravity_veh = {};
        prev_veh_no_grav_ = false;
    }

    if (!vst.god_mode && (prev_veh_god_ || ext.god_mode_veh.valid())) {
        if (ext.god_mode_veh.valid() && !handles_equal(ext.god_mode_veh, veh) &&
            inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, ext.god_mode_veh)) {
            inv_.call<void>(natives::hash::SET_ENTITY_INVINCIBLE, ext.god_mode_veh, false);
        }
        if (veh.valid()) {
            inv_.call<void>(natives::hash::SET_ENTITY_INVINCIBLE, veh, false);
        }
        ext.god_mode_veh = {};
        prev_veh_god_ = false;
    }

    if (!veh.valid()) {
        last_veh_handle_ = {};
        return;
    }

    last_veh_handle_ = veh;

    // Vehicle God Mode
    if (vst.god_mode) {
        if (ext.god_mode_veh.valid() && !handles_equal(ext.god_mode_veh, veh) &&
            inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, ext.god_mode_veh)) {
            inv_.call<void>(natives::hash::SET_ENTITY_INVINCIBLE, ext.god_mode_veh, false);
        }
        inv_.call<void>(natives::hash::SET_ENTITY_INVINCIBLE, veh, true);
        ext.god_mode_veh = veh;
        prev_veh_god_ = true;
        veh_repair_timer_ += dt;
        if (veh_repair_timer_ >= 0.5) {
            veh_repair_timer_ = 0.0;
            inv_.call<void>(natives::hash::SET_VEHICLE_FIXED, veh);
            inv_.call<void>(natives::hash::SET_VEHICLE_ENGINE_HEALTH, veh, 1000.0f);
        }
    }

    // Bulletproof tyres
    if (vst.bulletproof_tyres) {
        inv_.call<void>(natives::hash::SET_VEHICLE_TYRES_CAN_BURST, veh, false);
    }

    // Auto-clean
    if (vst.auto_clean) {
        inv_.call<void>(natives::hash::SET_VEHICLE_DIRT_LEVEL, veh, 0.0f);
    }

    // Auto-flip upright (only when not on all wheels and nearly stopped)
    if (vst.auto_flip) {
        veh_flip_timer_ += dt;
        if (veh_flip_timer_ >= 0.35) {
            veh_flip_timer_ = 0.0;
            const bool on_wheels = inv_.call<bool>(natives::hash::IS_VEHICLE_ON_ALL_WHEELS, veh);
            const float speed = inv_.call<float>(natives::hash::GET_ENTITY_SPEED, veh);
            if (!on_wheels && speed < 3.0f) {
                inv_.call<bool>(natives::hash::SET_VEHICLE_ON_GROUND_PROPERLY,
                                veh, true, static_cast<int32_t>(0), false);
            }
        }
    }

    // Vehicle No Gravity (track no_gravity_veh explicitly so switching or toggling OFF restores)
    if (vst.no_gravity) {
        if (ext.no_gravity_veh.valid() && !handles_equal(ext.no_gravity_veh, veh)) {
            restore_veh_gravity_state(inv_, ext.no_gravity_veh);
        }
        inv_.call<void>(natives::hash::SET_VEHICLE_GRAVITY, veh, false);
        inv_.call<void>(natives::hash::SET_ENTITY_HAS_GRAVITY, veh, false);
        ext.no_gravity_veh = veh;
        prev_veh_no_grav_ = true;
    }

    // Top speed multiplier
    if (vst.top_speed_mult > 1.01f) {
        inv_.call<void>(natives::hash::MODIFY_VEHICLE_TOP_SPEED, veh, vst.top_speed_mult);
        ext.top_speed_veh = veh;
    } else if (ext.top_speed_veh.valid() && handles_equal(ext.top_speed_veh, veh)) {
        inv_.call<void>(natives::hash::MODIFY_VEHICLE_TOP_SPEED, veh, 1.0f);
        ext.top_speed_veh = {};
    }

    // Horn Boost ('E' key smooth forward acceleration while driving; skip during freecam roll)
    bool freecam_on = false;
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        freecam_on = camera_.freecam;
    }
    if (vst.horn_boost && !freecam_on && is_game_foreground() && key_down('E')) {
        const float cur_speed = inv_.call<float>(natives::hash::GET_ENTITY_SPEED, veh);
        const float next_speed = std::min(cur_speed + 55.0f * static_cast<float>(dt), vst.boost_speed);
        inv_.call<void>(natives::hash::SET_VEHICLE_FORWARD_SPEED, veh, std::max(next_speed, 18.0f), false);
    }

    // Infinite Nitrous (verified VEHICLE::_SET_NITROUS_LEVEL fraction 1.0f)
    if (vst.infinite_nitrous) {
        inv_.call<void>(natives::hash::SET_NITROUS_LEVEL, veh, 1.0f);
    }
}

bool Trainer::raycast_from_camera(vise::NativeHandle ignore_ent, float max_dist, vise::Vec3& out_hit) const {
    if (!inv_.ready()) {
        return false;
    }
    const auto cam_pos = inv_.call<vise::Vec3>(natives::hash::GET_GAMEPLAY_CAM_COORD);
    const auto cam_rot = inv_.call<vise::Vec3>(natives::hash::GET_GAMEPLAY_CAM_ROT, static_cast<int32_t>(2));
    const auto fwd = cam_rot_to_forward(cam_rot);

    const vise::Vec3 start_pos{
        cam_pos.x + fwd.x * 1.25f,
        cam_pos.y + fwd.y * 1.25f,
        cam_pos.z + fwd.z * 1.25f,
    };
    const vise::Vec3 end_pos{
        cam_pos.x + fwd.x * max_dist,
        cam_pos.y + fwd.y * max_dist,
        cam_pos.z + fwd.z * max_dist,
    };

    const int32_t handle = inv_.call<int32_t>(
        natives::hash::START_EXPENSIVE_SYNC_LOS_PROBE,
        start_pos, end_pos, static_cast<int32_t>(-1), ignore_ent, static_cast<int32_t>(4));
    if (handle == 0) {
        return false;
    }

    int32_t did_hit = 0;
    natives::AlignedVec3 hit_coords{};
    natives::AlignedVec3 hit_normal{};
    vise::NativeHandle hit_entity{};

    const int32_t status = inv_.call<int32_t>(
        natives::hash::GET_SHAPE_TEST_RESULT,
        handle, &did_hit, &hit_coords, &hit_normal, &hit_entity, false);
    if (status == 2 && did_hit != 0) {
        out_hit = hit_coords.to_vec3();
        return true;
    }
    return false;
}

void Trainer::apply_weapon_tick(vise::NativeHandle ped, double dt) {
    WeaponState wst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        wst = weapon_;
    }

    if (wst.infinite_ammo) {
        inv_.call<void>(natives::hash::SET_PED_INFINITE_AMMO_ALL, ped, true);
    }
    if (wst.no_reload) {
        inv_.call<void>(natives::hash::SET_PED_INFINITE_AMMO_CLIP, ped, true);
    }
    if (wst.explosive_ammo) {
        const int32_t pid = inv_.call<int32_t>(natives::hash::PLAYER_ID);
        inv_.call<void>(natives::hash::SET_EXPLOSIVE_AMMO_CHEAT, pid, true);
    }

    if (special_ammo_cooldown_ > 0.0) {
        special_ammo_cooldown_ = std::max(0.0, special_ammo_cooldown_ - dt);
    }

    const bool any_special = wst.teleport_gun || wst.explosion_gun || wst.airstrike_gun;
    if (!any_special || special_ammo_cooldown_ > 0.0) {
        return;
    }

    if (!inv_.call<bool>(natives::hash::IS_PED_SHOOTING, ped)) {
        return;
    }

    vise::Vec3 impact{};
    if (!raycast_from_camera(ped, 250.0f, impact)) {
        return;
    }

    special_ammo_cooldown_ = 0.20;
    const int32_t exp_tag = static_cast<int32_t>(std::clamp(wst.explosion_type, 0, 67));

    if (wst.explosion_gun) {
        inv_.call<void>(natives::hash::ADD_EXPLOSION,
                        impact, exp_tag, 1.0f, true, false, 0.35f);
    }

    if (wst.airstrike_gun) {
        constexpr std::array<vise::Vec3, 5> kOffsets = {{
            { 0.0f,  0.0f, 0.2f},
            { 4.5f,  0.0f, 0.5f},
            {-4.5f,  0.0f, 0.5f},
            { 0.0f,  4.5f, 0.5f},
            { 0.0f, -4.5f, 0.5f},
        }};
        for (const auto& off : kOffsets) {
            const vise::Vec3 pt{impact.x + off.x, impact.y + off.y, impact.z + off.z};
            inv_.call<void>(natives::hash::ADD_EXPLOSION,
                            pt, exp_tag, 1.25f, true, false, 0.5f);
        }
    }

    if (wst.teleport_gun) {
        const float hdg = inv_.call<float>(natives::hash::GET_ENTITY_HEADING, ped);
        teleport_entity_safe(ped, {impact.x, impact.y, impact.z + 1.0f}, hdg, true);
    }
}

void Trainer::begin_vehicle_spawn(const std::string& model_name, const std::string& display_name) {
    if (!inv_.ready()) {
        notify("Natives unavailable");
        return;
    }

    // Release any previously pending model hash cleanly.
    if (pending_spawn_.phase != SpawnPhase::Idle && pending_spawn_.model_hash != 0u) {
        inv_.call<void>(natives::hash::SET_MODEL_AS_NO_LONGER_NEEDED, pending_spawn_.model_hash);
        pending_spawn_ = {};
    }

    const uint64_t mhash = natives::model_hash64(model_name);
    if (!inv_.call<bool>(natives::hash::IS_MODEL_VALID, mhash)) {
        notify("Invalid model: " + model_name);
        return;
    }

    inv_.call<void>(natives::hash::REQUEST_MODEL, mhash);

    pending_spawn_.phase = SpawnPhase::WaitingModel;
    pending_spawn_.model_name = model_name;
    pending_spawn_.display_name = display_name;
    pending_spawn_.model_hash = mhash;
    pending_spawn_.elapsed_sec = 0.0;
    notify("Loading " + display_name + "...");
}

void Trainer::advance_vehicle_spawn(vise::NativeHandle ped, double dt) {
    if (pending_spawn_.phase == SpawnPhase::Idle) {
        return;
    }
    auto& ext = runtime_ext(this);
    pending_spawn_.elapsed_sec += dt;

    if (pending_spawn_.phase == SpawnPhase::WaitingModel) {
        if (!inv_.call<bool>(natives::hash::HAS_MODEL_LOADED, pending_spawn_.model_hash)) {
            if (pending_spawn_.elapsed_sec > 5.0) {
                if (pending_spawn_.model_hash != 0u) {
                    inv_.call<void>(natives::hash::SET_MODEL_AS_NO_LONGER_NEEDED, pending_spawn_.model_hash);
                }
                notify("Timed out loading " + pending_spawn_.display_name);
                pending_spawn_ = {};
            }
            return;
        }

        const auto cur_veh = get_player_vehicle(ped);
        const auto anchor = cur_veh.valid() ? cur_veh : ped;
        const float forward_offset = cur_veh.valid() ? 8.5f : 5.0f;

        const auto anchor_pos = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, anchor, false);
        const auto fwd = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_FORWARD_VECTOR, anchor);
        const float hdg = inv_.call<float>(natives::hash::GET_ENTITY_HEADING, anchor);

        pending_spawn_.spawn_pos = {
            anchor_pos.x + fwd.x * forward_offset,
            anchor_pos.y + fwd.y * forward_offset,
            anchor_pos.z + 0.5f,
        };
        pending_spawn_.spawn_heading = hdg;
        pending_spawn_.prev_ped_veh = cur_veh;

        // Verified 14-cell CREATE_VEHICLE_ASYNC (0xE964952958DEF7B3) call frame:
        //   +0x00 (cell 0):    u64 MurmurHash3-64 modelHash
        //   +0x08 (cell 1):    u32 setupHash (0)
        //   +0x10 (cell 2):    ptr (0)
        //   +0x18 (cell 3):    0
        //   +0x20 (cells 4-5): Vec3 spawn_pos
        //   +0x30 (cell 6):    f32 heading
        //   +0x38..+0x58 (cells 7-11): flags / reserved (0)
        //   +0x60 (cell 12):   u64 async param (0)
        //   +0x68 (cell 13):   i32 async flags (0)
        vise::NativeCall nc{};
        nc.push_u64(pending_spawn_.model_hash);
        nc.push_u64(0u);
        nc.push_u64(0u);
        nc.push_u64(0u);
        nc.push_vec3(pending_spawn_.spawn_pos);
        nc.push_f32(pending_spawn_.spawn_heading);
        nc.push_u64(0u);
        nc.push_u64(0u);
        nc.push_u64(0u);
        nc.push_u64(0u);
        nc.push_u64(0u);
        nc.push_u64(0u);
        nc.push_i32(0);
        if (!inv_.call_raw(natives::hash::CREATE_VEHICLE_ASYNC, nc)) {
            if (pending_spawn_.model_hash != 0u) {
                inv_.call<void>(natives::hash::SET_MODEL_AS_NO_LONGER_NEEDED, pending_spawn_.model_hash);
            }
            notify("Failed to spawn " + pending_spawn_.display_name);
            pending_spawn_ = {};
            return;
        }

        pending_spawn_.phase = SpawnPhase::FindingVehicle;
        pending_spawn_.elapsed_sec = 0.0;
        return;
    }

    if (pending_spawn_.phase == SpawnPhase::FindingVehicle) {
        auto found = inv_.call<vise::NativeHandle>(
            natives::hash::GET_CLOSEST_VEHICLE,
            pending_spawn_.spawn_pos, 14.0f, pending_spawn_.model_hash, static_cast<int32_t>(70));
        if (!found.valid() || handles_equal(found, pending_spawn_.prev_ped_veh) ||
            handles_equal(found, last_spawned_veh_)) {
            found = inv_.call<vise::NativeHandle>(
                natives::hash::GET_CLOSEST_VEHICLE,
                pending_spawn_.spawn_pos, 18.0f, pending_spawn_.model_hash, static_cast<int32_t>(71));
        }

        const bool is_new = found.valid() &&
                            inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, found) &&
                            !handles_equal(found, pending_spawn_.prev_ped_veh) &&
                            !handles_equal(found, last_spawned_veh_);

        if (is_new) {
            bool spawn_inside = true;
            bool delete_prev = true;
            bool spawn_god = false;
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                spawn_inside = vehicle_.spawn_inside;
                delete_prev = vehicle_.delete_previous_spawn;
                spawn_god = vehicle_.spawn_godmode;
            }

            inv_.call<void>(natives::hash::SET_ENTITY_AS_MISSION_ENTITY, found, true, true);
            inv_.call<bool>(natives::hash::SET_VEHICLE_ON_GROUND_PROPERLY,
                            found, true, static_cast<int32_t>(0), false);
            if (spawn_god) {
                inv_.call<void>(natives::hash::SET_ENTITY_INVINCIBLE, found, true);
                inv_.call<void>(natives::hash::SET_VEHICLE_TYRES_CAN_BURST, found, false);
            }
            if (spawn_inside) {
                const auto cur_veh = get_player_vehicle(ped);
                if (cur_veh.valid() && !handles_equal(cur_veh, found)) {
                    // Cleanly unfreeze/restore old vehicle if noclip was attached to it,
                    // then detach ped tasks before warping into the new driver seat.
                    if (handles_equal(ext.noclip_entity, cur_veh) || handles_equal(noclip_target_, cur_veh)) {
                        restore_entity_noclip_state(inv_, cur_veh);
                        ext.noclip_entity = {};
                        noclip_target_ = {};
                        noclip_has_pos_ = false;
                    }
                    inv_.call<void>(natives::hash::CLEAR_PED_TASKS_IMMEDIATELY, ped, false, false);
                }
                inv_.call<void>(natives::hash::SET_PED_INTO_VEHICLE, ped, found, static_cast<int32_t>(-1));
                inv_.call<void>(natives::hash::SET_VEHICLE_ENGINE_ON, found, true, true, false);
            }

            const auto active_veh_after = get_player_vehicle(ped);
            if (delete_prev && last_spawned_veh_.valid() &&
                !handles_equal(last_spawned_veh_, found) &&
                !handles_equal(last_spawned_veh_, active_veh_after) &&
                inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, last_spawned_veh_)) {
                if (handles_equal(ext.noclip_entity, last_spawned_veh_) ||
                    handles_equal(noclip_target_, last_spawned_veh_)) {
                    restore_entity_noclip_state(inv_, last_spawned_veh_);
                    noclip_target_ = {};
                    noclip_has_pos_ = false;
                }
                ext.clear_vehicle_refs(last_spawned_veh_);
                inv_.call<void>(natives::hash::SET_ENTITY_AS_MISSION_ENTITY, last_spawned_veh_, true, true);
                inv_.call<void>(natives::hash::DELETE_ENTITY_DEFERRED, last_spawned_veh_);
            }

            last_spawned_veh_ = found;
            if (pending_spawn_.model_hash != 0u) {
                inv_.call<void>(natives::hash::SET_MODEL_AS_NO_LONGER_NEEDED, pending_spawn_.model_hash);
            }
            notify("Spawned " + pending_spawn_.display_name);
            pending_spawn_ = {};
            return;
        }

        if (pending_spawn_.elapsed_sec > 3.0) {
            if (pending_spawn_.model_hash != 0u) {
                inv_.call<void>(natives::hash::SET_MODEL_AS_NO_LONGER_NEEDED, pending_spawn_.model_hash);
            }
            notify("Spawn requested: " + pending_spawn_.display_name);
            pending_spawn_ = {};
        }
    }
}

void Trainer::begin_ped_model_swap(const std::string& model_name, const std::string& display_name) {
    if (!inv_.ready()) {
        notify("Natives unavailable");
        return;
    }

    if (pending_ped_swap_.active && pending_ped_swap_.model_hash != 0u) {
        inv_.call<void>(natives::hash::SET_MODEL_AS_NO_LONGER_NEEDED, pending_ped_swap_.model_hash);
        pending_ped_swap_ = {};
    }

    const uint64_t mhash = natives::model_hash64(model_name);
    if (!inv_.call<bool>(natives::hash::IS_MODEL_VALID, mhash)) {
        notify("Invalid ped model: " + model_name);
        return;
    }

    inv_.call<void>(natives::hash::REQUEST_MODEL, mhash);

    pending_ped_swap_.active = true;
    pending_ped_swap_.model_name = model_name;
    pending_ped_swap_.display_name = display_name;
    pending_ped_swap_.model_hash = mhash;
    pending_ped_swap_.elapsed_sec = 0.0;
    notify("Loading model " + display_name + "...");
}

void Trainer::advance_ped_model_swap(double dt) {
    if (!pending_ped_swap_.active) {
        return;
    }
    pending_ped_swap_.elapsed_sec += dt;

    if (!inv_.call<bool>(natives::hash::HAS_MODEL_LOADED, pending_ped_swap_.model_hash)) {
        if (pending_ped_swap_.elapsed_sec > 5.0) {
            inv_.call<void>(natives::hash::SET_MODEL_AS_NO_LONGER_NEEDED, pending_ped_swap_.model_hash);
            notify("Timed out loading " + pending_ped_swap_.display_name);
            pending_ped_swap_ = {};
        }
        return;
    }

    auto& ext = runtime_ext(this);
    const auto old_ped = get_player_ped();
    if (ext.invisible_ped.valid()) {
        restore_ped_visibility_state(inv_, ext.invisible_ped);
        ext.invisible_ped = {};
    }
    if (ext.no_gravity_ped.valid()) {
        restore_ped_gravity_state(inv_, ext.no_gravity_ped);
        ext.no_gravity_ped = {};
    }
    if (old_ped.valid() && (handles_equal(ext.noclip_entity, old_ped) || handles_equal(noclip_target_, old_ped))) {
        restore_entity_noclip_state(inv_, old_ped);
        ext.noclip_entity = {};
        noclip_target_ = {};
        noclip_has_pos_ = false;
    }

    const int32_t pid = inv_.call<int32_t>(natives::hash::PLAYER_ID);
    inv_.call<void>(natives::hash::SET_PLAYER_MODEL, pid, pending_ped_swap_.model_hash, false);
    inv_.call<void>(natives::hash::SET_MODEL_AS_NO_LONGER_NEEDED, pending_ped_swap_.model_hash);

    // Ensure the freshly spawned ped starts visible unless Invisible is still enabled.
    bool still_invisible = false;
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        still_invisible = self_.invisible;
    }
    if (!still_invisible) {
        const auto new_ped = get_player_ped();
        if (new_ped.valid()) {
            restore_ped_visibility_state(inv_, new_ped);
        }
    }

    notify("Swapped model to " + pending_ped_swap_.display_name);
    pending_ped_swap_ = {};
}

void Trainer::prune_companions() {
    if (!inv_.ready()) {
        companions_.clear();
    } else {
        companions_.erase(
            std::remove_if(companions_.begin(), companions_.end(),
                [this](const CompanionEntry& c) {
                    return !c.ped.valid() || !inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, c.ped);
                }),
            companions_.end());
    }
    std::lock_guard<std::mutex> lk(state_mutex_);
    bodyguard_.active_count = static_cast<int>(companions_.size());
}

void Trainer::apply_companions_tick(vise::NativeHandle /*ped*/, double dt) {
    if (companions_.empty()) {
        return;
    }

    companion_prune_timer_ += dt;
    if (companion_prune_timer_ < 0.5) {
        return;
    }
    companion_prune_timer_ = 0.0;

    prune_companions();

    bool invinc = false;
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        invinc = bodyguard_.invincible;
    }
    if (invinc) {
        for (const auto& c : companions_) {
            inv_.call<void>(natives::hash::SET_ENTITY_INVINCIBLE, c.ped, true);
        }
    }
}

void Trainer::begin_companion_spawn(const std::string& model_name, const std::string& display_name, bool is_wildlife) {
    if (!inv_.ready()) {
        notify("Natives unavailable");
        return;
    }

    prune_companions();
    if (companions_.size() >= kMaxCompanions) {
        notify("Companion limit reached (8/8) - delete one first");
        return;
    }

    if (pending_companion_.phase != CompanionSpawnPhase::Idle && pending_companion_.model_hash != 0u) {
        inv_.call<void>(natives::hash::SET_MODEL_AS_NO_LONGER_NEEDED, pending_companion_.model_hash);
        pending_companion_ = {};
    }

    const uint64_t mhash = natives::model_hash64(model_name);
    if (!inv_.call<bool>(natives::hash::IS_MODEL_VALID, mhash) ||
        !inv_.call<bool>(natives::hash::IS_MODEL_A_PED, mhash)) {
        notify("Invalid ped model: " + model_name);
        return;
    }

    inv_.call<void>(natives::hash::REQUEST_MODEL, mhash);

    pending_companion_.phase = CompanionSpawnPhase::WaitingModel;
    pending_companion_.model_name = model_name;
    pending_companion_.display_name = display_name;
    pending_companion_.model_hash = mhash;
    pending_companion_.is_wildlife = is_wildlife;
    pending_companion_.elapsed_sec = 0.0;
    notify("Loading companion " + display_name + "...");
}

void Trainer::advance_companion_spawn(vise::NativeHandle ped, double dt) {
    if (pending_companion_.phase == CompanionSpawnPhase::Idle) {
        return;
    }
    pending_companion_.elapsed_sec += dt;

    if (pending_companion_.phase == CompanionSpawnPhase::WaitingModel) {
        if (!inv_.call<bool>(natives::hash::HAS_MODEL_LOADED, pending_companion_.model_hash)) {
            if (pending_companion_.elapsed_sec > 5.0) {
                if (pending_companion_.model_hash != 0u) {
                    inv_.call<void>(natives::hash::SET_MODEL_AS_NO_LONGER_NEEDED, pending_companion_.model_hash);
                }
                notify("Timed out loading " + pending_companion_.display_name);
                pending_companion_ = {};
            }
            return;
        }

        const auto pos = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, ped, false);
        const auto fwd = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_FORWARD_VECTOR, ped);
        const float hdg = inv_.call<float>(natives::hash::GET_ENTITY_HEADING, ped);

        // Spread lateral offset cleanly when spawning multiple companions at 3m ahead.
        const size_t slot = companions_.size() % kMaxCompanions;
        const float lateral = (slot == 0u)
                                  ? 0.0f
                                  : (((slot % 2u) == 1u ? 1.0f : -1.0f) *
                                     (1.1f * static_cast<float>((slot + 1u) / 2u)));
        const vise::Vec3 right{fwd.y, -fwd.x, 0.0f};

        pending_companion_.spawn_pos = {
            pos.x + fwd.x * 3.0f + right.x * lateral,
            pos.y + fwd.y * 3.0f + right.y * lateral,
            pos.z + 0.25f,
        };
        pending_companion_.spawn_heading = hdg;

        // Verified 13-cell PED::_CREATE_PED_OUTFIT (0xC3A8018F37C83A00) call frame:
        //   +0x00 (cell 0):     u64 MurmurHash3-64 modelHash
        //   +0x08 (cells 1-2):  Vec3 spawn_pos
        //   +0x18 (cell 3):     f32 heading
        //   +0x20 (cell 4):     bool flagA (false = non-networked SP)
        //   +0x28 (cell 5):     bool flagB (true = script host / mission ped)
        //   +0x30 (cell 6):     i32 unused (0)
        //   +0x38 (cells 7-8):  Vec3 appearance ({0, 0, 0})
        //   +0x48 (cell 9):     bool flagD (false)
        //   +0x50 (cells 10-11): 16B NativeHandle cancelToken ({0, 0})
        //   +0x60 (cell 12):    i32 typeHandle (0)
        vise::NativeCall nc{};
        nc.push_u64(pending_companion_.model_hash);
        nc.push_vec3(pending_companion_.spawn_pos);
        nc.push_f32(pending_companion_.spawn_heading);
        nc.push_bool(false);
        nc.push_bool(true);
        nc.push_i32(0);
        nc.push_vec3(vise::Vec3{0.0f, 0.0f, 0.0f});
        nc.push_bool(false);
        nc.push_handle(vise::NativeHandle{});
        nc.push_i32(0);

        if (!inv_.call_raw(natives::hash::CREATE_PED_OUTFIT, nc)) {
            if (pending_companion_.model_hash != 0u) {
                inv_.call<void>(natives::hash::SET_MODEL_AS_NO_LONGER_NEEDED, pending_companion_.model_hash);
            }
            notify("Failed to spawn " + pending_companion_.display_name);
            pending_companion_ = {};
            return;
        }

        pending_companion_.phase = CompanionSpawnPhase::FindingPed;
        pending_companion_.elapsed_sec = 0.0;
        return;
    }

    if (pending_companion_.phase == CompanionSpawnPhase::FindingPed) {
        auto is_already_tracked = [this](vise::NativeHandle h) {
            for (const auto& c : companions_) {
                if (handles_equal(c.ped, h)) {
                    return true;
                }
            }
            return false;
        };

        auto is_matching_ped = [&](vise::NativeHandle cand) {
            if (!cand.valid() || handles_equal(cand, ped) || is_already_tracked(cand)) {
                return false;
            }
            if (!inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, cand)) {
                return false;
            }
            if (inv_.call<bool>(natives::hash::IS_PED_A_PLAYER, cand)) {
                return false;
            }
            const uint64_t ent_model = inv_.call<uint64_t>(natives::hash::GET_ENTITY_MODEL, cand);
            return ent_model == pending_companion_.model_hash;
        };

        alignas(16) vise::NativeHandle found{};
        bool ok = inv_.call<bool>(
            natives::hash::GET_CLOSEST_PED,
            pending_companion_.spawn_pos, 10.0f,
            true, true, &found,
            false, false, false, false);
        if (!ok || !is_matching_ped(found)) {
            found = {};
            ok = inv_.call<bool>(
                natives::hash::GET_CLOSEST_PED,
                pending_companion_.spawn_pos, 16.0f,
                true, true, &found,
                true, true, false, false);
        }

        if (ok && is_matching_ped(found)) {
            bool invinc = false;
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                invinc = bodyguard_.invincible;
            }

            inv_.call<void>(natives::hash::SET_ENTITY_AS_MISSION_ENTITY, found, true, true);
            if (invinc) {
                inv_.call<void>(natives::hash::SET_ENTITY_INVINCIBLE, found, true);
            }

            const auto grp = inv_.call<vise::NativeHandle>(natives::hash::GET_PED_GROUP_INDEX, ped);
            if (grp.valid()) {
                inv_.call<void>(natives::hash::SET_PED_AS_GROUP_MEMBER, found, grp);
            }
            inv_.call<void>(natives::hash::SET_PED_COMBAT_ABILITY, found, static_cast<int32_t>(2));
            inv_.call<void>(natives::hash::SET_PED_KEEP_TASK, found, true);

            const size_t slot_idx = companions_.size() % kMaxCompanions;
            const auto& follow_off = kCompanionFollowOffsets[slot_idx];
            inv_.call<void>(
                natives::hash::TASK_FOLLOW_TO_OFFSET_OF_ENTITY,
                found, ped, follow_off, 2.5f, static_cast<int32_t>(-1), 2.0f,
                true, false, false, false, false);

            companions_.push_back(CompanionEntry{
                found,
                pending_companion_.model_hash,
                pending_companion_.is_wildlife,
                pending_companion_.display_name,
            });
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                bodyguard_.active_count = static_cast<int>(companions_.size());
            }

            if (pending_companion_.model_hash != 0u) {
                inv_.call<void>(natives::hash::SET_MODEL_AS_NO_LONGER_NEEDED, pending_companion_.model_hash);
            }
            notify("Spawned companion: " + pending_companion_.display_name +
                   " (" + std::to_string(companions_.size()) + "/8)");
            pending_companion_ = {};
            return;
        }

        if (pending_companion_.elapsed_sec > 3.0) {
            if (pending_companion_.model_hash != 0u) {
                inv_.call<void>(natives::hash::SET_MODEL_AS_NO_LONGER_NEEDED, pending_companion_.model_hash);
            }
            notify("Companion spawn requested: " + pending_companion_.display_name);
            pending_companion_ = {};
        }
    }
}

void Trainer::teleport_companions_to_player(vise::NativeHandle ped) {
    if (!inv_.ready() || !ped.valid()) {
        return;
    }
    prune_companions();
    if (companions_.empty()) {
        notify("No active companions");
        return;
    }

    const auto pos = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, ped, false);
    const auto fwd = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_FORWARD_VECTOR, ped);
    const float hdg = inv_.call<float>(natives::hash::GET_ENTITY_HEADING, ped);
    const vise::Vec3 right{fwd.y, -fwd.x, 0.0f};
    const auto grp = inv_.call<vise::NativeHandle>(natives::hash::GET_PED_GROUP_INDEX, ped);

    for (size_t i = 0; i < companions_.size(); ++i) {
        const auto& c = companions_[i];
        const auto& off = kCompanionFollowOffsets[i % kMaxCompanions];
        const vise::Vec3 dst{
            pos.x + right.x * off.x + fwd.x * (2.5f - off.y * 0.35f),
            pos.y + right.y * off.x + fwd.y * (2.5f - off.y * 0.35f),
            pos.z + 0.25f,
        };
        inv_.call<void>(natives::hash::SET_ENTITY_COORDS_HEADING_NO_OFF, c.ped, dst, hdg, false, false, 0.0f);
        if (grp.valid()) {
            inv_.call<void>(natives::hash::SET_PED_AS_GROUP_MEMBER, c.ped, grp);
        }
        inv_.call<void>(natives::hash::SET_PED_KEEP_TASK, c.ped, true);
        inv_.call<void>(
            natives::hash::TASK_FOLLOW_TO_OFFSET_OF_ENTITY,
            c.ped, ped, off, 2.5f, static_cast<int32_t>(-1), 2.0f,
            true, false, false, false, false);
    }

    notify("Teleported " + std::to_string(companions_.size()) + " companion(s) to you");
}

void Trainer::regroup_companions(vise::NativeHandle ped) {
    if (!inv_.ready() || !ped.valid()) {
        return;
    }
    prune_companions();
    if (companions_.empty()) {
        notify("No active companions");
        return;
    }

    const auto grp = inv_.call<vise::NativeHandle>(natives::hash::GET_PED_GROUP_INDEX, ped);
    for (size_t i = 0; i < companions_.size(); ++i) {
        const auto& c = companions_[i];
        if (grp.valid()) {
            inv_.call<void>(natives::hash::SET_PED_AS_GROUP_MEMBER, c.ped, grp);
        }
        inv_.call<void>(natives::hash::SET_PED_KEEP_TASK, c.ped, true);
        inv_.call<void>(
            natives::hash::TASK_FOLLOW_TO_OFFSET_OF_ENTITY,
            c.ped, ped, kCompanionFollowOffsets[i % kMaxCompanions],
            2.5f, static_cast<int32_t>(-1), 2.0f,
            true, false, false, false, false);
    }

    notify("Regrouped " + std::to_string(companions_.size()) + " companion(s)");
}

void Trainer::delete_all_companions(bool notify_user) {
    size_t deleted = 0u;
    if (inv_.ready()) {
        for (const auto& c : companions_) {
            if (c.ped.valid() && inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, c.ped)) {
                inv_.call<void>(natives::hash::REMOVE_PED_FROM_GROUP, c.ped);
                inv_.call<void>(natives::hash::SET_ENTITY_INVINCIBLE, c.ped, false);
                inv_.call<void>(natives::hash::SET_ENTITY_AS_MISSION_ENTITY, c.ped, true, true);
                inv_.call<void>(natives::hash::DELETE_ENTITY_DEFERRED, c.ped);
                ++deleted;
            }
        }
    }
    companions_.clear();
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        bodyguard_.active_count = 0;
    }
    if (notify_user) {
        if (deleted > 0u) {
            notify("Deleted " + std::to_string(deleted) + " companion(s)");
        } else {
            notify("No active companions to delete");
        }
    }
}

void Trainer::give_weapon_spec(vise::NativeHandle ped, const char* weapon_spec) {
    if (!inv_.ready() || !ped.valid() || weapon_spec == nullptr) {
        return;
    }

    // Verified 10-cell GIVE_WEAPON_TO_PED (0xF6B90B9A3B4F8493) layout:
    //   cells 0-1 (+0x00..+0x0F): 16-byte Ped handle
    //   cells 2-7 (+0x10..+0x3F): 0x30-byte GiveWeaponParams struct:
    //     struct+0x00..+0x0F (cells 2-3): 0
    //     struct+0x10 (cell 4 low32):     weaponHash (0 -> resolve via weaponspec)
    //     struct+0x14 (cell 4 high32):    joaat32(weaponspec_*)
    //     struct+0x18 (cell 5 low32):     ammoMode (2 = max ammo)
    //     struct+0x1C (cell 5 high32):    ammoCount (999)
    //     struct+0x20 (cell 6 low32):     equip (1)
    //     struct+0x24 (cell 6 high32):    reason (0)
    //     struct+0x28 (cell 7 low32):     flags (0)
    //     struct+0x2C (cell 7 high32):    0
    //   cell 8 (+0x40): u64 async arg (0)
    //   cell 9 (+0x48): i32 async flags (0)
    const uint32_t spec_hash = natives::joaat32(weapon_spec);
    const uint64_t cell4 = static_cast<uint64_t>(spec_hash) << 32u;
    const uint64_t cell5 = static_cast<uint64_t>(2u) | (static_cast<uint64_t>(999u) << 32u);
    const uint64_t cell6 = static_cast<uint64_t>(1u);

    vise::NativeCall nc{};
    nc.push_handle(ped);
    nc.push_u64(0u);
    nc.push_u64(0u);
    nc.push_u64(cell4);
    nc.push_u64(cell5);
    nc.push_u64(cell6);
    nc.push_u64(0u);
    nc.push_u64(0u);
    nc.push_i32(0);
    inv_.call_raw(natives::hash::GIVE_WEAPON_TO_PED, nc);
}

void Trainer::teleport_entity_safe(vise::NativeHandle ped, vise::Vec3 pos, float heading, bool save_undo) {
    if (!inv_.ready() || !ped.valid()) {
        return;
    }
    const auto target = get_move_target(ped);
    if (save_undo) {
        const auto cur = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, target, false);
        const float cur_h = inv_.call<float>(natives::hash::GET_ENTITY_HEADING, target);
        std::lock_guard<std::mutex> lk(state_mutex_);
        teleport_.undo_pos = cur;
        teleport_.undo_heading = cur_h;
        teleport_.has_undo = true;
    }

    inv_.call<void>(natives::hash::REQUEST_COLLISION_AT_COORD, pos);
    inv_.call<void>(natives::hash::SET_ENTITY_COORDS_HEADING_NO_OFF, target, pos, heading, false, false, 0.0f);
    if (prev_noclip_) {
        noclip_pos_ = pos;
        noclip_has_pos_ = true;
    }
}

void Trainer::begin_ground_sweep_teleport(vise::NativeHandle ped, float x, float y,
                                          const std::string& label, float fallback_z) {
    if (!inv_.ready() || !ped.valid()) {
        return;
    }

    const auto target = get_move_target(ped);

    // Save undo origin only when starting a fresh sweep so rapid clicks do not record mid-air probe Z.
    if (!pending_wp_.active) {
        const auto cur = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, target, false);
        const float cur_h = inv_.call<float>(natives::hash::GET_ENTITY_HEADING, target);
        std::lock_guard<std::mutex> lk(state_mutex_);
        teleport_.undo_pos = cur;
        teleport_.undo_heading = cur_h;
        teleport_.has_undo = true;
    }

    pending_wp_.active = true;
    pending_wp_.target_x = x;
    pending_wp_.target_y = y;
    pending_wp_.fallback_z = fallback_z;
    pending_wp_.sweep_index = 0;
    pending_wp_.settle_ticks = 0;
    pending_wp_.target_entity = target;
    pending_wp_.label = label.empty() ? "destination" : label;
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        pending_wp_.was_noclip = self_.noclip;
    }

    inv_.call<void>(natives::hash::FREEZE_ENTITY_POSITION, target, true);
    const vise::Vec3 initial{x, y, kWaypointSweepZ[0]};
    inv_.call<void>(natives::hash::SET_FOCUS_POS_AND_VEL, initial, vise::Vec3{0.0f, 0.0f, 0.0f});
    inv_.call<void>(natives::hash::REQUEST_COLLISION_AT_COORD, initial);
    inv_.call<void>(natives::hash::SET_ENTITY_COORDS_NO_OFFSET, target, initial, false, false, false, 0.0f);
    notify("Teleporting to " + pending_wp_.label + "...");
}

void Trainer::begin_waypoint_teleport(vise::NativeHandle ped) {
    if (!inv_.ready() || !ped.valid()) {
        return;
    }
    if (!inv_.call<bool>(natives::hash::IS_WAYPOINT_ACTIVE)) {
        notify("No waypoint set on map");
        return;
    }

    const auto wp = inv_.call<vise::Vec3>(natives::hash::GET_WAYPOINT_COORDS);
    begin_ground_sweep_teleport(ped, wp.x, wp.y, "waypoint", 200.0f);
}

void Trainer::advance_waypoint_teleport(vise::NativeHandle ped) {
    if (!pending_wp_.active) {
        return;
    }

    auto target = pending_wp_.target_entity;
    if (!target.valid() || !inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, target)) {
        target = get_move_target(ped);
        pending_wp_.target_entity = target;
    }

    const float probe_z = (pending_wp_.sweep_index < static_cast<int>(kWaypointSweepZ.size()))
                              ? kWaypointSweepZ[static_cast<size_t>(pending_wp_.sweep_index)]
                              : 50.0f;
    const vise::Vec3 probe_pos{pending_wp_.target_x, pending_wp_.target_y, probe_z};

    inv_.call<void>(natives::hash::REQUEST_COLLISION_AT_COORD, probe_pos);
    inv_.call<void>(natives::hash::SET_FOCUS_POS_AND_VEL, probe_pos, vise::Vec3{0.0f, 0.0f, 0.0f});

    float ground_z = 0.0f;
    natives::AlignedVec3 normal{};
    const bool found_ground = inv_.call<bool>(
        natives::hash::GET_GROUND_Z_AND_NORMAL, probe_pos, &ground_z, &normal);

    auto keep_noclip_frozen = [this]() {
        std::lock_guard<std::mutex> lk(state_mutex_);
        return self_.noclip;
    };

    if (found_ground && ground_z > -150.0f) {
        const vise::Vec3 land{pending_wp_.target_x, pending_wp_.target_y, ground_z + 1.2f};
        inv_.call<void>(natives::hash::SET_ENTITY_COORDS_NO_OFFSET, target, land, false, false, false, 0.0f);
        inv_.call<void>(natives::hash::CLEAR_FOCUS);
        if (!keep_noclip_frozen()) {
            inv_.call<void>(natives::hash::FREEZE_ENTITY_POSITION, target, false);
        } else {
            noclip_pos_ = land;
            noclip_has_pos_ = true;
        }
        const std::string done_label = pending_wp_.label;
        pending_wp_.active = false;
        notify("Teleported to " + done_label);
        return;
    }

    // Wait 2 ticks at each probe height so collision streaming has time to load.
    if (++pending_wp_.settle_ticks < 2) {
        return;
    }
    pending_wp_.settle_ticks = 0;
    ++pending_wp_.sweep_index;

    if (pending_wp_.sweep_index >= static_cast<int>(kWaypointSweepZ.size())) {
        const vise::Vec3 fallback{pending_wp_.target_x, pending_wp_.target_y, pending_wp_.fallback_z};
        inv_.call<void>(natives::hash::SET_ENTITY_COORDS_NO_OFFSET, target, fallback, false, false, false, 0.0f);
        inv_.call<void>(natives::hash::CLEAR_FOCUS);
        if (!keep_noclip_frozen()) {
            inv_.call<void>(natives::hash::FREEZE_ENTITY_POSITION, target, false);
        } else {
            noclip_pos_ = fallback;
            noclip_has_pos_ = true;
        }
        const std::string done_label = pending_wp_.label;
        const bool is_high_alt = pending_wp_.fallback_z >= 100.0f;
        pending_wp_.active = false;
        notify("Teleported to " + done_label + (is_high_alt ? " (high altitude)" : ""));
        return;
    }

    const vise::Vec3 next_pos{
        pending_wp_.target_x,
        pending_wp_.target_y,
        kWaypointSweepZ[static_cast<size_t>(pending_wp_.sweep_index)],
    };
    inv_.call<void>(natives::hash::SET_ENTITY_COORDS_NO_OFFSET, target, next_pos, false, false, false, 0.0f);
}

void Trainer::update_hud_snapshot(vise::NativeHandle ped) {
    int speedo_mode = 0;
    bool noclip_active = false;
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        speedo_mode = vehicle_.speedometer_mode;
        noclip_active = self_.noclip;
    }

    const auto pos = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, ped, false);
    const auto veh = get_player_vehicle(ped);
    const bool in_veh = veh.valid();
    float speed_kmh = 0.0f;
    if (in_veh) {
        speed_kmh = inv_.call<float>(natives::hash::GET_ENTITY_SPEED, veh) * 3.6f;
        if (!std::isfinite(speed_kmh) || speed_kmh < 0.0f) {
            speed_kmh = 0.0f;
        }
    }

    int clock_h = 12;
    int clock_m = 0;
    int wanted_lvl = 0;
    {
        std::lock_guard<std::mutex> hlk(hud_mutex_);
        clock_h = hud_.clock_hour;
        clock_m = hud_.clock_min;
        wanted_lvl = hud_.wanted_level;
    }

    // Clock & wanted level refresh at ~4 Hz to avoid unnecessary native traffic.
    hud_clock_timer_ += 1.0;
    if (hud_clock_timer_ >= 15.0) {
        hud_clock_timer_ = 0.0;
        clock_h = inv_.call<int32_t>(natives::hash::GET_CLOCK_HOURS);
        clock_m = inv_.call<int32_t>(natives::hash::GET_CLOCK_MINUTES);
        wanted_lvl = inv_.call<int32_t>(natives::hash::GET_PLAYER_WANTED_LEVEL, ped);
    }

    std::lock_guard<std::mutex> hlk(hud_mutex_);
    hud_.show_speedometer = (speedo_mode != 0);
    hud_.use_mph = (speedo_mode == 2);
    hud_.in_vehicle = in_veh;
    hud_.speed_kmh = speed_kmh;
    hud_.player_x = pos.x;
    hud_.player_y = pos.y;
    hud_.player_z = pos.z;
    hud_.clock_hour = clock_h;
    hud_.clock_min = clock_m;
    hud_.wanted_level = wanted_lvl;
    hud_.noclip_active = noclip_active;
    hud_.natives_ready = true;
}

HudState Trainer::hud_snapshot() const {
    std::lock_guard<std::mutex> lk(hud_mutex_);
    return hud_;
}

void Trainer::trigger_quick_waypoint() {
    enqueue([this]() {
        const auto ped = get_player_ped();
        if (ped.valid()) {
            begin_waypoint_teleport(ped);
        }
    });
}

void Trainer::shutdown_restore() {
    shutting_down_.store(true, std::memory_order_release);
    clear_crash_guard();

    auto& ext = runtime_ext(this);

    if (!inv_.ready()) {
        ext.clear_all();
        pending_spawn_ = {};
        pending_ped_swap_ = {};
        pending_companion_ = {};
        pending_wp_ = {};
        companions_.clear();
        {
            std::lock_guard<std::mutex> lk(state_mutex_);
            bodyguard_.active_count = 0;
        }
        noclip_target_ = {};
        noclip_has_pos_ = false;
        freecam_handle_ = -1;
        prev_freecam_ = false;
        freecam_has_state_ = false;
        freecam_frozen_ent_ = {};
        return;
    }

    if (pending_spawn_.phase != SpawnPhase::Idle && pending_spawn_.model_hash != 0u) {
        inv_.call<void>(natives::hash::SET_MODEL_AS_NO_LONGER_NEEDED, pending_spawn_.model_hash);
        pending_spawn_ = {};
    }
    if (pending_ped_swap_.active && pending_ped_swap_.model_hash != 0u) {
        inv_.call<void>(natives::hash::SET_MODEL_AS_NO_LONGER_NEEDED, pending_ped_swap_.model_hash);
        pending_ped_swap_ = {};
    }
    if (pending_companion_.phase != CompanionSpawnPhase::Idle && pending_companion_.model_hash != 0u) {
        inv_.call<void>(natives::hash::SET_MODEL_AS_NO_LONGER_NEEDED, pending_companion_.model_hash);
        pending_companion_ = {};
    }
    delete_all_companions(false);
    if (pending_wp_.active) {
        if (pending_wp_.target_entity.valid() &&
            inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, pending_wp_.target_entity)) {
            inv_.call<void>(natives::hash::FREEZE_ENTITY_POSITION, pending_wp_.target_entity, false);
        }
        inv_.call<void>(natives::hash::CLEAR_FOCUS);
        pending_wp_ = {};
    }

    const auto ped = get_player_ped();
    const auto veh = ped.valid() ? get_player_vehicle(ped) : vise::NativeHandle{};
    const auto target = veh.valid() ? veh : ped;

    // Always unconditionally unfreeze & restore collision on BOTH tracked noclip_entity
    // and current ped/vehicle (even if ped is temporarily invalid).
    stop_noclip_unconditionally(target, ped);
    prev_noclip_ = false;

    // Cleanly tear down scripted freecam and restore gameplay camera rendering.
    stop_freecam_unconditionally(ped);
    inv_.call<void>(natives::hash::SET_GAMEPLAY_CAM_SHAKE_AMPLITUDE, 1.0f);

    // Restore tracked entities even if player swapped ped or exited vehicle before shutdown.
    if (ext.invisible_ped.valid()) {
        restore_ped_visibility_state(inv_, ext.invisible_ped);
    }
    if (ext.no_gravity_ped.valid()) {
        restore_ped_gravity_state(inv_, ext.no_gravity_ped);
    }
    if (ext.no_gravity_veh.valid()) {
        restore_veh_gravity_state(inv_, ext.no_gravity_veh);
    }
    if (ext.god_mode_veh.valid() &&
        inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, ext.god_mode_veh)) {
        inv_.call<void>(natives::hash::SET_ENTITY_INVINCIBLE, ext.god_mode_veh, false);
    }
    if (ext.god_mode_ped.valid() &&
        inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, ext.god_mode_ped)) {
        inv_.call<void>(natives::hash::SET_ENTITY_INVINCIBLE, ext.god_mode_ped, false);
    }
    if (ext.proofs_ped.valid() &&
        inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, ext.proofs_ped)) {
        inv_.call<void>(natives::hash::SET_ENTITY_PROOFS, ext.proofs_ped, static_cast<uint32_t>(0u), false);
    }
    if (ext.no_ragdoll_ped.valid() &&
        inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, ext.no_ragdoll_ped)) {
        inv_.call<void>(natives::hash::SET_PED_CAN_RAGDOLL, ext.no_ragdoll_ped, true);
    }
    if (ext.inf_stamina_ped.valid() &&
        inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, ext.inf_stamina_ped)) {
        inv_.call<void>(natives::hash::SET_STAMINA_DEPLETION_MULT, ext.inf_stamina_ped, 1.0f);
    }
    if (ext.fast_run_ped.valid() &&
        inv_.call<bool>(natives::hash::DOES_ENTITY_EXIST, ext.fast_run_ped)) {
        inv_.call<void>(natives::hash::SET_PED_MOVE_RATE_OVERRIDE, ext.fast_run_ped, 1.0f);
    }

    if (ped.valid()) {
        // Restore visibility / alpha.
        restore_ped_visibility_state(inv_, ped);

        // Restore gravity.
        restore_ped_gravity_state(inv_, ped);

        // Restore invincibility, proofs, ragdoll, stamina, move rate, wanted, and weapon cheats.
        inv_.call<void>(natives::hash::SET_ENTITY_INVINCIBLE, ped, false);
        inv_.call<void>(natives::hash::SET_ENTITY_PROOFS, ped, static_cast<uint32_t>(0u), false);
        inv_.call<void>(natives::hash::SET_PED_CAN_RAGDOLL, ped, true);
        inv_.call<void>(natives::hash::SET_STAMINA_DEPLETION_MULT, ped, 1.0f);
        inv_.call<void>(natives::hash::SET_PED_MOVE_RATE_OVERRIDE, ped, 1.0f);
        inv_.call<void>(natives::hash::SET_POLICE_IGNORE_PLAYER, ped, false);
        inv_.call<void>(natives::hash::SET_WANTED_ACTION_IGNORED_FOR_PED, ped, false);
        inv_.call<void>(natives::hash::SET_PED_INFINITE_AMMO_ALL, ped, false);
        inv_.call<void>(natives::hash::SET_PED_INFINITE_AMMO_CLIP, ped, false);

        if (veh.valid()) {
            inv_.call<void>(natives::hash::FREEZE_ENTITY_POSITION, veh, false);
            restore_veh_gravity_state(inv_, veh);
            inv_.call<void>(natives::hash::SET_ENTITY_INVINCIBLE, veh, false);
        }
    }

    const int32_t pid = inv_.call<int32_t>(natives::hash::PLAYER_ID);
    inv_.call<void>(natives::hash::SET_EXPLOSIVE_AMMO_CHEAT, pid, false);
    inv_.call<void>(natives::hash::SET_MAX_WANTED_LEVEL, static_cast<int32_t>(5));

    // Restore world, visual FX, population & UI overrides cleanly.
    inv_.call<void>(natives::hash::SET_TIME_SCALE, 1.0f);
    inv_.call<void>(natives::hash::PAUSE_CLOCK, false, false);
    inv_.call<void>(natives::hash::SET_GAME_PAUSED, false);
    inv_.call<void>(natives::hash::SET_HUD_ENABLED, true);
    inv_.call<void>(natives::hash::SET_SHOW_MINIMAP_OVERRIDE, true);
    inv_.call<void>(natives::hash::DISABLE_FAR_ARTIFICIAL_LIGHTS, false);
    inv_.call<void>(natives::hash::SET_NIGHTVISION, false);
    inv_.call<void>(natives::hash::SET_THERMAL_VISION_ACTIVE, false);
    inv_.call<void>(natives::hash::ANIMPOSTFX_SUSPEND_UPDATES, false);
    inv_.call<void>(natives::hash::ANIMPOSTFX_STOP_ALL);
    inv_.call<void>(natives::hash::CLEAR_TIMECYCLE_MODIFIER);
    inv_.call<void>(natives::hash::SET_TIMECYCLE_MODIFIER_STRENGTH, 1.0f);
    inv_.call<void>(natives::hash::ENABLE_AMBIENT_ROAD_POPULATION);
    inv_.call<void>(natives::hash::SET_RANDOM_BOATS, true);
    inv_.call<void>(natives::hash::SET_RANDOM_TRAINS, true);
    inv_.call<void>(natives::hash::SET_CREATE_RANDOM_COPS, true);
    inv_.call<void>(natives::hash::OVERRIDE_OCEAN_BEAUFORT_SCALE, static_cast<int32_t>(-1), false);
    inv_.call<void>(natives::hash::SET_GLOBAL_WATER_HEIGHT_OFFSET, 0.0f);
    inv_.call<void>(natives::hash::SET_CALMED_WAVE_HEIGHT_SCALER, 1.0f);
    inv_.call<void>(natives::hash::RESET_WATER_GRID_CENTRE);

    prev_invisible_ = false;
    prev_low_gravity_ = false;
    prev_god_mode_ = false;
    prev_no_ragdoll_ = false;
    prev_inf_stamina_ = false;
    prev_never_wanted_ = false;
    prev_veh_god_ = false;
    prev_veh_no_grav_ = false;
    last_proofs_mask_ = 0u;
    last_fast_run_mult_ = 1.0f;
    ext.clear_all();
}

// ---------------------------------------------------------------------------
// Settings & Locations Persistence (%LOCALAPPDATA%\VISE\)
// ---------------------------------------------------------------------------

std::filesystem::path Trainer::config_dir() {
    wchar_t* local_app_data = nullptr;
    size_t len = 0;
    std::filesystem::path base;
    if (_wdupenv_s(&local_app_data, &len, L"LOCALAPPDATA") == 0 && local_app_data != nullptr) {
        base = std::filesystem::path(local_app_data) / L"VISE";
        std::free(local_app_data);
    } else {
        base = std::filesystem::temp_directory_path() / L"VISE";
    }
    return base;
}

std::filesystem::path Trainer::settings_path() {
    return config_dir() / L"vise-menu.json";
}

std::filesystem::path Trainer::locations_path() {
    return config_dir() / L"locations.json";
}

std::filesystem::path Trainer::crash_guard_path() {
    return config_dir() / L"config.applying";
}

void Trainer::clear_crash_guard() {
    if (!crash_guard_active_) {
        return;
    }
    crash_guard_active_ = false;
    std::error_code ec;
    std::filesystem::remove(crash_guard_path(), ec);
}

MenuSettings Trainer::load_settings() {
    const auto dir = config_dir();
    const auto guard = crash_guard_path();
    const auto path = settings_path();

    std::error_code ec;
    if (std::filesystem::exists(guard, ec)) {
        // Prior launch did not survive 60s after applying config; fall back to defaults.
        std::filesystem::remove(guard, ec);
        log(VISE_LOG_WARN, "vise-menu: detected config.applying crash-guard marker, using default settings");
        const MenuSettings defaults{};
        set_menu_settings(defaults);
        return defaults;
    }

    MenuSettings loaded{};
    if (!std::filesystem::exists(path, ec)) {
        set_menu_settings(loaded);
        return loaded;
    }

    // Arm crash-guard marker before applying persisted settings; cleared after 60s uptime or clean unload.
    std::filesystem::create_directories(dir, ec);
    {
        std::ofstream gf(guard, std::ios::trunc);
        if (gf) {
            gf << "applying\n";
            crash_guard_active_ = true;
            uptime_seconds_ = 0.0;
        }
    }

    std::string text;
    if (read_bounded_text_file(path, text)) {
        double val = 0.0;
        if (json_find_number(text, "theme", val))     loaded.theme = static_cast<int>(val);
        if (json_find_number(text, "pos_x", val))     loaded.pos_x = static_cast<float>(val);
        if (json_find_number(text, "pos_y", val))     loaded.pos_y = static_cast<float>(val);
        if (json_find_number(text, "width", val))     loaded.width = static_cast<float>(val);
        if (json_find_number(text, "toggle_vk", val)) loaded.toggle_vk = static_cast<int>(val);
    }

    loaded = sanitize_settings(loaded);
    set_menu_settings(loaded);
    return loaded;
}

bool Trainer::save_settings(const MenuSettings& settings) {
    const MenuSettings clean = sanitize_settings(settings);
    set_menu_settings(clean);

    std::error_code ec;
    const auto dir = config_dir();
    std::filesystem::create_directories(dir, ec);

    std::ofstream ofs(settings_path(), std::ios::trunc);
    if (!ofs) {
        return false;
    }

    char buf[256];
    std::snprintf(buf, sizeof(buf),
                  "{\n"
                  "  \"theme\": %d,\n"
                  "  \"pos_x\": %.4f,\n"
                  "  \"pos_y\": %.4f,\n"
                  "  \"width\": %.4f,\n"
                  "  \"toggle_vk\": %d\n"
                  "}\n",
                  clean.theme, clean.pos_x, clean.pos_y, clean.width, clean.toggle_vk);
    ofs << buf;
    return ofs.good();
}

void Trainer::set_menu_settings(const MenuSettings& settings) {
    const MenuSettings clean = sanitize_settings(settings);
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        settings_ = clean;
    }
    std::function<void(const MenuSettings&)> sink;
    {
        std::lock_guard<std::mutex> lk(sink_mutex_);
        sink = settings_sink_;
    }
    if (sink) {
        sink(clean);
    }
}

MenuSettings Trainer::menu_settings() const {
    std::lock_guard<std::mutex> lk(state_mutex_);
    return settings_;
}

bool Trainer::load_saved_locations() {
    std::error_code ec;
    const auto path = locations_path();
    if (!std::filesystem::exists(path, ec)) {
        return false;
    }

    std::string text;
    if (!read_bounded_text_file(path, text)) {
        return false;
    }

    std::vector<SavedLocation> parsed;
    size_t pos = 0;
    while ((pos = text.find('{', pos)) != std::string::npos) {
        const size_t end = text.find('}', pos);
        if (end == std::string::npos) {
            break;
        }
        const std::string obj = text.substr(pos, end - pos + 1);
        pos = end + 1;

        SavedLocation loc{};
        double x = 0.0, y = 0.0, z = 0.0, h = 0.0;
        if (json_find_string(obj, "name", loc.name) &&
            json_find_number(obj, "x", x) &&
            json_find_number(obj, "y", y) &&
            json_find_number(obj, "z", z)) {
            loc.x = static_cast<float>(x);
            loc.y = static_cast<float>(y);
            loc.z = static_cast<float>(z);
            if (json_find_number(obj, "heading", h)) {
                loc.heading = static_cast<float>(h);
            }
            parsed.push_back(std::move(loc));
        }
    }

    std::lock_guard<std::mutex> lk(state_mutex_);
    saved_locations_ = std::move(parsed);
    return true;
}

bool Trainer::save_saved_locations() const {
    std::vector<SavedLocation> copy;
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        copy = saved_locations_;
    }

    std::error_code ec;
    std::filesystem::create_directories(config_dir(), ec);

    std::ofstream ofs(locations_path(), std::ios::trunc);
    if (!ofs) {
        return false;
    }

    ofs << "[\n";
    for (size_t i = 0; i < copy.size(); ++i) {
        const auto& loc = copy[i];
        char numbuf[160];
        std::snprintf(numbuf, sizeof(numbuf),
                      "%.3f, \"y\": %.3f, \"z\": %.3f, \"heading\": %.2f",
                      loc.x, loc.y, loc.z, loc.heading);
        ofs << "  {\"name\": \"" << json_escape(loc.name) << "\", \"x\": " << numbuf << "}";
        if (i + 1 < copy.size()) {
            ofs << ",";
        }
        ofs << "\n";
    }
    ofs << "]\n";
    return ofs.good();
}

// ---------------------------------------------------------------------------
// Hierarchical Menu Page Builders
// ---------------------------------------------------------------------------

MenuPage Trainer::build_page(const std::string& menu_id) {
    if (menu_id == "main")            return build_main_page();
    if (menu_id == "self")            return build_self_page();
    if (menu_id == "self_models")     return build_self_models_page();
    if (menu_id == "self_bodyguards") return build_self_bodyguards_page();
    if (menu_id == "wanted")          return build_wanted_page();
    if (menu_id == "vehicle")         return build_vehicle_page();
    if (menu_id == "veh_spawner")     return build_vehicle_spawner_page();
    if (menu_id == "veh_spawn_opts")  return build_vehicle_spawn_opts_page();
    if (menu_id.rfind("veh_cat_", 0) == 0) return build_vehicle_category_page(menu_id);
    if (menu_id == "weapon")          return build_weapon_page();
    if (menu_id == "weap_give")       return build_weapon_give_page();
    if (menu_id.rfind("weap_cat_", 0) == 0) return build_weapon_category_page(menu_id);
    if (menu_id == "teleport")        return build_teleport_page();
    if (menu_id == "tp_presets")      return build_teleport_presets_page();
    if (menu_id == "tp_saved")        return build_saved_positions_page();
    if (menu_id == "camera")          return build_camera_page();
    if (menu_id == "world")           return build_world_page();
    if (menu_id == "world_weather")   return build_weather_page();
    if (menu_id == "world_water")     return build_water_page();
    if (menu_id == "world_fx")        return build_world_fx_page();
    if (menu_id == "world_pop")       return build_world_pop_page();
    if (menu_id == "world_time")      return build_time_page();
    if (menu_id == "misc")            return build_misc_page();
    if (menu_id == "settings")        return build_settings_page();
    return build_main_page();
}

MenuPage Trainer::build_main_page() {
    MenuPage p{};
    p.id = "main";
    p.subtitle = "MAIN MENU";
    p.rows.push_back(make_submenu("Self Menu",       "Invincibility, model swap, bodyguards, movement, noclip, and cash.", "self"));
    p.rows.push_back(make_submenu("Wanted Level",    "Adjust or freeze wanted stars and police awareness.",      "wanted"));
    p.rows.push_back(make_submenu("Vehicle Menu",    "Spawn verified vehicles, repair, boost, and tune.",        "vehicle"));
    p.rows.push_back(make_submenu("Weapon Menu",     "Grant verified weapons, infinite ammo, and special rounds.","weapon"));
    p.rows.push_back(make_submenu("Teleport Menu",    "Waypoint warp (F6), verified presets, hops, and saved spots.", "teleport"));
    p.rows.push_back(make_submenu("Camera & Freecam", "6-DoF cinematic freecam, live FOV, blur, and camera warp.",  "camera"));
    p.rows.push_back(make_submenu("World & Time",     "Weather, water, visual FX, population, and clock controls.", "world"));
    p.rows.push_back(make_submenu("Misc & Radio",    "Radio skip, HUD/minimap visibility, and pause controls.",  "misc"));
    p.rows.push_back(make_submenu("Settings",        "Menu theme, layout position, toggle key, and persistence.","settings"));
    return p;
}

MenuPage Trainer::build_self_page() {
    SelfState st{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        st = self_;
    }

    MenuPage p{};
    p.id = "self";
    p.subtitle = "SELF MENU";

    p.rows.push_back(make_submenu("Ped Model Swap", "Swap player model to verified protagonists, wildlife, or civilians.", "self_models"));
    p.rows.push_back(make_submenu("Bodyguards & Companions", "Spawn up to 8 verified ped companions that follow and protect you.", "self_bodyguards"));

    p.rows.push_back(make_toggle("God Mode", "Makes your character completely invincible.", st.god_mode,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); self_.god_mode = v; }
            notify(v ? "God Mode ON" : "God Mode OFF");
        }));

    p.rows.push_back(make_toggle("Infinite Health", "Automatically restores health to maximum every tick.", st.infinite_health,
        [this](bool v) {
            std::lock_guard<std::mutex> lk(state_mutex_);
            self_.infinite_health = v;
        }));

    p.rows.push_back(make_toggle("Bulletproof", "Immunity to bullet damage via SET_ENTITY_PROOFS.", st.bulletproof,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); self_.bulletproof = v; }));

    p.rows.push_back(make_toggle("Fireproof", "Immunity to fire damage via SET_ENTITY_PROOFS.", st.fireproof,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); self_.fireproof = v; }));

    p.rows.push_back(make_toggle("Explosionproof", "Immunity to explosions via SET_ENTITY_PROOFS.", st.explosionproof,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); self_.explosionproof = v; }));

    p.rows.push_back(make_toggle("Meleeproof", "Immunity to melee attacks via SET_ENTITY_PROOFS.", st.meleeproof,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); self_.meleeproof = v; }));

    p.rows.push_back(make_toggle("No Ragdoll", "Prevents your character from stumbling or ragdolling.", st.no_ragdoll,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); self_.no_ragdoll = v; }));

    p.rows.push_back(make_toggle("Invisible", "Hides ped visibility and alpha; restores cleanly when disabled.", st.invisible,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); self_.invisible = v; }
            notify(v ? "Invisibility ON" : "Invisibility OFF");
        }));

    p.rows.push_back(make_toggle("Low / Zero Gravity", "Disables ped gravity; hold Space on foot to float upward.", st.low_gravity,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); self_.low_gravity = v; }
            notify(v ? "Low Gravity ON" : "Gravity restored");
        }));

    p.rows.push_back(make_toggle("Super Jump", "Press Space on foot for a high upward jump impulse.", st.super_jump,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); self_.super_jump = v; }));

    p.rows.push_back(make_float_slider("Fast Run Speed", "Overrides ped movement rate (1.0x to 3.0x).",
        st.fast_run_mult, 1.0f, 3.0f, 0.25f, "%.2fx",
        [this](float v) { std::lock_guard<std::mutex> lk(state_mutex_); self_.fast_run_mult = v; }));

    p.rows.push_back(make_toggle("Infinite Stamina", "Keeps sprint and swim stamina permanently full.", st.infinite_stamina,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); self_.infinite_stamina = v; }));

    p.rows.push_back(make_toggle("Noclip", "Fly freely with WASD, Space/Ctrl, Shift turbo, Alt slow.", st.noclip,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); self_.noclip = v; }
            notify(v ? "Noclip ON (WASD / Space / Ctrl)" : "Noclip OFF");
        }));

    p.rows.push_back(make_float_slider("Noclip Speed", "Base flight speed in meters per second.",
        st.noclip_speed, 5.0f, 150.0f, 5.0f, "%.0f m/s",
        [this](float v) { std::lock_guard<std::mutex> lk(state_mutex_); self_.noclip_speed = v; }));

    p.rows.push_back(make_section("RECOVERY & CASH"));

    p.rows.push_back(make_action("Heal & Full Armor", "Restores max health and all 6 body armor zones.",
        [this]() {
            enqueue([this]() {
                const auto ped = get_player_ped();
                if (!ped.valid()) return;
                int32_t max_hp = inv_.call<int32_t>(natives::hash::GET_PED_MAX_HEALTH, ped);
                if (max_hp < 200) max_hp = 200;
                inv_.call<void>(natives::hash::SET_ENTITY_HEALTH, ped, max_hp, vise::NativeHandle{}, false, false);
                for (int32_t zone = 0; zone < 6; ++zone) {
                    float max_a = inv_.call<float>(natives::hash::GET_PED_MAX_ARMOUR_BODY_PART, ped, zone);
                    if (max_a <= 0.0f) max_a = 100.0f;
                    inv_.call<void>(natives::hash::SET_PED_ARMOUR_ZONE_HEALTH, ped, max_a, zone);
                }
                notify("Health & Armor refilled");
            });
        }));

    p.rows.push_back(make_action("Clean Ped / Clear Blood", "Removes visible blood and damage decals.",
        [this]() {
            enqueue([this]() {
                const auto ped = get_player_ped();
                if (!ped.valid()) return;
                inv_.call<void>(natives::hash::CLEAR_PED_BLOOD_DAMAGE, ped);
                notify("Ped cleaned");
            });
        }));

    auto add_cash_row = [&](const char* label, uint32_t delta) {
        p.rows.push_back(make_action(label, "Adds cash directly to the active player ped.",
            [this, delta, label]() {
                enqueue([this, delta, label]() {
                    const auto ped = get_player_ped();
                    if (!ped.valid()) return;
                    const uint32_t cur = inv_.call<uint32_t>(natives::hash::GET_PED_MONEY, ped);
                    const uint64_t next = std::min<uint64_t>(static_cast<uint64_t>(cur) + delta, 2000000000ULL);
                    inv_.call<void>(natives::hash::SET_PED_MONEY, ped, static_cast<int32_t>(next));
                    notify(std::string("Cash: ") + label);
                });
            }));
    };
    add_cash_row("Add Cash +$1,000",     1000u);
    add_cash_row("Add Cash +$10,000",    10000u);
    add_cash_row("Add Cash +$100,000",   100000u);
    add_cash_row("Add Cash +$1,000,000", 1000000u);

    p.rows.push_back(make_action("Unstick / Rescue Self", "Unfreezes ped/vehicle, restores collision and clears tasks.",
        [this]() {
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                self_.noclip = false;
                self_.low_gravity = false;
                vehicle_.no_gravity = false;
            }
            enqueue([this]() {
                auto& ext = runtime_ext(this);
                const auto ped = get_player_ped();
                const auto veh = ped.valid() ? get_player_vehicle(ped) : vise::NativeHandle{};
                const auto target = veh.valid() ? veh : ped;
                stop_noclip_unconditionally(target, ped);
                prev_noclip_ = false;
                if (ext.no_gravity_ped.valid()) {
                    restore_ped_gravity_state(inv_, ext.no_gravity_ped);
                    ext.no_gravity_ped = {};
                }
                if (ext.no_gravity_veh.valid()) {
                    restore_veh_gravity_state(inv_, ext.no_gravity_veh);
                    ext.no_gravity_veh = {};
                }
                prev_low_gravity_ = false;
                prev_veh_no_grav_ = false;
                if (ped.valid()) {
                    restore_ped_gravity_state(inv_, ped);
                    if (veh.valid()) {
                        restore_veh_gravity_state(inv_, veh);
                    }
                    inv_.call<void>(natives::hash::CLEAR_PED_TASKS_IMMEDIATELY, ped, false, false);
                }
                notify("Player unstuck & restored");
            });
        }));

    return p;
}

MenuPage Trainer::build_self_models_page() {
    MenuPage p{};
    p.id = "self_models";
    p.subtitle = "PED MODEL SWAP";

    auto add_group = [&](const char* header, const char* group_key) {
        p.rows.push_back(make_section(header));
        for (const auto& entry : kPedModelCatalog) {
            if (std::string_view(entry.group) != group_key) {
                continue;
            }
            std::string model = entry.model;
            std::string display = entry.display;
            p.rows.push_back(make_action(
                display,
                "Swap player ped to verified model '" + model + "' via SET_PLAYER_MODEL.",
                [this, model, display]() {
                    enqueue([this, model, display]() {
                        begin_ped_model_swap(model, display);
                    });
                },
                model));
        }
    };

    add_group("PROTAGONISTS", "protagonist");
    add_group("WILDLIFE", "wildlife");
    add_group("CIVILIANS", "civilian");

    return p;
}

MenuPage Trainer::build_self_bodyguards_page() {
    BodyguardState bst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        bst = bodyguard_;
    }

    MenuPage p{};
    p.id = "self_bodyguards";
    p.subtitle = "BODYGUARDS (" + std::to_string(bst.active_count) + "/8)";

    p.rows.push_back(make_section("SQUAD CONTROLS"));

    p.rows.push_back(make_toggle(
        "Invincible Companions",
        "Keeps all tracked companions invincible via SET_ENTITY_INVINCIBLE.",
        bst.invincible,
        [this](bool v) {
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                bodyguard_.invincible = v;
            }
            enqueue([this, v]() {
                prune_companions();
                for (const auto& c : companions_) {
                    inv_.call<void>(natives::hash::SET_ENTITY_INVINCIBLE, c.ped, v);
                }
                notify(v ? "Companions Invincible ON" : "Companions Invincible OFF");
            });
        }));

    p.rows.push_back(make_action(
        "Teleport Companions to Me",
        "Warps all tracked companions cleanly around your position and resumes following.",
        [this]() {
            enqueue([this]() {
                const auto ped = get_player_ped();
                if (ped.valid()) {
                    teleport_companions_to_player(ped);
                }
            });
        },
        std::to_string(bst.active_count) + "/8"));

    p.rows.push_back(make_action(
        "Regroup / Follow Me",
        "Re-adds companions to your ped group and re-issues TASK_FOLLOW_TO_OFFSET_OF_ENTITY.",
        [this]() {
            enqueue([this]() {
                const auto ped = get_player_ped();
                if (ped.valid()) {
                    regroup_companions(ped);
                }
            });
        }));

    p.rows.push_back(make_action(
        "Arm Human Companions (Duke 556)",
        "Equips non-wildlife companions with the verified Duke 556 carbine.",
        [this]() {
            enqueue([this]() {
                prune_companions();
                int armed = 0;
                for (const auto& c : companions_) {
                    if (!c.is_wildlife) {
                        give_weapon_spec(c.ped, "weaponspec_autorifle_carbine_default");
                        ++armed;
                    }
                }
                if (armed > 0) {
                    notify("Armed " + std::to_string(armed) + " human companion(s)");
                } else {
                    notify("No human companions to arm");
                }
            });
        }));

    p.rows.push_back(make_action(
        "Delete All Companions",
        "Removes every tracked companion from your group and deletes them cleanly.",
        [this]() {
            enqueue([this]() {
                delete_all_companions(true);
            });
        }));

    auto add_spawn_group = [&](const char* header, const char* group_key, bool wildlife) {
        p.rows.push_back(make_section(header));
        for (const auto& entry : kPedModelCatalog) {
            if (std::string_view(entry.group) != group_key) {
                continue;
            }
            std::string model = entry.model;
            std::string display = entry.display;
            p.rows.push_back(make_action(
                "Spawn " + display,
                "Spawns verified 1.0.2.1 ped '" + model + "' 3m ahead via _CREATE_PED_OUTFIT and assigns follow task.",
                [this, model, display, wildlife]() {
                    enqueue([this, model, display, wildlife]() {
                        begin_companion_spawn(model, display, wildlife);
                    });
                },
                model));
        }
    };

    add_spawn_group("SPAWN PROTAGONISTS", "protagonist", false);
    add_spawn_group("SPAWN CIVILIANS", "civilian", false);
    add_spawn_group("SPAWN WILDLIFE", "wildlife", true);

    return p;
}

MenuPage Trainer::build_wanted_page() {
    WantedState wst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        wst = wanted_;
    }

    MenuPage p{};
    p.id = "wanted";
    p.subtitle = "WANTED LEVEL";

    p.rows.push_back(make_toggle("Never Wanted", "Locks max wanted level to 0 and clears stars every tick.", wst.never_wanted,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); wanted_.never_wanted = v; }
            if (v) {
                enqueue([this]() {
                    const auto ped = get_player_ped();
                    inv_.call<void>(natives::hash::SET_MAX_WANTED_LEVEL, static_cast<int32_t>(0));
                    if (ped.valid()) inv_.call<void>(natives::hash::CLEAR_PLAYER_WANTED_LEVEL, ped);
                });
            }
            notify(v ? "Never Wanted ON" : "Never Wanted OFF");
        }));

    p.rows.push_back(make_toggle("Police Ignore Me", "Makes law enforcement ignore the player.", wst.police_ignore,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); wanted_.police_ignore = v; }
            enqueue([this, v]() {
                const auto ped = get_player_ped();
                if (ped.valid()) inv_.call<void>(natives::hash::SET_POLICE_IGNORE_PLAYER, ped, v);
            });
        }));

    p.rows.push_back(make_toggle("Crimes Add No Stars", "Prevents witnessed crimes from triggering wanted level.", wst.crimes_no_stars,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); wanted_.crimes_no_stars = v; }
            enqueue([this, v]() {
                const auto ped = get_player_ped();
                if (ped.valid()) inv_.call<void>(natives::hash::SET_WANTED_ACTION_IGNORED_FOR_PED, ped, v);
            });
        }));

    p.rows.push_back(make_int_slider("Set Wanted Level", "Immediately sets player wanted stars (0 to 5).",
        wst.wanted_level, 0, 5, 1,
        [this](int lvl) {
            int max_lvl = 5;
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                wanted_.wanted_level = lvl;
                if (lvl > 0) {
                    wanted_.never_wanted = false;
                    if (wanted_.max_wanted_level < lvl) wanted_.max_wanted_level = lvl;
                }
                max_lvl = wanted_.max_wanted_level;
            }
            enqueue([this, lvl, max_lvl]() {
                const auto ped = get_player_ped();
                if (!ped.valid()) return;
                if (lvl > 0) {
                    inv_.call<void>(natives::hash::SET_MAX_WANTED_LEVEL, static_cast<int32_t>(std::max(lvl, max_lvl)));
                }
                inv_.call<void>(natives::hash::SET_WANTED_LEVEL_FOR_PED, ped, static_cast<int32_t>(lvl));
            });
        }));

    p.rows.push_back(make_int_slider("Max Wanted Level", "Caps the maximum wanted level attainable (0 to 5).",
        wst.max_wanted_level, 0, 5, 1,
        [this](int lvl) {
            { std::lock_guard<std::mutex> lk(state_mutex_); wanted_.max_wanted_level = lvl; }
            enqueue([this, lvl]() {
                inv_.call<void>(natives::hash::SET_MAX_WANTED_LEVEL, static_cast<int32_t>(lvl));
            });
        }));

    p.rows.push_back(make_action("Clear Wanted Level Now", "Immediately clears all active wanted stars.",
        [this]() {
            { std::lock_guard<std::mutex> lk(state_mutex_); wanted_.wanted_level = 0; }
            enqueue([this]() {
                const auto ped = get_player_ped();
                if (ped.valid()) {
                    inv_.call<void>(natives::hash::CLEAR_PLAYER_WANTED_LEVEL, ped);
                    notify("Wanted level cleared");
                }
            });
        }));

    return p;
}

MenuPage Trainer::build_vehicle_page() {
    VehicleState vst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        vst = vehicle_;
    }

    MenuPage p{};
    p.id = "vehicle";
    p.subtitle = "VEHICLE MENU";

    p.rows.push_back(make_submenu("Vehicle Spawner", "Spawn any of 110 verified GTA VI 1.0.2.1 vehicles across 14 classes.", "veh_spawner"));
    p.rows.push_back(make_submenu("Spawn Options",   "Configure spawn-inside, cleanup, and spawn godmode.", "veh_spawn_opts"));

    p.rows.push_back(make_toggle("Vehicle God Mode", "Makes your current vehicle invincible and auto-repaired.", vst.god_mode,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.god_mode = v; }));

    p.rows.push_back(make_toggle("Bulletproof Tyres", "Prevents your current vehicle's tyres from bursting.", vst.bulletproof_tyres,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.bulletproof_tyres = v; }
            enqueue([this, v]() {
                const auto veh = get_player_vehicle(get_player_ped());
                if (veh.valid()) inv_.call<void>(natives::hash::SET_VEHICLE_TYRES_CAN_BURST, veh, !v);
            });
        }));

    p.rows.push_back(make_toggle("Auto-Clean", "Continuously keeps your current vehicle spotless.", vst.auto_clean,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.auto_clean = v; }));

    p.rows.push_back(make_toggle("Auto-Flip Upright", "Automatically rights your vehicle when overturned.", vst.auto_flip,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.auto_flip = v; }));

    p.rows.push_back(make_toggle("Vehicle No Gravity", "Disables gravity on your current vehicle.", vst.no_gravity,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.no_gravity = v; }));

    p.rows.push_back(make_action("Repair & Wash Now", "Fully repairs chassis, engine, and washes dirt.",
        [this]() {
            enqueue([this]() {
                const auto veh = get_player_vehicle(get_player_ped());
                if (!veh.valid()) { notify("Not in a vehicle"); return; }
                inv_.call<void>(natives::hash::SET_VEHICLE_FIXED, veh);
                inv_.call<void>(natives::hash::SET_VEHICLE_DIRT_LEVEL, veh, 0.0f);
                inv_.call<void>(natives::hash::SET_VEHICLE_ENGINE_HEALTH, veh, 1000.0f);
                notify("Vehicle repaired & washed");
            });
        }));

    p.rows.push_back(make_action("Speed Boost Now", "Instantly launches current vehicle to Boost Speed.",
        [this]() {
            enqueue([this]() {
                const auto veh = get_player_vehicle(get_player_ped());
                if (!veh.valid()) { notify("Not in a vehicle"); return; }
                float spd = 70.0f;
                { std::lock_guard<std::mutex> lk(state_mutex_); spd = vehicle_.boost_speed; }
                inv_.call<void>(natives::hash::SET_VEHICLE_FORWARD_SPEED, veh, spd, false);
                notify("Speed boost!");
            });
        }));

    p.rows.push_back(make_float_slider("Boost Speed", "Target speed for Speed Boost and Horn Boost (30-150 m/s).",
        vst.boost_speed, 30.0f, 150.0f, 10.0f, "%.0f m/s",
        [this](float v) { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.boost_speed = v; }));

    p.rows.push_back(make_toggle("Horn Boost (Hold E)", "Hold E while driving for smooth forward acceleration.", vst.horn_boost,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.horn_boost = v; }));

    p.rows.push_back(make_action("Fill Nitrous Now", "Refills current vehicle nitrous to 100% via _SET_NITROUS_LEVEL.",
        [this]() {
            enqueue([this]() {
                const auto veh = get_player_vehicle(get_player_ped());
                if (!veh.valid()) { notify("Not in a vehicle"); return; }
                inv_.call<void>(natives::hash::SET_NITROUS_LEVEL, veh, 1.0f);
                notify("Nitrous refilled (100%)");
            });
        }));

    p.rows.push_back(make_toggle("Infinite Nitrous", "Continuously keeps vehicle nitrous level at 100%.", vst.infinite_nitrous,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.infinite_nitrous = v; }));

    p.rows.push_back(make_float_slider("Top Speed Multiplier", "Modifies current vehicle top speed (1.0x to 5.0x).",
        vst.top_speed_mult, 1.0f, 5.0f, 0.25f, "%.2fx",
        [this](float v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.top_speed_mult = v; }
            enqueue([this, v]() {
                const auto veh = get_player_vehicle(get_player_ped());
                if (veh.valid()) inv_.call<void>(natives::hash::MODIFY_VEHICLE_TOP_SPEED, veh, v);
            });
        }));

    p.rows.push_back(make_action("Flip Upright Now", "Sets current vehicle upright on the ground.",
        [this]() {
            enqueue([this]() {
                const auto veh = get_player_vehicle(get_player_ped());
                if (!veh.valid()) { notify("Not in a vehicle"); return; }
                inv_.call<bool>(natives::hash::SET_VEHICLE_ON_GROUND_PROPERLY, veh, true, static_cast<int32_t>(0), false);
                notify("Vehicle flipped upright");
            });
        }));

    p.rows.push_back(make_toggle("Engine On / Off", "Starts or kills the current vehicle's engine.", vst.engine_on,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.engine_on = v; }
            enqueue([this, v]() {
                const auto veh = get_player_vehicle(get_player_ped());
                if (veh.valid()) {
                    inv_.call<void>(natives::hash::SET_VEHICLE_ENGINE_ON, veh, v, true, false);
                    notify(v ? "Engine ON" : "Engine OFF");
                }
            });
        }));

    p.rows.push_back(make_toggle("Lock Doors", "Locks or unlocks doors on your current vehicle.", vst.doors_locked,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.doors_locked = v; }
            enqueue([this, v]() {
                const auto veh = get_player_vehicle(get_player_ped());
                if (veh.valid()) {
                    inv_.call<void>(natives::hash::SET_VEHICLE_DOORS_LOCKED, veh, static_cast<int32_t>(v ? 2 : 1));
                    notify(v ? "Doors locked" : "Doors unlocked");
                }
            });
        }));

    p.rows.push_back(make_choice("Speedometer HUD", "Shows compact digital speedometer when inside a vehicle.",
        {"Off", "KM/H", "MPH"}, vst.speedometer_mode,
        [this](int idx) { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.speedometer_mode = idx; }));

    p.rows.push_back(make_action("Delete Current Vehicle", "Removes your current vehicle from the world.",
        [this]() {
            enqueue([this]() {
                auto& ext = runtime_ext(this);
                const auto ped = get_player_ped();
                const auto veh = get_player_vehicle(ped);
                if (!veh.valid()) { notify("Not in a vehicle"); return; }
                if (handles_equal(ext.noclip_entity, veh) || handles_equal(noclip_target_, veh)) {
                    restore_entity_noclip_state(inv_, veh);
                    noclip_target_ = {};
                    noclip_has_pos_ = false;
                }
                ext.clear_vehicle_refs(veh);
                if (ped.valid()) {
                    inv_.call<void>(natives::hash::CLEAR_PED_TASKS_IMMEDIATELY, ped, false, false);
                }
                inv_.call<void>(natives::hash::SET_ENTITY_AS_MISSION_ENTITY, veh, true, true);
                inv_.call<void>(natives::hash::DELETE_ENTITY_DEFERRED, veh);
                if (handles_equal(veh, last_spawned_veh_)) last_spawned_veh_ = {};
                if (handles_equal(veh, last_veh_handle_)) last_veh_handle_ = {};
                notify("Vehicle deleted");
            });
        }));

    return p;
}

MenuPage Trainer::build_vehicle_spawner_page() {
    MenuPage p{};
    p.id = "veh_spawner";
    p.subtitle = "VEHICLE SPAWNER (110)";
    p.rows.push_back(make_submenu("Super (4)",              "4 verified supercars.",                          "veh_cat_super"));
    p.rows.push_back(make_submenu("Sports (10)",            "10 verified sports cars.",                       "veh_cat_sports"));
    p.rows.push_back(make_submenu("Sports Classics (5)",    "5 verified classic sports cars.",                "veh_cat_sports_classics"));
    p.rows.push_back(make_submenu("Muscle (7)",             "7 verified muscle cars.",                        "veh_cat_muscle"));
    p.rows.push_back(make_submenu("SUVs (5)",               "5 verified SUVs.",                               "veh_cat_suvs"));
    p.rows.push_back(make_submenu("Off-Road (15)",          "15 verified off-road trucks, pickups, and 4x4s.","veh_cat_offroad"));
    p.rows.push_back(make_submenu("Coupes & Sedans (4)",    "4 verified coupes and sedans.",                  "veh_cat_coupes_sedans"));
    p.rows.push_back(make_submenu("Motorcycles (5)",        "5 verified bikes and scooters.",                 "veh_cat_motorcycles"));
    p.rows.push_back(make_submenu("Boats (7)",              "7 verified boats, airboats, and kayaks.",        "veh_cat_boats"));
    p.rows.push_back(make_submenu("Helicopters (4)",        "4 verified helicopters.",                        "veh_cat_helicopters"));
    p.rows.push_back(make_submenu("Planes (9)",             "9 verified aircraft and jets.",                  "veh_cat_planes"));
    p.rows.push_back(make_submenu("Emergency (4)",          "4 verified emergency and law vehicles.",         "veh_cat_emergency"));
    p.rows.push_back(make_submenu("Military (4)",           "4 verified military armor and jets.",            "veh_cat_military"));
    p.rows.push_back(make_submenu("Utility & Vans (27)",    "27 verified buses, heavy rigs, trailers, trains.","veh_cat_utility"));
    return p;
}

MenuPage Trainer::build_vehicle_category_page(const std::string& category_id) {
    MenuPage p{};
    p.id = category_id;
    if      (category_id == "veh_cat_super")           p.subtitle = "SUPER";
    else if (category_id == "veh_cat_sports")          p.subtitle = "SPORTS";
    else if (category_id == "veh_cat_sports_classics") p.subtitle = "SPORTS CLASSICS";
    else if (category_id == "veh_cat_muscle")          p.subtitle = "MUSCLE";
    else if (category_id == "veh_cat_suvs")            p.subtitle = "SUVS";
    else if (category_id == "veh_cat_offroad")         p.subtitle = "OFF-ROAD";
    else if (category_id == "veh_cat_coupes_sedans")   p.subtitle = "COUPES & SEDANS";
    else if (category_id == "veh_cat_motorcycles")     p.subtitle = "MOTORCYCLES";
    else if (category_id == "veh_cat_boats")           p.subtitle = "BOATS";
    else if (category_id == "veh_cat_helicopters")     p.subtitle = "HELICOPTERS";
    else if (category_id == "veh_cat_planes")          p.subtitle = "PLANES";
    else if (category_id == "veh_cat_emergency")       p.subtitle = "EMERGENCY";
    else if (category_id == "veh_cat_military")        p.subtitle = "MILITARY";
    else                                               p.subtitle = "UTILITY & VANS";

    for (const auto& entry : kVehicleCatalog) {
        if (category_id == entry.category) {
            std::string model = entry.model;
            std::string display = entry.display;
            p.rows.push_back(make_action(
                display,
                "Spawn verified GTA VI model '" + model + "'.",
                [this, model, display]() {
                    enqueue([this, model, display]() {
                        begin_vehicle_spawn(model, display);
                    });
                },
                model));
        }
    }
    return p;
}

MenuPage Trainer::build_vehicle_spawn_opts_page() {
    VehicleState vst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        vst = vehicle_;
    }

    MenuPage p{};
    p.id = "veh_spawn_opts";
    p.subtitle = "SPAWN OPTIONS";

    p.rows.push_back(make_toggle("Spawn Inside", "Automatically warp into the driver seat of spawned vehicles.",
        vst.spawn_inside, [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.spawn_inside = v; }));

    p.rows.push_back(make_toggle("Delete Previous Spawn", "Removes the previously spawned vehicle when spawning a new one.",
        vst.delete_previous_spawn, [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.delete_previous_spawn = v; }));

    p.rows.push_back(make_toggle("Spawn Godmode", "Makes newly spawned vehicles invincible with bulletproof tyres.",
        vst.spawn_godmode, [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); vehicle_.spawn_godmode = v; }));

    return p;
}

MenuPage Trainer::build_weapon_page() {
    WeaponState wst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        wst = weapon_;
    }

    MenuPage p{};
    p.id = "weapon";
    p.subtitle = "WEAPON MENU";

    p.rows.push_back(make_submenu("Give Weapons", "Grant individual or all 68 verified GTA VI weapons across 9 classes.", "weap_give"));

    p.rows.push_back(make_toggle("Infinite Ammo", "Never run out of reserve ammunition.", wst.infinite_ammo,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); weapon_.infinite_ammo = v; }
            enqueue([this, v]() {
                const auto ped = get_player_ped();
                if (ped.valid()) inv_.call<void>(natives::hash::SET_PED_INFINITE_AMMO_ALL, ped, v);
            });
        }));

    p.rows.push_back(make_toggle("No Reload / Infinite Clip", "Fire continuously without reloading.", wst.no_reload,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); weapon_.no_reload = v; }
            enqueue([this, v]() {
                const auto ped = get_player_ped();
                if (ped.valid()) inv_.call<void>(natives::hash::SET_PED_INFINITE_AMMO_CLIP, ped, v);
            });
        }));

    p.rows.push_back(make_toggle("Explosive Ammo", "Enables built-in explosive ammo cheat flag.", wst.explosive_ammo,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); weapon_.explosive_ammo = v; }
            enqueue([this, v]() {
                const int32_t pid = inv_.call<int32_t>(natives::hash::PLAYER_ID);
                inv_.call<void>(natives::hash::SET_EXPLOSIVE_AMMO_CHEAT, pid, v);
            });
        }));

    p.rows.push_back(make_toggle("Teleport Gun", "Teleports you to where your weapon shots land.", wst.teleport_gun,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); weapon_.teleport_gun = v; }));

    p.rows.push_back(make_toggle("Explosion Gun", "Detonates an explosion at your weapon impact point.", wst.explosion_gun,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); weapon_.explosion_gun = v; }));

    p.rows.push_back(make_toggle("Airstrike Gun", "Drops a 5-blast cluster around your weapon impact point.", wst.airstrike_gun,
        [this](bool v) { std::lock_guard<std::mutex> lk(state_mutex_); weapon_.airstrike_gun = v; }));

    p.rows.push_back(make_int_slider("Explosion Type", "Verified eExplosionTag ID (0-67) for Explosion Gun and Airstrike Gun.",
        wst.explosion_type, 0, 67, 1,
        [this](int v) {
            std::lock_guard<std::mutex> lk(state_mutex_);
            weapon_.explosion_type = std::clamp(v, 0, 67);
        }));

    p.rows.push_back(make_action("Refill Current Ammo", "Refills ammunition in your equipped weapon.",
        [this]() {
            enqueue([this]() {
                const auto ped = get_player_ped();
                if (ped.valid()) {
                    inv_.call<bool>(natives::hash::REFILL_CURRENT_WEAPON_AMMO, ped);
                    notify("Current weapon ammo refilled");
                }
            });
        }));

    p.rows.push_back(make_action("Remove All Weapons", "Clears all weapons from your inventory.",
        [this]() {
            enqueue([this]() {
                const auto ped = get_player_ped();
                if (ped.valid()) {
                    inv_.call<void>(natives::hash::REMOVE_PED_ALL_WEAPONS, ped, false, false);
                    notify("All weapons removed");
                }
            });
        }));

    return p;
}

MenuPage Trainer::build_weapon_give_page() {
    MenuPage p{};
    p.id = "weap_give";
    p.subtitle = "GIVE WEAPONS (68)";

    p.rows.push_back(make_action("Give All 68 Verified Weapons", "Grants the complete verified 1.0.2.1 weaponspec_* arsenal with max ammo.",
        [this]() {
            enqueue([this]() {
                const auto ped = get_player_ped();
                if (!ped.valid()) return;
                for (const auto& w : kWeaponCatalog) {
                    give_weapon_spec(ped, w.spec);
                }
                notify("Granted all 68 verified weapons");
            });
        }));

    p.rows.push_back(make_section("CATEGORIES"));
    p.rows.push_back(make_submenu("Pistols (7)",                   "7 verified pistols.",                        "weap_cat_pistols"));
    p.rows.push_back(make_submenu("Revolvers (4)",                 "4 verified revolvers.",                      "weap_cat_revolvers"));
    p.rows.push_back(make_submenu("SMGs (7)",                      "7 verified submachine guns.",                "weap_cat_smgs"));
    p.rows.push_back(make_submenu("Shotguns (8)",                  "8 verified shotguns.",                       "weap_cat_shotguns"));
    p.rows.push_back(make_submenu("Assault & Tactical Rifles (9)", "6 assault rifles + 3 tactical rifles.",      "weap_cat_rifles"));
    p.rows.push_back(make_submenu("Snipers (2)",                   "2 verified sniper rifles.",                  "weap_cat_snipers"));
    p.rows.push_back(make_submenu("Heavy & Launchers (6)",         "Combat MG, launchers, flare & stun guns.",   "weap_cat_heavy"));
    p.rows.push_back(make_submenu("Thrown & Melee (16)",           "4 explosives + 12 melee weapons.",           "weap_cat_thrown_melee"));
    p.rows.push_back(make_submenu("Tools & Sports (9)",            "6 equipment tools + 3 sports items.",        "weap_cat_tools_sports"));

    return p;
}

MenuPage Trainer::build_weapon_category_page(const std::string& category_id) {
    MenuPage p{};
    p.id = category_id;
    if      (category_id == "weap_cat_pistols")      p.subtitle = "PISTOLS";
    else if (category_id == "weap_cat_revolvers")    p.subtitle = "REVOLVERS";
    else if (category_id == "weap_cat_smgs")         p.subtitle = "SMGS";
    else if (category_id == "weap_cat_shotguns")     p.subtitle = "SHOTGUNS";
    else if (category_id == "weap_cat_rifles")       p.subtitle = "ASSAULT & TACTICAL";
    else if (category_id == "weap_cat_snipers")      p.subtitle = "SNIPERS";
    else if (category_id == "weap_cat_heavy")        p.subtitle = "HEAVY & LAUNCHERS";
    else if (category_id == "weap_cat_thrown_melee") p.subtitle = "THROWN & MELEE";
    else                                             p.subtitle = "TOOLS & SPORTS";

    const std::string cat_title = p.subtitle;
    p.rows.push_back(make_action("Give All in Category", "Grants every verified weapon in this category.",
        [this, category_id, cat_title]() {
            enqueue([this, category_id, cat_title]() {
                const auto ped = get_player_ped();
                if (!ped.valid()) return;
                int count = 0;
                for (const auto& w : kWeaponCatalog) {
                    if (category_id == w.category) {
                        give_weapon_spec(ped, w.spec);
                        ++count;
                    }
                }
                notify("Granted " + std::to_string(count) + " weapons (" + cat_title + ")");
            });
        }));

    p.rows.push_back(make_section("INDIVIDUAL WEAPONS"));

    for (const auto& entry : kWeaponCatalog) {
        if (category_id != entry.category) {
            continue;
        }
        const char* spec = entry.spec;
        std::string display = entry.display;
        p.rows.push_back(make_action(display, std::string("Grant ") + spec,
            [this, spec, display]() {
                enqueue([this, spec, display]() {
                    const auto ped = get_player_ped();
                    if (!ped.valid()) return;
                    give_weapon_spec(ped, spec);
                    notify("Given " + display);
                });
            }));
    }

    return p;
}

MenuPage Trainer::build_teleport_page() {
    TeleportState tst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        tst = teleport_;
    }

    MenuPage p{};
    p.id = "teleport";
    p.subtitle = "TELEPORT MENU";

    p.rows.push_back(make_action("Teleport to Waypoint", "Safe ground-Z sweep to your active map waypoint (Hotkey: F6).",
        [this]() { trigger_quick_waypoint(); }, "F6"));

    p.rows.push_back(make_submenu("Quick Teleport Presets",
        "Verified 1.0.2.1 Leonida coordinates, sky overlooks, and safe ground-Z explore sweeps.", "tp_presets"));

    p.rows.push_back(make_action("Undo Last Teleport", "Returns to your position before the most recent teleport.",
        [this]() {
            enqueue([this]() {
                bool has = false;
                vise::Vec3 prev{};
                float prev_h = 0.0f;
                {
                    std::lock_guard<std::mutex> lk(state_mutex_);
                    has = teleport_.has_undo;
                    prev = teleport_.undo_pos;
                    prev_h = teleport_.undo_heading;
                }
                if (!has) { notify("No previous teleport to undo"); return; }
                const auto ped = get_player_ped();
                if (!ped.valid()) return;
                teleport_entity_safe(ped, prev, prev_h, true);
                notify("Returned to previous position");
            });
        }));

    auto do_tp_forward = [this]() {
        enqueue([this]() {
            const auto ped = get_player_ped();
            if (!ped.valid()) return;
            int dist = 15;
            { std::lock_guard<std::mutex> lk(state_mutex_); dist = teleport_.forward_distance; }
            const auto target = get_move_target(ped);
            const auto pos = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, target, false);
            const auto fwd = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_FORWARD_VECTOR, target);
            const float hdg = inv_.call<float>(natives::hash::GET_ENTITY_HEADING, target);
            teleport_entity_safe(ped, {pos.x + fwd.x * static_cast<float>(dist),
                                       pos.y + fwd.y * static_cast<float>(dist),
                                       pos.z + 0.5f}, hdg, true);
            notify("Teleported forward " + std::to_string(dist) + "m");
        });
    };

    p.rows.push_back(make_int_slider("Teleport Forward (m)", "Left/Right adjusts distance (5-100m); Enter teleports.",
        tst.forward_distance, 5, 100, 5,
        [this](int v) { std::lock_guard<std::mutex> lk(state_mutex_); teleport_.forward_distance = v; },
        do_tp_forward));

    p.rows.push_back(make_action("Go Forward Now", "Executes forward teleport using the distance above.", do_tp_forward));

    auto do_tp_up = [this]() {
        enqueue([this]() {
            const auto ped = get_player_ped();
            if (!ped.valid()) return;
            int dist = 50;
            { std::lock_guard<std::mutex> lk(state_mutex_); dist = teleport_.up_distance; }
            const auto target = get_move_target(ped);
            const auto pos = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, target, false);
            const float hdg = inv_.call<float>(natives::hash::GET_ENTITY_HEADING, target);
            teleport_entity_safe(ped, {pos.x, pos.y, pos.z + static_cast<float>(dist)}, hdg, true);
            notify("Teleported up " + std::to_string(dist) + "m");
        });
    };

    p.rows.push_back(make_int_slider("Teleport Up (m)", "Left/Right adjusts height (10-500m); Enter teleports.",
        tst.up_distance, 10, 500, 10,
        [this](int v) { std::lock_guard<std::mutex> lk(state_mutex_); teleport_.up_distance = v; },
        do_tp_up));

    p.rows.push_back(make_action("Go Up Now", "Executes upward teleport using the height above.", do_tp_up));

    p.rows.push_back(make_action("Teleport to Space (4000m)", "Launches you straight to Z = 4000m above current X/Y.",
        [this]() {
            enqueue([this]() {
                const auto ped = get_player_ped();
                if (!ped.valid()) return;
                const auto target = get_move_target(ped);
                const auto pos = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, target, false);
                const float hdg = inv_.call<float>(natives::hash::GET_ENTITY_HEADING, target);
                teleport_entity_safe(ped, {pos.x, pos.y, 4000.0f}, hdg, true);
                notify("Welcome to 4000m!");
            });
        }));

    p.rows.push_back(make_submenu("Saved Positions", "Save and teleport to custom locations (locations.json).", "tp_saved"));

    return p;
}

MenuPage Trainer::build_teleport_presets_page() {
    MenuPage p{};
    p.id = "tp_presets";
    p.subtitle = "QUICK TELEPORT PRESETS";

    auto add_preset_section = [&](const char* header, const char* section_key) {
        p.rows.push_back(make_section(header));
        for (const auto& preset : kTeleportPresets) {
            if (std::string_view(preset.section) != section_key) {
                continue;
            }
            p.rows.push_back(make_action(
                preset.name,
                preset.description,
                [this, preset]() {
                    enqueue([this, preset]() {
                        const auto ped = get_player_ped();
                        if (!ped.valid()) return;
                        if (preset.use_ground_sweep) {
                            begin_ground_sweep_teleport(ped, preset.x, preset.y, preset.name, preset.z);
                        } else {
                            teleport_entity_safe(ped, {preset.x, preset.y, preset.z}, preset.heading, true);
                            notify(std::string("Warped to ") + preset.name);
                        }
                    });
                },
                preset.tag));
        }
    };

    add_preset_section("VERIFIED LEONIDA LANDMARKS", "verified");
    add_preset_section("VERIFIED SKY OVERLOOKS", "sky");
    add_preset_section("EXPLORE & SAFE GROUND SWEEPS", "explore");

    p.rows.push_back(make_section("LOCAL SKY & CARDINAL EXPLORE"));

    p.rows.push_back(make_action(
        "Snap Current X/Y to Solid Ground",
        "Runs the safe multi-height GET_GROUND_Z_AND_NORMAL sweep at your current X/Y.",
        [this]() {
            enqueue([this]() {
                const auto ped = get_player_ped();
                if (!ped.valid()) return;
                const auto target = get_move_target(ped);
                const auto pos = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, target, false);
                begin_ground_sweep_teleport(ped, pos.x, pos.y, "solid ground", std::max(pos.z, 25.0f));
            });
        },
        "GROUND"));

    p.rows.push_back(make_action(
        "Sky Dive Above Current Spot (500m)",
        "Warps straight to Z = 500m above your current X/Y for skydiving or aerial scouting.",
        [this]() {
            enqueue([this]() {
                const auto ped = get_player_ped();
                if (!ped.valid()) return;
                const auto target = get_move_target(ped);
                const auto pos = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, target, false);
                const float hdg = inv_.call<float>(natives::hash::GET_ENTITY_HEADING, target);
                teleport_entity_safe(ped, {pos.x, pos.y, 500.0f}, hdg, true);
                notify("Warped to 500m sky dive");
            });
        },
        "SKY"));

    p.rows.push_back(make_action(
        "Stratosphere Above Current Spot (1500m)",
        "Warps straight to Z = 1500m above your current X/Y for high-altitude flight.",
        [this]() {
            enqueue([this]() {
                const auto ped = get_player_ped();
                if (!ped.valid()) return;
                const auto target = get_move_target(ped);
                const auto pos = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, target, false);
                const float hdg = inv_.call<float>(natives::hash::GET_ENTITY_HEADING, target);
                teleport_entity_safe(ped, {pos.x, pos.y, 1500.0f}, hdg, true);
                notify("Warped to 1500m stratosphere");
            });
        },
        "SKY"));

    auto add_cardinal_hop = [&](const char* label, const char* dir_tag, float dx, float dy) {
        p.rows.push_back(make_action(
            label,
            "Explores 1000m from your current X/Y using safe multi-height ground-Z sweep (200m sky fallback).",
            [this, label, dx, dy]() {
                enqueue([this, label, dx, dy]() {
                    const auto ped = get_player_ped();
                    if (!ped.valid()) return;
                    const auto target = get_move_target(ped);
                    const auto pos = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, target, false);
                    begin_ground_sweep_teleport(ped, pos.x + dx, pos.y + dy, label, 200.0f);
                });
            },
            dir_tag));
    };

    add_cardinal_hop("Explore North (+1000m Y)", "N +1km",     0.0f,  1000.0f);
    add_cardinal_hop("Explore South (-1000m Y)", "S +1km",     0.0f, -1000.0f);
    add_cardinal_hop("Explore East (+1000m X)",  "E +1km",  1000.0f,     0.0f);
    add_cardinal_hop("Explore West (-1000m X)",  "W +1km", -1000.0f,     0.0f);

    return p;
}

MenuPage Trainer::build_saved_positions_page() {
    std::vector<SavedLocation> locs;
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        locs = saved_locations_;
    }

    MenuPage p{};
    p.id = "tp_saved";
    p.subtitle = "SAVED POSITIONS";

    p.rows.push_back(make_action("Save Current Position", "Stores your current coordinates into locations.json.",
        [this]() {
            enqueue([this]() {
                const auto ped = get_player_ped();
                if (!ped.valid()) return;
                const auto target = get_move_target(ped);
                const auto pos = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, target, false);
                const float hdg = inv_.call<float>(natives::hash::GET_ENTITY_HEADING, target);

                SavedLocation loc{};
                size_t idx = 0;
                {
                    std::lock_guard<std::mutex> lk(state_mutex_);
                    idx = saved_locations_.size() + 1;
                    char namebuf[96];
                    std::snprintf(namebuf, sizeof(namebuf), "Spot #%zu (%.0f, %.0f)", idx, pos.x, pos.y);
                    loc.name = namebuf;
                    loc.x = pos.x;
                    loc.y = pos.y;
                    loc.z = pos.z;
                    loc.heading = hdg;
                    saved_locations_.push_back(loc);
                }
                save_saved_locations();
                notify("Saved " + loc.name);
            });
        }));

    if (!locs.empty()) {
        p.rows.push_back(make_section("LOCATIONS"));
        for (const auto& loc : locs) {
            p.rows.push_back(make_action(loc.name, "Teleport to this saved position.",
                [this, loc]() {
                    enqueue([this, loc]() {
                        const auto ped = get_player_ped();
                        if (!ped.valid()) return;
                        teleport_entity_safe(ped, {loc.x, loc.y, loc.z}, loc.heading, true);
                        notify("Warped to " + loc.name);
                    });
                }));
        }

        p.rows.push_back(make_action("Delete Last Saved", "Removes the most recently saved position.",
            [this]() {
                std::string removed;
                {
                    std::lock_guard<std::mutex> lk(state_mutex_);
                    if (!saved_locations_.empty()) {
                        removed = saved_locations_.back().name;
                        saved_locations_.pop_back();
                    }
                }
                if (!removed.empty()) {
                    save_saved_locations();
                    notify("Deleted " + removed);
                }
            }));
    }

    return p;
}

MenuPage Trainer::build_camera_page() {
    CameraState cst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        cst = camera_;
    }

    MenuPage p{};
    p.id = "camera";
    p.subtitle = "CAMERA & FREECAM";

    p.rows.push_back(make_toggle(
        "Freecam",
        "6-DoF scripted camera: WASD move, Space/Ctrl up/down, IJKL look, Q/E roll, R level, Shift/Alt speed.",
        cst.freecam,
        [this](bool v) {
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                camera_.freecam = v;
            }
            if (!v) {
                enqueue([this]() {
                    stop_freecam_unconditionally(get_player_ped());
                });
            }
            notify(v ? "Freecam ON (WASD / IJKL / QE / Space / Ctrl)" : "Freecam OFF");
        }));

    p.rows.push_back(make_float_slider(
        "Freecam Speed",
        "Flight speed in meters per second (5-150 m/s; Shift = 2.5x, Alt = 0.35x).",
        cst.speed, 5.0f, 150.0f, 5.0f, "%.0f m/s",
        [this](float v) {
            std::lock_guard<std::mutex> lk(state_mutex_);
            camera_.speed = std::clamp(v, 5.0f, 150.0f);
        }));

    p.rows.push_back(make_float_slider(
        "Freecam FOV",
        "Field of view in degrees (20-120 deg; live-updates active freecam via SET_CAM_FOV).",
        cst.fov, 20.0f, 120.0f, 2.0f, "%.0f deg",
        [this](float v) {
            const float clamped = std::clamp(v, 20.0f, 120.0f);
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                camera_.fov = clamped;
            }
            enqueue([this, clamped]() {
                if (freecam_handle_ >= 0 && inv_.call<bool>(natives::hash::DOES_CAM_EXIST, freecam_handle_)) {
                    inv_.call<void>(natives::hash::SET_CAM_FOV, freecam_handle_, clamped);
                    last_freecam_fov_ = clamped;
                }
            });
        }));

    p.rows.push_back(make_float_slider(
        "Look Sensitivity",
        "Yaw/pitch rotation speed for IJKL and Q/E roll (30-180 deg/s).",
        cst.look_speed, 30.0f, 180.0f, 15.0f, "%.0f deg/s",
        [this](float v) {
            std::lock_guard<std::mutex> lk(state_mutex_);
            camera_.look_speed = std::clamp(v, 30.0f, 180.0f);
        }));

    p.rows.push_back(make_float_slider(
        "Freecam Motion Blur",
        "Adjusts active freecam motion blur strength (0.0-1.0 via SET_CAM_MOTION_BLUR_STRENGTH).",
        cst.motion_blur, 0.0f, 1.0f, 0.1f, "%.1f",
        [this](float v) {
            const float clamped = std::clamp(v, 0.0f, 1.0f);
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                camera_.motion_blur = clamped;
            }
            enqueue([this, clamped]() {
                if (freecam_handle_ >= 0 && inv_.call<bool>(natives::hash::DOES_CAM_EXIST, freecam_handle_)) {
                    inv_.call<void>(natives::hash::SET_CAM_MOTION_BLUR_STRENGTH, freecam_handle_, clamped);
                    last_freecam_blur_ = clamped;
                }
            });
        }));

    p.rows.push_back(make_toggle(
        "Freeze Player in Freecam",
        "Keeps your character stationary while flying freecam with WASD.",
        cst.freeze_player,
        [this](bool v) {
            std::lock_guard<std::mutex> lk(state_mutex_);
            camera_.freeze_player = v;
        }));

    p.rows.push_back(make_section("CAMERA ACTIONS"));

    p.rows.push_back(make_action(
        "Sync FOV from Gameplay Cam",
        "Reads the current gameplay camera FOV via GET_GAMEPLAY_CAM_FOV and applies it to Freecam.",
        [this]() {
            enqueue([this]() {
                const float gp_fov = inv_.call<float>(natives::hash::GET_GAMEPLAY_CAM_FOV);
                if (std::isfinite(gp_fov) && gp_fov >= 20.0f && gp_fov <= 120.0f) {
                    {
                        std::lock_guard<std::mutex> lk(state_mutex_);
                        camera_.fov = gp_fov;
                    }
                    if (freecam_handle_ >= 0 && inv_.call<bool>(natives::hash::DOES_CAM_EXIST, freecam_handle_)) {
                        inv_.call<void>(natives::hash::SET_CAM_FOV, freecam_handle_, gp_fov);
                        last_freecam_fov_ = gp_fov;
                    }
                    char buf[64];
                    std::snprintf(buf, sizeof(buf), "Synced FOV: %.1f deg", gp_fov);
                    notify(buf);
                } else {
                    notify("Gameplay FOV unavailable");
                }
            });
        }));

    p.rows.push_back(make_action(
        "Level Horizon (Reset Roll)",
        "Resets freecam roll angle back to 0 degrees.",
        [this]() {
            enqueue([this]() {
                freecam_rot_.y = 0.0f;
                if (freecam_handle_ >= 0 && inv_.call<bool>(natives::hash::DOES_CAM_EXIST, freecam_handle_)) {
                    inv_.call<void>(natives::hash::SET_CAM_ROT,
                                    freecam_handle_, freecam_rot_, static_cast<int32_t>(2), false);
                }
                notify("Camera roll reset to 0 deg");
            });
        }));

    p.rows.push_back(make_action(
        "Teleport Player to Camera",
        "Moves your ped or current vehicle directly to the active freecam (or gameplay camera) position.",
        [this]() {
            enqueue([this]() {
                const auto ped = get_player_ped();
                if (!ped.valid()) return;
                vise::Vec3 pos{};
                float yaw = 0.0f;
                if (freecam_handle_ >= 0 && freecam_has_state_) {
                    pos = freecam_pos_;
                    yaw = freecam_rot_.z;
                } else {
                    pos = inv_.call<vise::Vec3>(natives::hash::GET_GAMEPLAY_CAM_COORD);
                    yaw = inv_.call<vise::Vec3>(natives::hash::GET_GAMEPLAY_CAM_ROT, static_cast<int32_t>(2)).z;
                }
                teleport_entity_safe(ped, pos, yaw, true);
                notify("Teleported player to camera");
            });
        }));

    p.rows.push_back(make_float_slider(
        "Gameplay Shake Amplitude",
        "Scales gameplay camera shake intensity (0.0x = no shake, 1.0x = normal, 2.0x = strong).",
        cst.shake_amplitude, 0.0f, 2.0f, 0.1f, "%.1fx",
        [this](float v) {
            const float clamped = std::clamp(v, 0.0f, 2.0f);
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                camera_.shake_amplitude = clamped;
            }
            enqueue([this, clamped]() {
                inv_.call<void>(natives::hash::SET_GAMEPLAY_CAM_SHAKE_AMPLITUDE, clamped);
            });
        }));

    p.rows.push_back(make_action(
        "Reset Gameplay Camera",
        "Instantly disables freecam, destroys scripted camera, clears focus, and restores normal view.",
        [this]() {
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                camera_.freecam = false;
                camera_.fov = 60.0f;
                camera_.motion_blur = 0.0f;
                camera_.shake_amplitude = 1.0f;
            }
            enqueue([this]() {
                stop_freecam_unconditionally(get_player_ped());
                inv_.call<void>(natives::hash::SET_GAMEPLAY_CAM_SHAKE_AMPLITUDE, 1.0f);
                notify("Gameplay camera restored");
            });
        }));

    return p;
}

MenuPage Trainer::build_world_page() {
    WorldState wst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        wst = world_;
    }

    MenuPage p{};
    p.id = "world";
    p.subtitle = "WORLD & TIME";

    p.rows.push_back(make_submenu("Weather",                "Change weather presets, rain, wind, lightning, and freeze.",      "world_weather"));
    p.rows.push_back(make_submenu("Ocean Waves & Water",    "Beaufort wave scale (-1..12), water height offset, wave calm.",   "world_water"));
    p.rows.push_back(make_submenu("Visual FX & Timecycles", "Night/thermal vision, timecycle strength, presets, screen FX.",   "world_fx"));
    p.rows.push_back(make_submenu("Population & Traffic",   "Traffic/ped density multipliers, ambient toggles, area cleanup.", "world_pop"));
    p.rows.push_back(make_submenu("Time",                   "Jump to time presets, step hours, or freeze the clock.",          "world_time"));

    p.rows.push_back(make_float_slider("Time Scale / Slow-Mo", "Adjusts simulation speed from 0.1x to 2.0x.",
        wst.time_scale, 0.1f, 2.0f, 0.1f, "%.1fx",
        [this](float v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); world_.time_scale = v; }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::SET_TIME_SCALE, v);
            });
        }));

    p.rows.push_back(make_toggle("Blackout / Disable Far Lights", "Disables distant artificial world lights.", wst.blackout,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); world_.blackout = v; }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::DISABLE_FAR_ARTIFICIAL_LIGHTS, v);
            });
        }));

    auto make_clear_area = [&](const char* label, float radius) {
        p.rows.push_back(make_action(label, "Clears peds, vehicles, and debris around your position.",
            [this, radius, label]() {
                enqueue([this, radius, label]() {
                    const auto ped = get_player_ped();
                    if (!ped.valid()) return;
                    const auto pos = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, ped, false);
                    inv_.call<void>(natives::hash::CLEAR_AREA, pos, radius, static_cast<uint32_t>(0xFFFFFFFFu));
                    inv_.call<void>(natives::hash::CLEAR_AREA_OF_PEDS, pos, radius, false, false, false);
                    notify(std::string("Done: ") + label);
                });
            }));
    };
    make_clear_area("Clear Area (50m)",  50.0f);
    make_clear_area("Clear Area (150m)", 150.0f);

    p.rows.push_back(make_action("Gravity Well / Black Hole Pulse", "Creates a gravity well 12m ahead of your character.",
        [this]() {
            enqueue([this]() {
                const auto ped = get_player_ped();
                if (!ped.valid()) return;
                const auto pos = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, ped, false);
                const auto fwd = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_FORWARD_VECTOR, ped);
                const vise::Vec3 well{pos.x + fwd.x * 12.0f, pos.y + fwd.y * 12.0f, pos.z + 1.5f};
                inv_.call<int32_t>(natives::hash::CREATE_GRAVITY_WELL,
                                   static_cast<int32_t>(0), ped,
                                   well.x, well.y, well.z,
                                   30.0f, 65.0f, 5.0f, true);
                notify("Gravity well triggered!");
            });
        }));

    return p;
}

MenuPage Trainer::build_weather_page() {
    WorldState wst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        wst = world_;
    }

    MenuPage p{};
    p.id = "world_weather";
    p.subtitle = "WEATHER";

    for (const auto& w : kWeatherPresets) {
        const char* name = w.name;
        std::string display = w.display;
        p.rows.push_back(make_action(display, "Sets weather to " + display + ".",
            [this, name, display]() {
                enqueue([this, name, display]() {
                    const uint32_t h = natives::joaat32(name);
                    inv_.call<void>(natives::hash::SET_WEATHER_TYPE, h, true, true, true, 0.0f, false, false);
                    notify("Weather: " + display);
                });
            }));
    }

    p.rows.push_back(make_section("WEATHER CONTROLS"));

    p.rows.push_back(make_toggle("Freeze Weather", "Locks the active weather state.", wst.freeze_weather,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); world_.freeze_weather = v; }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::SET_WEATHER_TYPE_FROZEN, v);
            });
        }));

    p.rows.push_back(make_action("Force Lightning Flash", "Triggers an immediate lightning flash in the sky.",
        [this]() {
            enqueue([this]() {
                inv_.call<void>(natives::hash::FORCE_LIGHTNING_FLASH);
                notify("Lightning flash!");
            });
        }));

    p.rows.push_back(make_float_slider("Rain Intensity", "Overrides precipitation intensity (0.0 to 1.0).",
        wst.rain_intensity, 0.0f, 1.0f, 0.1f, "%.1f",
        [this](float v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); world_.rain_intensity = v; }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::SET_RAIN, v);
            });
        }));

    p.rows.push_back(make_float_slider("Wind Speed", "Overrides global wind speed (0.0 to 50.0).",
        wst.wind_speed, 0.0f, 50.0f, 5.0f, "%.0f",
        [this](float v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); world_.wind_speed = v; }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::SET_WIND_SPEED, v);
            });
        }));

    p.rows.push_back(make_action("Clear Weather Override", "Resets weather overrides, rain, wind, and unfreezes.",
        [this]() {
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                world_.freeze_weather = false;
                world_.rain_intensity = 0.0f;
                world_.wind_speed = 0.0f;
            }
            enqueue([this]() {
                inv_.call<void>(natives::hash::SET_WEATHER_TYPE_FROZEN, false);
                inv_.call<void>(natives::hash::CLEAR_OVERRIDE_WEATHER);
                inv_.call<void>(natives::hash::CLEAR_WEATHER_TYPE_PERSIST);
                inv_.call<void>(natives::hash::SET_RAIN, -1.0f);
                inv_.call<void>(natives::hash::SET_WIND_SPEED, -1.0f);
                notify("Weather overrides cleared");
            });
        }));

    return p;
}

MenuPage Trainer::build_water_page() {
    WorldState wst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        wst = world_;
    }

    MenuPage p{};
    p.id = "world_water";
    p.subtitle = "OCEAN & WATER";

    auto apply_beaufort = [this](int scale) {
        const int clamped = std::clamp(scale, -1, 12);
        {
            std::lock_guard<std::mutex> lk(state_mutex_);
            world_.beaufort_scale = clamped;
        }
        enqueue([this, clamped]() {
            inv_.call<void>(natives::hash::OVERRIDE_OCEAN_BEAUFORT_SCALE,
                            static_cast<int32_t>(clamped), clamped >= 0);
        });
    };

    p.rows.push_back(make_int_slider(
        "Beaufort Wave Scale",
        "Ocean wave spectrum via WATER::_OVERRIDE_OCEAN_BEAUFORT_SCALE (-1 Auto, 0 Glass Calm .. 12 Hurricane).",
        wst.beaufort_scale, -1, 12, 1,
        apply_beaufort,
        {},
        beaufort_label(wst.beaufort_scale)));

    p.rows.push_back(make_section("OCEAN PRESETS"));

    p.rows.push_back(make_action("Glass Calm Ocean (0)", "Sets Beaufort wave scale to 0 (flat mirror water).",
        [this, apply_beaufort]() {
            apply_beaufort(0);
            notify("Ocean: Glass Calm (Beaufort 0)");
        }));

    p.rows.push_back(make_action("Rough Seas (6)", "Sets Beaufort wave scale to 6 (strong breeze swells).",
        [this, apply_beaufort]() {
            apply_beaufort(6);
            notify("Ocean: Rough Seas (Beaufort 6)");
        }));

    p.rows.push_back(make_action("Hurricane Waves (12)", "Sets Beaufort wave scale to 12 (maximum storm waves).",
        [this, apply_beaufort]() {
            apply_beaufort(12);
            notify("Ocean: Hurricane Waves (Beaufort 12)");
        }));

    p.rows.push_back(make_action("Auto Ocean Waves (-1)", "Clears Beaufort wave override and restores dynamic weather waves.",
        [this, apply_beaufort]() {
            apply_beaufort(-1);
            notify("Ocean: Auto waves restored");
        }));

    p.rows.push_back(make_section("WATER LEVEL & OVERRIDES"));

    p.rows.push_back(make_float_slider(
        "Water Height Offset",
        "Global water level offset in meters via WATER::_SET_GLOBAL_WATER_HEIGHT_OFFSET (-10m to +30m).",
        wst.water_height_offset, -10.0f, 30.0f, 1.0f, "%.1f m",
        [this](float v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); world_.water_height_offset = v; }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::SET_GLOBAL_WATER_HEIGHT_OFFSET, v);
            });
        }));

    p.rows.push_back(make_float_slider(
        "Calmed Wave Scaler",
        "Adjusts calmed-zone wave height multiplier via WATER::SET_CALMED_WAVE_HEIGHT_SCALER (0.0x to 3.0x).",
        wst.wave_height_scaler, 0.0f, 3.0f, 0.25f, "%.2fx",
        [this](float v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); world_.wave_height_scaler = v; }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::SET_CALMED_WAVE_HEIGHT_SCALER, v);
            });
        }));

    p.rows.push_back(make_action("Clear Water Effect Areas", "Clears active water effect zones via WATER::_CLEAR_WATER_EFFECT_AREAS.",
        [this]() {
            enqueue([this]() {
                inv_.call<void>(natives::hash::CLEAR_WATER_EFFECT_AREAS);
                notify("Water effect areas cleared");
            });
        }));

    p.rows.push_back(make_action("Reset All Water Overrides", "Restores Beaufort Auto, 0m height offset, 1.0x wave scaler, and water grid.",
        [this]() {
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                world_.beaufort_scale = -1;
                world_.water_height_offset = 0.0f;
                world_.wave_height_scaler = 1.0f;
            }
            enqueue([this]() {
                inv_.call<void>(natives::hash::OVERRIDE_OCEAN_BEAUFORT_SCALE, static_cast<int32_t>(-1), false);
                inv_.call<void>(natives::hash::SET_GLOBAL_WATER_HEIGHT_OFFSET, 0.0f);
                inv_.call<void>(natives::hash::SET_CALMED_WAVE_HEIGHT_SCALER, 1.0f);
                inv_.call<void>(natives::hash::CLEAR_WATER_EFFECT_AREAS);
                inv_.call<void>(natives::hash::RESET_WATER_GRID_CENTRE);
                notify("All water overrides reset");
            });
        }));

    return p;
}

MenuPage Trainer::build_world_fx_page() {
    VisualFxState fxst{};
    bool blackout = false;
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        fxst = fx_;
        blackout = world_.blackout;
    }

    MenuPage p{};
    p.id = "world_fx";
    p.subtitle = "VISUAL FX & TIMECYCLES";

    p.rows.push_back(make_section("VISION MODES"));

    p.rows.push_back(make_toggle(
        "Night Vision",
        "Toggles night vision post-processing via GRAPHICS::SET_NIGHTVISION.",
        fxst.night_vision,
        [this](bool v) {
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                fx_.night_vision = v;
            }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::SET_NIGHTVISION, v);
                notify(v ? "Night Vision ON" : "Night Vision OFF");
            });
        }));

    p.rows.push_back(make_toggle(
        "Thermal Vision",
        "Toggles thermal / heat-signature vision via GRAPHICS::_SET_THERMAL_VISION_ACTIVE.",
        fxst.thermal_vision,
        [this](bool v) {
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                fx_.thermal_vision = v;
            }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::SET_THERMAL_VISION_ACTIVE, v);
                notify(v ? "Thermal Vision ON" : "Thermal Vision OFF");
            });
        }));

    p.rows.push_back(make_toggle(
        "Blackout / Disable Far Lights",
        "Disables distant artificial city lights via GRAPHICS::_DISABLE_FAR_ARTIFICIAL_LIGHTS.",
        blackout,
        [this](bool v) {
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                world_.blackout = v;
            }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::DISABLE_FAR_ARTIFICIAL_LIGHTS, v);
            });
        }));

    p.rows.push_back(make_section("TIMECYCLE MODIFIER"));

    p.rows.push_back(make_float_slider(
        "Timecycle Strength",
        "Adjusts active timecycle modifier blend weight (0.0 to 2.0 via SET_TIMECYCLE_MODIFIER_STRENGTH).",
        fxst.timecycle_strength, 0.0f, 2.0f, 0.1f, "%.1f",
        [this](float v) {
            const float clamped = std::clamp(v, 0.0f, 2.0f);
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                fx_.timecycle_strength = clamped;
            }
            enqueue([this, clamped]() {
                inv_.call<void>(natives::hash::SET_TIMECYCLE_MODIFIER_STRENGTH, clamped);
            });
        }));

    p.rows.push_back(make_action(
        "Clear Timecycle Modifier",
        "Immediately clears the active timecycle modifier via CLEAR_TIMECYCLE_MODIFIER.",
        [this]() {
            enqueue([this]() {
                inv_.call<void>(natives::hash::CLEAR_TIMECYCLE_MODIFIER);
                notify("Timecycle modifier cleared");
            });
        }));

    p.rows.push_back(make_action(
        "Fade Out Timecycle (2.0s)",
        "Smoothly transitions out of the active timecycle modifier over 2 seconds.",
        [this]() {
            enqueue([this]() {
                inv_.call<void>(natives::hash::SET_TRANSITION_OUT_OF_TIMECYCLE, 2.0f);
                notify("Fading out timecycle modifier...");
            });
        }));

    p.rows.push_back(make_section("VERIFIED TIMECYCLE PRESETS"));

    for (const auto& tc : kTimecyclePresets) {
        const char* name = tc.name;
        std::string display = tc.display;
        p.rows.push_back(make_action(
            display,
            std::string("Applies binary-verified timecycle hash '") + name + "' via _SET_TIMECYCLE_MODIFIER_BY_HASH.",
            [this, name, display]() {
                enqueue([this, name, display]() {
                    float strength = 1.0f;
                    {
                        std::lock_guard<std::mutex> lk(state_mutex_);
                        strength = fx_.timecycle_strength;
                    }
                    inv_.call<void>(natives::hash::SET_TIMECYCLE_MODIFIER_BY_HASH, natives::joaat32(name));
                    inv_.call<void>(natives::hash::SET_TIMECYCLE_MODIFIER_STRENGTH, strength);
                    notify("Timecycle: " + display);
                });
            },
            name));
    }

    p.rows.push_back(make_section("ANIMPOSTFX / SCREEN FX"));

    p.rows.push_back(make_toggle(
        "Freeze AnimPostFX Updates",
        "Suspends screen post-FX animation updates via GRAPHICS::_ANIMPOSTFX_SUSPEND_UPDATES.",
        fxst.suspend_postfx,
        [this](bool v) {
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                fx_.suspend_postfx = v;
            }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::ANIMPOSTFX_SUSPEND_UPDATES, v);
            });
        }));

    p.rows.push_back(make_action(
        "Stop All Screen PostFX",
        "Stops all currently playing AnimPostFX stacks via GRAPHICS::ANIMPOSTFX_STOP_ALL.",
        [this]() {
            enqueue([this]() {
                inv_.call<void>(natives::hash::ANIMPOSTFX_STOP_ALL);
                notify("Stopped all AnimPostFX");
            });
        }));

    p.rows.push_back(make_action(
        "Reset All Visual FX",
        "Clears night/thermal vision, resumes & stops AnimPostFX, and resets timecycle modifier.",
        [this]() {
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                fx_.timecycle_strength = 1.0f;
                fx_.night_vision = false;
                fx_.thermal_vision = false;
                fx_.suspend_postfx = false;
            }
            enqueue([this]() {
                inv_.call<void>(natives::hash::SET_NIGHTVISION, false);
                inv_.call<void>(natives::hash::SET_THERMAL_VISION_ACTIVE, false);
                inv_.call<void>(natives::hash::ANIMPOSTFX_SUSPEND_UPDATES, false);
                inv_.call<void>(natives::hash::ANIMPOSTFX_STOP_ALL);
                inv_.call<void>(natives::hash::CLEAR_TIMECYCLE_MODIFIER);
                inv_.call<void>(natives::hash::SET_TIMECYCLE_MODIFIER_STRENGTH, 1.0f);
                notify("All visual FX reset");
            });
        }));

    return p;
}

MenuPage Trainer::build_world_pop_page() {
    PopulationState pst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        pst = pop_;
    }

    MenuPage p{};
    p.id = "world_pop";
    p.subtitle = "POPULATION & TRAFFIC";

    p.rows.push_back(make_section("DENSITY MULTIPLIERS"));

    p.rows.push_back(make_float_slider(
        "Traffic Density",
        "Per-frame ambient & random vehicle density multiplier (0.0x = empty roads, 2.0x = dense).",
        pst.traffic_density, 0.0f, 2.0f, 0.1f, "%.1fx",
        [this](float v) {
            std::lock_guard<std::mutex> lk(state_mutex_);
            pop_.traffic_density = std::clamp(v, 0.0f, 2.0f);
        }));

    p.rows.push_back(make_float_slider(
        "Parked Vehicle Density",
        "Per-frame parked vehicle density multiplier (0.0x to 2.0x).",
        pst.parked_density, 0.0f, 2.0f, 0.1f, "%.1fx",
        [this](float v) {
            std::lock_guard<std::mutex> lk(state_mutex_);
            pop_.parked_density = std::clamp(v, 0.0f, 2.0f);
        }));

    p.rows.push_back(make_float_slider(
        "Pedestrian Density",
        "Per-frame ambient pedestrian density multiplier (0.0x to 2.0x).",
        pst.ped_density, 0.0f, 2.0f, 0.1f, "%.1fx",
        [this](float v) {
            std::lock_guard<std::mutex> lk(state_mutex_);
            pop_.ped_density = std::clamp(v, 0.0f, 2.0f);
        }));

    p.rows.push_back(make_float_slider(
        "Scenario Ped Density",
        "Per-frame scenario & sidewalk activity ped density multiplier (0.0x to 2.0x).",
        pst.scenario_ped_density, 0.0f, 2.0f, 0.1f, "%.1fx",
        [this](float v) {
            std::lock_guard<std::mutex> lk(state_mutex_);
            pop_.scenario_ped_density = std::clamp(v, 0.0f, 2.0f);
        }));

    p.rows.push_back(make_section("AMBIENT SPAWNERS"));

    p.rows.push_back(make_toggle(
        "Disable Road Population",
        "Disables ambient road traffic via POPULATION::DISABLE/ENABLE_AMBIENT_ROAD_POPULATION.",
        pst.disable_road_pop,
        [this](bool v) {
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                pop_.disable_road_pop = v;
            }
            enqueue([this, v]() {
                if (v) {
                    inv_.call<void>(natives::hash::DISABLE_AMBIENT_ROAD_POPULATION, true, true);
                    notify("Ambient road population disabled");
                } else {
                    inv_.call<void>(natives::hash::ENABLE_AMBIENT_ROAD_POPULATION);
                    notify("Ambient road population enabled");
                }
            });
        }));

    p.rows.push_back(make_toggle(
        "Random Boats",
        "Enables or disables ambient boat traffic via VEHICLE::SET_RANDOM_BOATS.",
        pst.random_boats,
        [this](bool v) {
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                pop_.random_boats = v;
            }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::SET_RANDOM_BOATS, v);
            });
        }));

    p.rows.push_back(make_toggle(
        "Random Trains",
        "Enables or disables ambient trains via VEHICLE::SET_RANDOM_TRAINS.",
        pst.random_trains,
        [this](bool v) {
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                pop_.random_trains = v;
            }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::SET_RANDOM_TRAINS, v);
            });
        }));

    p.rows.push_back(make_toggle(
        "Random Cops",
        "Enables or disables ambient patrol cops via PED::SET_CREATE_RANDOM_COPS.",
        pst.random_cops,
        [this](bool v) {
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                pop_.random_cops = v;
            }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::SET_CREATE_RANDOM_COPS, v);
            });
        }));

    p.rows.push_back(make_section("AREA CLEANUP & PRESETS"));

    auto make_clear_all = [&](const char* label, float radius) {
        p.rows.push_back(make_action(
            label,
            "Clears vehicles, peds, and debris around your position via CLEAR_AREA + CLEAR_AREA_OF_PEDS.",
            [this, radius, label]() {
                enqueue([this, radius, label]() {
                    const auto ped = get_player_ped();
                    if (!ped.valid()) return;
                    const auto pos = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, ped, false);
                    inv_.call<void>(natives::hash::CLEAR_AREA, pos, radius, static_cast<uint32_t>(0xFFFFFFFFu));
                    inv_.call<void>(natives::hash::CLEAR_AREA_OF_PEDS, pos, radius, false, false, false);
                    notify(std::string("Done: ") + label);
                });
            }));
    };
    make_clear_all("Clear Vehicles & Peds (50m)",  50.0f);
    make_clear_all("Clear Vehicles & Peds (150m)", 150.0f);
    make_clear_all("Clear Vehicles & Peds (300m)", 300.0f);

    p.rows.push_back(make_action(
        "Clear Ambient Traffic Now",
        "Clears ambient road & vehicle population immediately.",
        [this]() {
            enqueue([this]() {
                inv_.call<void>(natives::hash::CLEAR_AMBIENT_VEHICLE_POPULATION);
                inv_.call<void>(natives::hash::CLEAR_AMBIENT_ROAD_POPULATION);
                notify("Ambient traffic cleared");
            });
        }));

    p.rows.push_back(make_action(
        "Clear All Ambient Peds Now",
        "Clears all ambient pedestrians via PED::_CLEAR_ALL_PED_POPULATION.",
        [this]() {
            enqueue([this]() {
                inv_.call<void>(natives::hash::CLEAR_ALL_PED_POPULATION, false, false, false);
                notify("Ambient peds cleared");
            });
        }));

    p.rows.push_back(make_action(
        "Instantly Repopulate World",
        "Immediately refills vehicle and pedestrian population around the player.",
        [this]() {
            enqueue([this]() {
                inv_.call<void>(natives::hash::INSTANTLY_FILL_VEHICLE_POPULATION);
                inv_.call<void>(natives::hash::INSTANTLY_FILL_PED_POPULATION);
                notify("Repopulating traffic & peds...");
            });
        }));

    p.rows.push_back(make_action(
        "Ghost Town Preset (0.0x + Clear 300m)",
        "Sets all density sliders to 0.0x, disables road population, and clears 300m around you.",
        [this]() {
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                pop_.traffic_density = 0.0f;
                pop_.parked_density = 0.0f;
                pop_.ped_density = 0.0f;
                pop_.scenario_ped_density = 0.0f;
                pop_.disable_road_pop = true;
            }
            enqueue([this]() {
                inv_.call<void>(natives::hash::DISABLE_AMBIENT_ROAD_POPULATION, true, true);
                inv_.call<void>(natives::hash::CLEAR_AMBIENT_VEHICLE_POPULATION);
                inv_.call<void>(natives::hash::CLEAR_AMBIENT_ROAD_POPULATION);
                const auto ped = get_player_ped();
                if (ped.valid()) {
                    const auto pos = inv_.call<vise::Vec3>(natives::hash::GET_ENTITY_COORDS, ped, false);
                    inv_.call<void>(natives::hash::CLEAR_AREA, pos, 300.0f, static_cast<uint32_t>(0xFFFFFFFFu));
                    inv_.call<void>(natives::hash::CLEAR_AREA_OF_PEDS, pos, 300.0f, false, false, false);
                }
                notify("Ghost Town enabled (0.0x density)");
            });
        }));

    p.rows.push_back(make_action(
        "Reset Population Defaults",
        "Restores all density sliders to 1.0x and re-enables roads, boats, trains, and cops.",
        [this]() {
            {
                std::lock_guard<std::mutex> lk(state_mutex_);
                pop_ = PopulationState{};
            }
            enqueue([this]() {
                inv_.call<void>(natives::hash::ENABLE_AMBIENT_ROAD_POPULATION);
                inv_.call<void>(natives::hash::SET_RANDOM_BOATS, true);
                inv_.call<void>(natives::hash::SET_RANDOM_TRAINS, true);
                inv_.call<void>(natives::hash::SET_CREATE_RANDOM_COPS, true);
                notify("Population defaults restored");
            });
        }));

    return p;
}

MenuPage Trainer::build_time_page() {
    WorldState wst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        wst = world_;
    }

    MenuPage p{};
    p.id = "world_time";
    p.subtitle = "TIME OF DAY";

    auto add_time_preset = [&](const char* label, int32_t hour, int32_t minute) {
        p.rows.push_back(make_action(label, "Sets the in-game clock to this time.",
            [this, label, hour, minute]() {
                enqueue([this, label, hour, minute]() {
                    inv_.call<void>(natives::hash::SET_CLOCK_TIME, hour, minute, static_cast<int32_t>(0), true);
                    notify(std::string("Time: ") + label);
                });
            }));
    };

    add_time_preset("Morning (08:00)",    8,  0);
    add_time_preset("Noon (12:00)",      12,  0);
    add_time_preset("Afternoon (16:00)", 16,  0);
    add_time_preset("Sunset (19:30)",    19, 30);
    add_time_preset("Night (23:00)",     23,  0);
    add_time_preset("Midnight (00:00)",   0,  0);

    p.rows.push_back(make_section("CLOCK CONTROLS"));

    p.rows.push_back(make_action("+1 Hour", "Advances the in-game clock by one hour.",
        [this]() {
            enqueue([this]() {
                const int32_t cur_h = inv_.call<int32_t>(natives::hash::GET_CLOCK_HOURS);
                const int32_t h = (((cur_h + 1) % 24) + 24) % 24;
                const int32_t m = std::clamp(inv_.call<int32_t>(natives::hash::GET_CLOCK_MINUTES), 0, 59);
                inv_.call<void>(natives::hash::SET_CLOCK_TIME, h, m, static_cast<int32_t>(0), true);
            });
        }));

    p.rows.push_back(make_action("-1 Hour", "Rewinds the in-game clock by one hour.",
        [this]() {
            enqueue([this]() {
                const int32_t cur_h = inv_.call<int32_t>(natives::hash::GET_CLOCK_HOURS);
                const int32_t h = (((cur_h + 23) % 24) + 24) % 24;
                const int32_t m = std::clamp(inv_.call<int32_t>(natives::hash::GET_CLOCK_MINUTES), 0, 59);
                inv_.call<void>(natives::hash::SET_CLOCK_TIME, h, m, static_cast<int32_t>(0), true);
            });
        }));

    p.rows.push_back(make_toggle("Freeze Time", "Pauses progression of the in-game clock.", wst.freeze_time,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); world_.freeze_time = v; }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::PAUSE_CLOCK, v, false);
            });
        }));

    return p;
}

MenuPage Trainer::build_misc_page() {
    MiscState mst{};
    {
        std::lock_guard<std::mutex> lk(state_mutex_);
        mst = misc_;
    }

    MenuPage p{};
    p.id = "misc";
    p.subtitle = "MISC & RADIO";

    p.rows.push_back(make_action("Next Radio Track", "Skips forward to the next track on the active radio station.",
        [this]() {
            enqueue([this]() {
                inv_.call<void>(natives::hash::SKIP_RADIO_FORWARD);
                notify("Skipped radio track");
            });
        }));

    p.rows.push_back(make_toggle("Hide HUD", "Toggles the game's global HUD visibility.", mst.hide_hud,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); misc_.hide_hud = v; }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::SET_HUD_ENABLED, !v);
            });
        }));

    p.rows.push_back(make_toggle("Hide Minimap", "Toggles minimap visibility override.", mst.hide_minimap,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); misc_.hide_minimap = v; }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::SET_SHOW_MINIMAP_OVERRIDE, !v);
            });
        }));

    p.rows.push_back(make_action("Clear Timecycle Modifier", "Removes any active screen/post-FX timecycle modifier.",
        [this]() {
            enqueue([this]() {
                inv_.call<void>(natives::hash::CLEAR_TIMECYCLE_MODIFIER);
                notify("Timecycle modifier cleared");
            });
        }));

    p.rows.push_back(make_toggle("Pause Game", "Pauses or resumes the game world simulation.", mst.game_paused,
        [this](bool v) {
            { std::lock_guard<std::mutex> lk(state_mutex_); misc_.game_paused = v; }
            enqueue([this, v]() {
                inv_.call<void>(natives::hash::SET_GAME_PAUSED, v);
            });
        }));

    return p;
}

MenuPage Trainer::build_settings_page() {
    const MenuSettings cfg = menu_settings();

    MenuPage p{};
    p.id = "settings";
    p.subtitle = "SETTINGS";

    p.rows.push_back(make_choice("Theme", "Switches header banner and accent color palette.",
        {"Classic Blue", "Vice Dusk", "Crimson", "Emerald", "Midnight"}, cfg.theme,
        [this](int idx) {
            auto s = menu_settings();
            s.theme = idx;
            set_menu_settings(s);
        }));

    p.rows.push_back(make_float_slider("Menu Width", "Normalized menu width (0.18 to 0.30 of screen width).",
        cfg.width, 0.18f, 0.30f, 0.005f, "%.3f",
        [this](float v) {
            auto s = menu_settings();
            s.width = v;
            set_menu_settings(s);
        }));

    p.rows.push_back(make_float_slider("Position X", "Horizontal menu anchor (0.01 to 0.75).",
        cfg.pos_x, 0.01f, 0.75f, 0.01f, "%.2f",
        [this](float v) {
            auto s = menu_settings();
            s.pos_x = v;
            set_menu_settings(s);
        }));

    p.rows.push_back(make_float_slider("Position Y", "Vertical menu anchor (0.01 to 0.40).",
        cfg.pos_y, 0.01f, 0.40f, 0.01f, "%.2f",
        [this](float v) {
            auto s = menu_settings();
            s.pos_y = v;
            set_menu_settings(s);
        }));

    p.rows.push_back(make_choice("Toggle Key", "Primary hotkey to open or hide the menu.",
        {"F4", "Insert", "F5", "Home"}, toggle_vk_to_index(cfg.toggle_vk),
        [this](int idx) {
            auto s = menu_settings();
            const size_t clamped = static_cast<size_t>(std::clamp(idx, 0, static_cast<int>(kToggleKeyVks.size()) - 1));
            s.toggle_vk = kToggleKeyVks[clamped];
            set_menu_settings(s);
        }));

    p.rows.push_back(make_section("PERSISTENCE"));

    p.rows.push_back(make_action("Save Settings Now", "Writes settings to %LOCALAPPDATA%\\VISE\\vise-menu.json.",
        [this]() {
            if (save_settings(menu_settings())) {
                notify("Settings saved");
            } else {
                notify("Failed to save settings");
            }
        }));

    p.rows.push_back(make_action("Load Saved Settings", "Reloads persisted settings from vise-menu.json.",
        [this]() {
            load_settings();
            notify("Settings reloaded");
        }));

    p.rows.push_back(make_action("Reset Defaults", "Restores default theme, position, width, and F4 hotkey.",
        [this]() {
            set_menu_settings(MenuSettings{});
            notify("Settings reset to defaults");
        }));

    return p;
}

} // namespace vise_menu
