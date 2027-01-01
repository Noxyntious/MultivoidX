// coop/mod_data/import_steps.h -- coop/mod_data/place_import.h over an environment it is given, as places.h is: the live
// one is data_place.cpp's, the selftest makes its own. Private to coop/mod_data.

#pragma once

#include "places.h"

#include "coop/mod_data/place_import.h"

namespace coop::place_import {

std::optional<Found> Look(const coop::data_place::Env& env, const std::vector<std::wstring>& switchedOff);

// `env.stopAfter` is how many writes it lives for.
bool Bring(const coop::data_place::Env& env, const Found& found, std::wstring& failed);

}  // namespace coop::place_import
