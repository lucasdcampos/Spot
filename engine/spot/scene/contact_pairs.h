#pragma once

// Engine-internal: the pairs of entities touching, which the physics worlds keep from step to step to tell their
// components when contacts begin, go on and end.

#include "spot/core/ids/entity_id.h"

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

namespace Spot::Detail {

// A pair of entities touching, the lower id first.
struct ContactPair {
    EntityId first;
    EntityId second;
    bool trigger;
    // Whose trigger it is, for trigger pairs: the first entity's or the second's.
    bool firstIsTrigger;

    friend auto operator<=>(const ContactPair&, const ContactPair&) = default;
};

enum class ContactPhase { Enter, Stay, Exit };

// Each step adds its contacts, as many per pair as their bodies have and as the first entity of the pair sees them,
// then finishes, which keeps the hardest hit of each pair and tells what began, went on and ended since the step
// before. The collision type has an impulse, which tells how hard it hit.
template <typename Collision>
class ContactPairs {
public:
    struct Contact {
        ContactPair pair;
        Collision collision;
        // Whether the pair still pushes on each other, rather than resting apart within the contact margin.
        bool active;
    };

    void Add(const ContactPair& pair, const Collision& collision, bool active) {
        m_current.push_back({pair, collision, active});
    }

    // Calls send(contact, phase) for the pairs that began, went on while active, or ended, in the order of the
    // pairs. The pairs are all known before the first call, so what the calls change affects the next step only.
    template <typename Send>
    void Finish(Send&& send) {
        std::ranges::sort(m_current, [](const Contact& a, const Contact& b) {
            return a.pair != b.pair ? a.pair < b.pair : a.collision.impulse > b.collision.impulse;
        });
        std::size_t kept = 0;
        for (std::size_t i = 0; i < m_current.size(); ++i) {
            if (kept > 0 && m_current[kept - 1].pair == m_current[i].pair) {
                m_current[kept - 1].active = m_current[kept - 1].active || m_current[i].active;
            } else {
                m_current[kept++] = m_current[i];
            }
        }
        m_current.resize(kept);

        // Both lists are sorted, so one walk through both finds what ended, began and went on. The vectors keep
        // their memory from step to step.
        std::swap(m_current, m_previous);
        const std::vector<Contact>& now = m_previous;
        const std::vector<Contact>& before = m_current;
        std::size_t i = 0;
        std::size_t j = 0;
        while (i < before.size() || j < now.size()) {
            if (j == now.size() || (i < before.size() && before[i].pair < now[j].pair)) {
                send(before[i++], ContactPhase::Exit);
            } else if (i == before.size() || now[j].pair < before[i].pair) {
                send(now[j++], ContactPhase::Enter);
            } else {
                if (now[j].active) {
                    send(now[j], ContactPhase::Stay);
                }
                ++i;
                ++j;
            }
        }
        m_current.clear();
    }

    // The pairs touching after the last step, in their order.
    const std::vector<Contact>& GetTouching() const { return m_previous; }

private:
    std::vector<Contact> m_previous;
    std::vector<Contact> m_current;
};

} // namespace Spot::Detail
