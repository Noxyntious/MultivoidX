// coop/net/build_name.h -- how a build number is written for a player, and which mod it belongs to.
//
// MultivoidX is a fork of Multivoid and changes the wire, so the two never share a lobby. The gate between them is the
// build number alone, as it is between any two builds (build_number.h): a MultivoidX build is kForkBase plus the number
// of the Multivoid build it stands on, a range Multivoid's own numbers are far below. The name follows the number, so
// a server's row names its mod on the number the master lists: "mvx10446" here, "b421" for a Multivoid build.

#pragma once

#include <string>

namespace coop::net {

inline constexpr int kForkBase = 10000;
inline constexpr int kForkEnd  = 20000;   // one past the last number of the range

inline constexpr bool IsForkBuild(int build) { return build >= kForkBase && build < kForkEnd; }

// The build number with its mod's prefix: "mvx10446" or "b421".
inline std::string BuildName(int build) { return (IsForkBuild(build) ? "mvx" : "b") + std::to_string(build); }

// The name of the mod a build belongs to.
inline constexpr const char* ModName(int build) { return IsForkBuild(build) ? "MultivoidX" : "Multivoid"; }

}  // namespace coop::net
