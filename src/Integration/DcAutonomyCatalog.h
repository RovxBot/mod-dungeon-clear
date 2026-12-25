#ifndef DC_AUTONOMY_CATALOG_H
#define DC_AUTONOMY_CATALOG_H

#include "DcAutonomyPilot.h"
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace DcAutonomy
{
inline namespace V2
{
// Separate catalog capability and profile version; the V2 permit and
// executor layouts stay unchanged for existing consumers of the RFC pilot.
inline constexpr std::uint32_t CatalogVersion = 1;
inline constexpr std::uint32_t CatalogProfileVersion = 2;
struct CatalogProfile
{
    std::uint32_t version = CatalogProfileVersion, id = 0, map = 0, difficulty = 0, expansion = 0;
    std::uint32_t minLevel = 0, minItemLevel = 0, requiredEncounters = 0;
    std::string name, reason = "catalog_unavailable";
};
struct CatalogEvidence
{
    std::uint32_t map = 0, expansion = 0, cap = 0, recommendedLevel = 0;
    bool normalDungeon = false, isolatedWing = false, entrance = false, exit = false, actionableRoster = false;
    std::string name;
    std::vector<std::uint32_t> encounterIndices;
};
inline CatalogProfile BuildCatalogProfile(CatalogEvidence const& e)
{
    CatalogProfile p;
    p.id = p.map = e.map;
    p.expansion = e.expansion;
    p.name = e.name;
    // The existing curated run-level recommendation is a conservative
    // admission floor, not a level grant, upper bracket, or guarantee of success.
    p.minLevel = e.map == Ragefire.map ? Ragefire.minLevel : e.recommendedLevel;
    p.minItemLevel = e.map == Ragefire.map ? Ragefire.minItemLevel : 0;
    if (!e.map || !e.normalDungeon || e.cap != 5 || e.expansion > 1)
        p.reason = "not_classic_tbc_normal_five_player";
    else if (e.isolatedWing)
        p.reason = "isolated_wing_requires_explicit_entry_selection";
    else if (!p.minLevel || p.minLevel > PilotMaxLevel(e.expansion))
        p.reason = "invalid_recommended_level";
    else if (!e.entrance || !e.exit)
        p.reason = "missing_ordinary_outdoor_portal";
    else if (!e.actionableRoster)
        p.reason = "no_actionable_dungeon_clear_roster";
    else if (e.encounterIndices.empty())
        p.reason = "missing_instance_encounter_evidence";
    else
    {
        for (auto bit : e.encounterIndices)
        {
            if (bit >= 32 || (p.requiredEncounters & (1u << bit)))
            {
                p.requiredEncounters = 0;
                p.reason = "invalid_or_duplicate_encounter_index";
                return p;
            }
            p.requiredEncounters |= 1u << bit;
        }
        p.reason.clear();
    }
    return p;
}
inline bool CatalogAllowed(CatalogProfile const& p, std::uint32_t version, std::uint32_t id,
                           std::uint32_t map, std::uint32_t difficulty, std::uint32_t realmExpansion)
{
    return p.reason.empty() && p.version == CatalogProfileVersion && version == p.version &&
           id && id == p.id && map == p.map && p.id == p.map && !difficulty && !p.difficulty &&
           realmExpansion <= 1 && p.expansion <= realmExpansion && p.requiredEncounters &&
           p.minLevel && p.minLevel <= PilotMaxLevel(realmExpansion);
}
inline bool CatalogEligible(CatalogProfile const& p, std::uint32_t realmExpansion, std::uint32_t level,
                            std::uint32_t itemLevel)
{
    return CatalogAllowed(p, p.version, p.id, p.map, p.difficulty, realmExpansion) &&
           level >= p.minLevel && level <= PilotMaxLevel(realmExpansion) && itemLevel >= p.minItemLevel;
}
inline bool CatalogCompleted(bool allCleared, std::uint32_t observed, std::uint32_t required)
{
    return allCleared && required && (observed & required) == required;
}
struct Catalog
{
    std::uint32_t version = CatalogVersion;
    // Read-only world-thread metadata. Refused maps have an explicit reason.
    // No characters, coordinates, gear, routes, or privileged test operations
    // are created by querying the catalog.
    std::vector<CatalogProfile> (*list)(std::uint32_t realmExpansion) = nullptr;
};
inline std::atomic<Catalog const*> CatalogProvider{nullptr};
inline bool RegisterCatalog(Catalog const* provider)
{
    if (!provider || provider->version != CatalogVersion || !provider->list)
        return false;
    Catalog const* expected = nullptr;
    return CatalogProvider.compare_exchange_strong(expected, provider) || expected == provider;
}
inline Catalog const* GetCatalog()
{
    auto* p = CatalogProvider.load(std::memory_order_acquire);
    return p && p->version == CatalogVersion && p->list ? p : nullptr;
}
} // namespace V2
} // namespace DcAutonomy
#endif
