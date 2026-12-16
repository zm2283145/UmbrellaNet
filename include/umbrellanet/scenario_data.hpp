// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "umbrellanet/types.hpp"
#include "umbrellanet/world_state.hpp"

#include <array>
#include <cstdint>
#include <string>

namespace umbrellanet {

// Maps 1-based lobby scenario ID (F1: 1..5, F2: 1..12) to engine scenario archive ID (r%03d).
std::uint16_t lobby_to_engine_scenario_id(GameTitle game, std::uint16_t lobby_scenario_id) noexcept;

// Looks up the English room name for (game, lobby_scenario_id, room_id); falls back to "Room <N>".
std::string lookup_scenario_room_name(GameTitle game,
                                      std::uint16_t lobby_scenario_id,
                                      std::uint16_t room_id);

// Simulates Item_LoadPlacesOnline / func_00565B10 (room_items.c / room_items_6_f2.c) for the given
// (game, lobby_scenario_id, difficulty 0..3, host Channel-6 rng_seed) and populates slots[1..255].
// Returns the number of populated ItemSlots (0 if the scenario/table is not found).
std::size_t populate_online_scenario_items(GameTitle game,
                                           std::uint16_t lobby_scenario_id,
                                           std::uint8_t difficulty,
                                           std::uint16_t rng_seed,
                                           std::array<RoomItemSlotState, 256>& slots) noexcept;

// Populates any unambiguous ItemSlots where all 4 variant tables (difficulty*4 .. difficulty*4+3)
// allocate the same ItemSlot index and ItemId before Channel 6 msg 0's rng_seed is observed.
std::size_t populate_unambiguous_difficulty_items(GameTitle game,
                                                  std::uint16_t lobby_scenario_id,
                                                  std::uint8_t difficulty,
                                                  std::array<RoomItemSlotState, 256>& slots) noexcept;

}  // namespace umbrellanet
