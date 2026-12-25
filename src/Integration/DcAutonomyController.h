#ifndef DC_AUTONOMY_CONTROLLER_H
#define DC_AUTONOMY_CONTROLLER_H

#include "DcAutonomyApi.h"
#include <algorithm>
#include <set>

namespace DcAutonomy
{
inline namespace V2
{
// One autonomous operation, bounded memory. Engine adapter supplies authoritative
// evidence; this same controller is executed by the deterministic tests.
class Port
{
public:
    virtual ~Port() = default;
    virtual bool OnWorldThread() const = 0;
    virtual bool Enabled() const = 0;
    virtual std::uint64_t Now() const = 0;
    virtual std::string Validate(Permit const&) const = 0;
    // Catalog permits require the provider's independently resolved mask;
    // absent adapters cannot accept arbitrary maps. Legacy RFC remains fixed.
    virtual std::uint32_t CatalogMask(Permit const&) const { return 0; }
    virtual bool Initialize(Permit const&) = 0;
    virtual Status Observe(Permit const&) = 0;
    virtual bool Teardown(Permit const&) = 0;
};
class Controller
{
public:
    explicit Controller(Port& port) : _port(port) {}
    Status Start(Permit const& p)
    {
        if (!_port.OnWorldThread())
            return Refuse(p, "wrong_world_thread");
        if (!_port.Enabled())
            return Refuse(p, "trusted_bridge_disabled");
        auto* owner = OwnerProvider.load(std::memory_order_acquire);
        if (!owner || owner->version != Version || !owner->authorize)
            return Refuse(p, "owner_provider_missing");
        auto now = _port.Now();
        std::set<std::uint32_t> unique(p.members.begin(), p.members.end());
        bool legacy = PilotAllowed(p.profileVersion, p.profile, p.map, p.difficulty, p.realmExpansion);
        bool catalog = p.profileVersion == CatalogProfileVersion && p.profile == p.map &&
                       p.map && !p.difficulty && p.realmExpansion <= 1;
        if (p.version != Version || !p.owner || !p.operation || !p.nonce || !p.revision || !p.group || !p.leader ||
            !p.instance || (!legacy && !catalog) ||
            p.expires <= now || p.expires - now > 15 ||
            unique.size() != 5 || unique.count(0) || !unique.count(p.leader))
            return Refuse(p, "invalid_or_expired_permit");
        if (_held && !_status.quiescent)
            return Refuse(p, "run_already_owned");
        // The owner remembers consumed permits; the executor never accepts an
        // operation ID, nonce or roster as authority on its own.
        if (!owner->authorize(p, false))
            return Refuse(p, "permit_rejected_by_owner");
        auto rejection = _port.Validate(p);
        if (!rejection.empty())
            return Refuse(p, rejection);
        std::uint32_t required = catalog ? _port.CatalogMask(p) : 0;
        if (catalog && !required)
            return Refuse(p, "catalog_profile_or_mask_unavailable");
        if (!owner->authorize(p, true))
            return Refuse(p, "permit_replayed_or_revoked");
        _required = required;
        _permit = p;
        _held = true;
        _status = Identity(p);
        _status.state = State::Starting;
        _status.lastProgress = now;
        _status.reason = "starting";
        if (!_port.Initialize(p))
        {
            _status.state = State::Failed;
            _status.reason = "shared_initialization_failed";
            return _status;
        }
        return Poll(p);
    }
    Status Poll(Permit const& p)
    {
        if (!_port.OnWorldThread())
            return Refuse(p, "wrong_world_thread");
        if (!_held || !Same(p, _permit))
            return Refuse(p, "run_identity_mismatch");
        if (Terminal(_status.state))
        {
            if (!_status.quiescent)
                _status.quiescent = _port.Teardown(p);
            return _status;
        }
        auto observed = _port.Observe(p);
        if (!Matches(observed, p))
        {
            observed = Identity(p);
            observed.state = State::Failed;
            observed.reason = "executor_observation_identity_mismatch";
        }
        bool complete = _permit.profileVersion == CatalogProfileVersion ?
            (observed.requiredEncounters == _required && CatalogCompleted(true, observed.encounters, _required)) :
            PilotCompleted(true, observed.encounters, observed.requiredEncounters);
        if (observed.state == State::Completed && !complete)
        {
            observed.state = State::Failed;
            observed.reason = "terminal_missing_pilot_encounter_evidence";
        }
        _status = std::move(observed);
        _status.reason.resize(std::min<std::size_t>(_status.reason.size(), 160));
        if (Terminal(_status.state))
            _status.quiescent = _port.Teardown(p);
        return _status;
    }
    Status Stop(Permit const& p)
    {
        if (!_port.OnWorldThread())
            return Refuse(p, "wrong_world_thread");
        if (!_held || !Same(p, _permit))
            return Refuse(p, "run_identity_mismatch");
        if (_status.quiescent)
            return _status;
        if (!_port.Teardown(p))
        {
            _status.reason = "stop_pending_identity_or_logout";
            return _status;
        }
        if (!Terminal(_status.state))
        {
            _status.state = State::Stopped;
            _status.reason = "authorised_stop";
        }
        _status.quiescent = true;
        return _status;
    }
    // Called on every world update even when the feature is disabled. No SQL.
    void Tick()
    {
        if (!_held || _status.quiescent || !_port.OnWorldThread())
            return;
        auto* owner = OwnerProvider.load(std::memory_order_acquire);
        if (!_port.Enabled() || !owner || owner->version != Version || !owner->authorize || !owner->authorize(_permit, false) ||
            !_port.Validate(_permit).empty() ||
            (_permit.profileVersion == CatalogProfileVersion && _port.CatalogMask(_permit) != _required))
            Stop(_permit);
        else
            Poll(_permit);
    }
    static Status Identity(Permit const& p)
    {
        Status s;
        s.operation = p.operation;
        s.run = p.nonce;
        s.leader = p.leader;
        s.group = p.group;
        s.map = p.map;
        s.instance = p.instance;
        return s;
    }

private:
    static Status Refuse(Permit const& p, std::string reason)
    {
        auto s = Identity(p);
        s.reason = std::move(reason);
        return s;
    }
    Port& _port;
    bool _held = false;
    std::uint32_t _required = 0;
    Permit _permit;
    Status _status;
};
} // namespace V2
} // namespace DcAutonomy
#endif
