// Executes catalog policy and the actual data adapter with engine fakes.
// No dungeon run, game binary or live data.
#include "Integration/DcAutonomyController.h"
#include <cassert>
#include <iostream>
#include <map>
#include <vector>
using namespace DcAutonomy;
enum Difficulty { DUNGEON_DIFFICULTY_NORMAL };
enum { ENCOUNTER_CREDIT_KILL_CREATURE, ENCOUNTER_CREDIT_CAST_SPELL };
struct MapEntry
{
    bool dungeon = true, raid = false, outside = false;
    unsigned expansion = 0;
    bool IsDungeon() const { return dungeon; }
    bool IsRaid() const { return raid; }
    bool IsContinent() const { return outside; }
    bool Instanceable() const { return !outside; }
    unsigned Expansion() const { return expansion; }
};
struct MapStore
{
    std::map<unsigned, MapEntry> entries;
    MapEntry const* LookupEntry(unsigned map) const
    {
        auto it = entries.find(map); return it == entries.end() ? nullptr : &it->second;
    }
} sMapStore;
namespace DcTestDungeonRegistry
{
struct Row { unsigned mapId; char const* name; unsigned recommendedLevel; char const* wing = ""; bool scenario = false; unsigned cap = 5; };
std::vector<Row> rows;
auto const& All() { return rows; }
bool IsScenario(Row const& row) { return row.scenario; }
unsigned MaxPlayers(Row const& row) { return row.cap; }
}
struct Wing { bool isolated = true; };
struct DungeonWingRegistry
{
    static Wing const* Get(unsigned map) { static Wing w; return map == 189 ? &w : nullptr; }
};
struct Trigger { unsigned map = 0; float x = 1, y = 2, z = 3; };
struct Portal { unsigned target_mapId; float target_X = 1, target_Y = 2, target_Z = 3, target_Orientation = 0; };
struct Definition { unsigned id, mapId, difficulty, encounterIndex; };
struct Encounter { Definition const* dbcEntry; unsigned creditEntry, creditType; };
struct ObjectMgr
{
    std::map<unsigned, Portal> entrance, exit;
    std::map<unsigned, std::vector<Encounter const*>> encounters;
    bool GetInstanceTemplate(unsigned) const { return true; }
    auto const& GetAllAreaTriggerTeleports() const { return entrance; }
    Trigger const* GetAreaTrigger(unsigned) const { static Trigger t; return &t; }
    Portal const* GetGoBackTrigger(unsigned map) const
    { auto it = exit.find(map); return it == exit.end() ? nullptr : &it->second; }
    auto GetDungeonEncounterList(unsigned map, Difficulty) const
    { auto it = encounters.find(map); return it == encounters.end() ? nullptr : &it->second; }
} objects;
#define sObjectMgr (&objects)
struct MapMgr
{
    static bool IsValidMapCoord(unsigned, float, float, float, float = 0) { return true; }
};
struct Anchor { unsigned entry; bool skipByDesign = false; };
struct BossSpawnIndex
{
    static std::vector<Anchor> Get(unsigned, Difficulty) { return {}; }
};
struct DcDiffKey { static unsigned Dungeon(Difficulty) { return 0; } };
struct BossRosterRegistry
{
    // Dynamic boss/ordinary event roster, even when BossSpawnIndex is empty.
    static std::vector<Anchor> Apply(unsigned map, unsigned, std::vector<Anchor>)
    { return map == 47 ? std::vector<Anchor>{} : std::vector<Anchor>{{1, false}}; }
};
#include "AutonomyCatalogBody.h"

