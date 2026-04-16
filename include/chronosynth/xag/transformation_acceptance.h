#ifndef CHRONOSYNTH_XAG_TRANSFORMATION_ACCEPTANCE_H
#define CHRONOSYNTH_XAG_TRANSFORMATION_ACCEPTANCE_H

#include <mockturtle/networks/xag.hpp>

namespace chronosynth::xag {

// Compare two XAG networks using the weighted multi‑objective cost (Task 11).
// Returns true if the candidate network's cost is strictly less than the current network's cost,
// guaranteeing monotonic improvement.
// Optionally, a tolerance can be used to avoid churning due to floating point errors.
bool should_accept_transformation(const mockturtle::xag_network& current,
                                  const mockturtle::xag_network& candidate,
                                  double tolerance = 1e-9);

} // namespace chronosynth::xag

#endif
