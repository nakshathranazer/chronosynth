#ifndef CHRONOSYNTH_XAG_PATH_COMPRESSION_H
#define CHRONOSYNTH_XAG_PATH_COMPRESSION_H

#include <mockturtle/networks/xag.hpp>

namespace chronosynth::xag {

// Apply path compression to flatten logic trees.
// Returns a new XAG network where depth is reduced by flattening XOR/AND chains.
mockturtle::xag_network xag_path_compression(const mockturtle::xag_network& xag);

} // namespace chronosynth::xag

#endif