namespace
{
Permit issued;
bool used = false;
bool Authorize(Permit const& p, bool consume)
{
    if (!Same(p, issued) || (consume && used))
        return false;
    if (consume) used = true;
    return true;
}
std::vector<CatalogProfile> profiles;
std::vector<CatalogProfile> List(std::uint32_t cap)
{
    auto rows = profiles;
    for (auto& r : rows)
        if (r.expansion > cap) r.reason = "above_realm_expansion_cap";
    return rows;
}
struct FakePort final : Port
{
    bool OnWorldThread() const override { return true; }
    bool Enabled() const override { return true; }
    std::uint64_t Now() const override { return 100; }
    std::uint32_t CatalogMask(Permit const& p) const override
    {
        for (auto const& r : profiles)
            if (CatalogAllowed(r, p.profileVersion, p.profile, p.map, p.difficulty, p.realmExpansion))
                return r.requiredEncounters;
        return 0;
    }
    std::string Validate(Permit const&) const override { return {}; }
    bool Initialize(Permit const&) override { return true; }
    Status Observe(Permit const& p) override
    {
        auto s = Controller::Identity(p); s.state = state; s.encounters = mask; s.requiredEncounters = required; return s;
    }
    bool Teardown(Permit const&) override { return true; }
    State state = State::Running;
    unsigned mask = 0, required = 0;
};
}
int main()
{
    using DcTestDungeonRegistry::Row;
    DcTestDungeonRegistry::rows = {{36,"classic",24}, {543,"tbc",62}, {189,"wing",30,"wing"},
                                   {574,"wrath",70}, {47,"no roster",30}, {33,"no exit",24},
                                   {48,"bad evidence",24}, {532,"raid",70,"",false,10},
                                   {36,"scenario",20,"",true}, {543,"alternate",61,"wing"}};
    sMapStore.entries[0] = {false,false,true,0};
    std::map<unsigned, Definition> definitions;
    std::map<unsigned, Encounter> encounters;
    for (auto const& row : DcTestDungeonRegistry::rows)
    {
        if (row.scenario || sMapStore.entries.count(row.mapId)) continue;
        unsigned expansion = row.mapId == 574 ? 2 : row.mapId == 543 || row.mapId == 532 ? 1 : 0;
        sMapStore.entries[row.mapId] = {true, row.cap > 5, false, expansion};
        objects.entrance[row.mapId] = {row.mapId};
        if (row.mapId != 33) objects.exit[row.mapId] = {0};
        definitions[row.mapId] = {row.mapId,row.mapId,0,31};
        encounters[row.mapId] = {&definitions[row.mapId], 1, ENCOUNTER_CREDIT_CAST_SPELL};
        objects.encounters[row.mapId] = {&encounters[row.mapId]};
    }
    // A duplicated bit must not become a smaller requirement.
    objects.encounters[48].push_back(&encounters[48]);
    profiles = BuildCatalog();
    auto profile = [&](unsigned map) -> CatalogProfile const&
    {
        for (auto const& r : profiles) if (r.map == map) return r;
        assert(false); return profiles.front();
    };
    auto const& classic = profile(36);
    auto const& tbc = profile(543);
    assert(classic.reason.empty() && tbc.reason.empty() && tbc.minLevel == 62);
    assert(classic.requiredEncounters == 0x80000000u && tbc.requiredEncounters == classic.requiredEncounters);
    assert(profile(189).reason == "isolated_wing_requires_explicit_entry_selection");
    assert(profile(574).reason == "not_classic_tbc_normal_five_player" && !profile(532).reason.empty());
    assert(profile(47).reason == "no_actionable_dungeon_clear_roster");
    assert(profile(33).reason == "missing_ordinary_outdoor_portal");
    assert(profile(48).reason == "invalid_or_duplicate_encounter_index");
    assert(CatalogEligible(classic,0,24,10) && !CatalogEligible(classic,0,61,100));
    assert(!CatalogEligible(tbc,0,70,100) && !CatalogEligible(tbc,1,61,100));
    assert(CatalogEligible(tbc,1,62,1) && !CatalogEligible(tbc,2,70,100));
    assert(!CatalogAllowed(tbc,CatalogProfileVersion,543,36,0,1));
    assert(!CatalogAllowed(tbc,CatalogProfileVersion,543,543,1,1));
    assert(!CatalogCompleted(true,0,0) && !CatalogCompleted(false,0x80000000u,0x80000000u));
    Catalog invalid{0,List}; assert(!RegisterCatalog(&invalid));
    Catalog provider{CatalogVersion,List}; assert(RegisterCatalog(&provider));
    assert(GetCatalog()->list(0).size() == profiles.size());
    Owner owner{Version,Authorize}; assert(RegisterOwner(&owner));
    FakePort port;
    Controller controller(port);
    auto make = [&]()
    {
        issued = {}; used = false;
        issued.owner=1; issued.operation=1; issued.revision=1; issued.nonce=1; issued.expires=110;
        issued.group=1; issued.leader=1; issued.instance=1; issued.members={1,2,3,4,5};
        issued.profileVersion=CatalogProfileVersion; issued.profile=issued.map=543; issued.realmExpansion=1;
        return issued;
    };
    auto p = make();
    p = issued; p.profile=p.map=574; issued=p;
    assert(controller.Start(p).reason == "catalog_profile_or_mask_unavailable" && !used);
    p = make(); port.required=tbc.requiredEncounters;
    assert(controller.Start(p).state == State::Running && used);
    port.state=State::Completed; port.mask=1; port.required=1;
    assert(controller.Poll(p).state == State::Failed); // Wrong completion mask not accepted.
    p = make(); port.state=State::Running; port.mask=0; port.required=tbc.requiredEncounters;
    assert(controller.Start(p).state == State::Running);
    port.state=State::Completed; port.mask=tbc.requiredEncounters;
    auto done=controller.Poll(p); assert(done.state == State::Completed && done.quiescent);
    std::cout << "PASS catalog adapter, normal dungeon and cap gates, dynamic roster/credit, mask and permit fencing\n";
}
