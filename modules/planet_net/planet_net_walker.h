/**************************************************************************/
/*  planet_net_walker.h                                                   */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#pragma once

// The player movement step, shared by server and client so that the client can predict its own player
// and the server can confirm it. Both run this exact code on the same inputs; it uses only IEEE
// arithmetic, PlanetDetMath and the planet field, all of which give the same bits on every machine
// (planet-demo docs/DETERMINISM.md). So whenever the server has the client's input for a tick, the two
// results are identical and there is nothing to correct. Keep it that way: no libm, no platform
// branches, no state that is not in WalkerState.

#include "core/math/planet_det_math.h"
#include "planet_bend.h"
#include "planet_net_body.h"
#include "planet_net_moves.h"
#include "planet_water.h"
#include "core/math/quaternion.h"
#include "core/math/transform_3d.h"
#include "core/math/vector2.h"
#include "core/math/vector3.h"
#include "core/templates/hash_set.h"
#include "core/templates/local_vector.h"
#include "core/variant/array.h"
#include "core/variant/dictionary.h"
#include "core/variant/variant.h"
#include "scene/resources/3d/planet_field_3d.h"
#include "servers/physics_3d/direct_states/physics_direct_space_state_3d.h"
#include "servers/physics_3d/physics_server_3d.h"

namespace PlanetNet {

enum WalkerMode : uint8_t {
	MODE_GROUND = 0,
	MODE_AIR = 1,
	MODE_CLIMB = 2,
	MODE_GLIDE = 3, // under the glider: a capped sink, steered
	MODE_SWIM = 4, // on the water's surface, its feet Walker::float_depth under it, up and down with the waves
	MODE_DIVE = 5, // under the water: swum wherever the camera looks
};

enum WalkerFlag : uint8_t {
	// Let go of a wall: slide down faces rather than grab them, until standing on walkable ground.
	FLAG_NO_GRAB = 1,
	// Out of stamina: no sprint, no glider, no holding a wall, until it has refilled completely.
	FLAG_EXHAUSTED = 2,
	// Never climbs: walls stop it, as an unclimbable face stops anyone (an NPC: docs/COMBAT.md, "The
	// bandit"). Kept, unlike the others: whoever makes the walker sets it.
	FLAG_NO_CLIMB = 4,
	// Crouched (sneaking): slower and quieter, on the ground only. Toggled by BUTTON_CROUCH; a sprint, a
	// jump, any move, or leaving the ground stands it up.
	FLAG_CROUCH = 8,
	// A DM's flight (planet-demo docs/SERVER_MESH.md, DM mode): through everything, no gravity, no stamina,
	// up and down by jump and let-go, never struck, never in anyone's way. Kept, like FLAG_NO_CLIMB: the
	// server sets it.
	FLAG_NOCLIP = 16,
	// A gun's round in the chamber: a press fires it. Set by a move's chamber_at (planet_net_moves.h).
	FLAG_CHAMBERED = 32,
	// The gun slung on the back, the hands free: drawn (ACTION_DRAW_GUN) before it aims or fires.
	FLAG_STOWED = 64,
	// Aboard a raft, at its oar: held still there, its stick the raft's (planet-demo docs/SWIMMING.md).
	FLAG_HELM = 128,
};

enum WalkerButton : uint16_t {
	BUTTON_JUMP = 1,
	BUTTON_SPRINT = 2,
	BUTTON_DROP = 4, // let go of a wall
	BUTTON_DODGE = 8,
	BUTTON_LIGHT = 16, // a light attack; again late in one, the next of the combo
	BUTTON_HEAVY = 32, // a heavy attack
	BUTTON_BLOCK = 64, // held: guard
	BUTTON_LOCK = 128, // held: face the way of `yaw` (a locked-on target) rather than the way it moves
	BUTTON_CROUCH = 256, // pressed: crouch, or stand up (FLAG_CROUCH)
	BUTTON_AIM = 512, // held, with a gun: aim (ACTION_AIM); a light press then fires
	BUTTON_RELOAD = 1024, // pressed, with a gun: reload it
	BUTTON_STOW = 2048, // pressed, with a gun: stow it on the back, or draw it
	BUTTON_USE = 4096, // pressed, aboard a raft by its oar: take it, or let it go
	BUTTON_TURN = 8192, // at a ship's helm: `aim` is how it is turned, about its own axes, not a place (helm_turn)
};

// What the walker is doing on top of its mode is a move: WalkerAction, in planet_net_moves.h.

struct WalkerInput {
	Vector2 move; // (right, forward), each in [-1, 1]
	float yaw = 0.f; // heading in radians from the walker's reference direction
	uint16_t buttons = 0; // WalkerButton bits held this tick
	// The ability slots held (bit k: slot k, 0..5), and where an aimed ability goes: an offset from the
	// walker's position (zero: straight ahead).
	uint8_t abilities = 0;
	Vector3 aim;
};

struct WalkerState {
	Vector3 position;
	Vector3 velocity;
	Quaternion rotation;
	// A tangent direction carried along with the walker, from which yaw is measured. It starts as local
	// north and is parallel-transported every step. Geographic north cannot be used: it does not exist
	// at the poles, and a walker heading "north" stopped dead on reaching one.
	Vector3 reference;
	uint8_t mode = MODE_GROUND;
	// The buttons held last tick, so that holding jump jumps once.
	uint16_t latch = 0;
	// Climbing: the outward normal of the face held, followed as it bends.
	Vector3 normal;
	uint8_t flags = 0; // WalkerFlag bits
	// Climbing: ticks left of a climb jump, a quick lunge along the face.
	uint8_t dash = 0;
	// Stamina, in whole units (Walker::stamina_max is a full bar): an integer count, so both ends hold
	// the same. Sprinting, climbing, a climb jump, a dodge and the glider spend it.
	uint16_t stamina = 1000;
	// Ticks before stamina starts to refill, counted down from the last time it was spent.
	uint8_t rest = 0;
	uint8_t action = ACTION_NONE; // the move (WalkerAction, planet_net_moves.h)
	uint8_t action_ticks = 0; // ticks into it
	// Where a move aimed at the ground lands (SHAPE_AREA), set when it starts.
	Vector3 aim;
	// The input buffer: a press that could not start its move yet (an Intent), kept for buffer_ticks
	// more ticks, and started on the first of them that allows it.
	uint8_t buffer = 0;
	uint8_t buffer_ticks = 0;
	// Poise (planet-demo docs/COMBAT_DESIGN.md section 3): what a hit's poise damage comes off. At 0 the
	// hit's reaction lands and it is full again; it refills after poise_rest ticks without a hit.
	uint16_t poise = 60;
	uint8_t poise_rest = 0;
	// Abilities (COMBAT_DESIGN.md section 4): focus, what they spend besides stamina; each slot's move and
	// the ticks before it may start it again; the ability buttons held last tick.
	uint16_t focus = 1000;
	uint8_t loadout[ABILITY_SLOTS] = { ACTION_EMBER, ACTION_GUST, ACTION_SLAM, 0, 0, 0 };
	uint16_t cooldown[ABILITY_SLOTS] = {};
	uint8_t ability_latch = 0;
	// What it carries (WeaponKind) and the rounds in it, the chambered one among them (FLAG_CHAMBERED).
	// Rounds besides are never short: a reload always fills it (planet-demo docs/SHOOTER.md -- the user: when to
	// shoot and when to reload, not ammunition, is the choice).
	uint8_t weapon = WEAPON_SWORD;
	uint8_t rounds = 0;
	// Settling (Gun::settle_ticks): how settled its aim is, and how settled it was when it last fired -- what the
	// server spreads that shot by.
	uint8_t settle = 0;
	uint8_t shot_settle = 0;
	// How rough the sea is here, in thousandths, going to `sea_to` a step a tick while it swims (at once while it
	// does not): the server says, from the weather, now and then. In the state, so the waves are the same to both.
	uint16_t sea = 0;
	uint16_t sea_to = 0;
	// Aboard something that floats (Walker::Deck), by its entity: 0, not. Then `berth` and `drift` are its place and
	// velocity in the deck's own frame, and `reference` is a direction in it: those are what a prediction must
	// equal. Its position, velocity and rotation, as the world has them, follow from where the deck is, which the
	// client knows less exactly than the server.
	uint64_t deck = 0;
	Vector3 berth;
	Vector3 drift;
};

// The walker's state on the wire beyond position and velocity, in one place for the server's writer
// and the client's reader (W and R: PlanetNet::Writer and Reader), so a new member cannot be written by
// one end and missed by the other. Doubles go whole: a prediction must match to the bit.
template <typename W>
inline void write_walk(W &w, const WalkerState &s) {
	w.f64(double(s.reference.x));
	w.f64(double(s.reference.y));
	w.f64(double(s.reference.z));
	w.u8(s.mode);
	w.u16(s.latch);
	w.f64(double(s.normal.x));
	w.f64(double(s.normal.y));
	w.f64(double(s.normal.z));
	w.u8(s.flags);
	w.u8(s.dash);
	w.u16(s.stamina);
	w.u8(s.rest);
	w.u8(s.action);
	w.u8(s.action_ticks);
	w.f64(double(s.aim.x));
	w.f64(double(s.aim.y));
	w.f64(double(s.aim.z));
	w.u8(s.buffer);
	w.u8(s.buffer_ticks);
	w.u16(s.poise);
	w.u8(s.poise_rest);
	w.u16(s.focus);
	for (int k = 0; k < ABILITY_SLOTS; ++k) {
		w.u8(s.loadout[k]);
		w.u16(s.cooldown[k]);
	}
	w.u8(s.ability_latch);
	w.u8(s.weapon);
	w.u8(s.rounds);
	w.u8(s.settle);
	w.u8(s.shot_settle);
	// Only what there is: this goes to a player in every snapshot, and out of the same budget as everyone near it.
	const bool wet = s.sea != 0 || s.sea_to != 0;
	w.u8((wet ? 1 : 0) | (s.deck != 0 ? 2 : 0));
	if (wet) {
		w.u16(s.sea);
		w.u16(s.sea_to);
	}
	if (s.deck != 0) {
		w.u64(s.deck);
		w.f64(double(s.berth.x));
		w.f64(double(s.berth.y));
		w.f64(double(s.berth.z));
		w.f64(double(s.drift.x));
		w.f64(double(s.drift.y));
		w.f64(double(s.drift.z));
	}
}

enum WalkLayout : uint8_t {
	WALK_DRY, // written before there was a sea to swim in (a store's, from an older build)
	WALK_WHOLE, // the sea's and the deck's always there (a store's, from the first build with them)
	WALK_NOW,
};

template <typename R>
inline void read_walk(R &r, WalkerState &s, WalkLayout p_layout = WALK_NOW) {
	s.reference.x = r.f64();
	s.reference.y = r.f64();
	s.reference.z = r.f64();
	s.mode = r.u8();
	s.latch = r.u16();
	s.normal.x = r.f64();
	s.normal.y = r.f64();
	s.normal.z = r.f64();
	s.flags = r.u8();
	s.dash = r.u8();
	s.stamina = r.u16();
	s.rest = r.u8();
	s.action = r.u8();
	s.action_ticks = r.u8();
	s.aim.x = r.f64();
	s.aim.y = r.f64();
	s.aim.z = r.f64();
	s.buffer = r.u8();
	s.buffer_ticks = r.u8();
	s.poise = r.u16();
	s.poise_rest = r.u8();
	s.focus = r.u16();
	for (int k = 0; k < ABILITY_SLOTS; ++k) {
		s.loadout[k] = r.u8();
		s.cooldown[k] = r.u16();
	}
	s.ability_latch = r.u8();
	s.weapon = r.u8();
	s.rounds = r.u8();
	s.settle = r.u8();
	s.shot_settle = r.u8();
	const uint8_t has = p_layout == WALK_NOW ? r.u8() : (p_layout == WALK_WHOLE ? 3 : 0);
	s.sea = (has & 1) ? r.u16() : uint16_t(0);
	s.sea_to = (has & 1) ? r.u16() : uint16_t(0);
	s.deck = (has & 2) ? r.u64() : 0;
	if (s.deck != 0) {
		s.berth.x = r.f64();
		s.berth.y = r.f64();
		s.berth.z = r.f64();
		s.drift.x = r.f64();
		s.drift.y = r.f64();
		s.drift.z = r.f64();
	}
}

// An aim word (Walker::aim_word) for scripts: {pitch (radians; NAN, not aiming), glint 0..1}.
inline Dictionary aim_info(uint16_t p_word) {
	Dictionary d;
	const uint32_t p = p_word >> 8;
	d["pitch"] = p == 0 ? double(NAN) : (double(p) - 1.0) / 254.0 * Math::PI - Math::PI * 0.5;
	d["glint"] = double(p_word & 255u) / 255.0;
	return d;
}

// The combat part of a walker state, for scripts (PlanetCharacter, PlanetNetClient).
inline Dictionary combat_of(const WalkerState &p_state) {
	Dictionary d;
	d["poise"] = int(p_state.poise);
	d["focus"] = int(p_state.focus);
	Array loadout;
	Array cooldowns;
	for (int k = 0; k < ABILITY_SLOTS; ++k) {
		loadout.push_back(int(p_state.loadout[k]));
		cooldowns.push_back(int(p_state.cooldown[k]));
	}
	d["loadout"] = loadout;
	d["cooldowns"] = cooldowns;
	d["aim"] = p_state.aim;
	d["weapon"] = int(p_state.weapon);
	d["rounds"] = int(p_state.rounds);
	d["chambered"] = (p_state.flags & FLAG_CHAMBERED) != 0;
	d["settle"] = int(p_state.settle);
	d["stowed"] = (p_state.flags & FLAG_STOWED) != 0;
	d["deck"] = int64_t(p_state.deck);
	d["helm"] = (p_state.flags & FLAG_HELM) != 0;
	d["sea"] = double(p_state.sea) / 1000.0;
	return d;
}

// Whether two walker states are the same to the bit: everything a step reads. What a prediction must
// equal (planet_net_client.cpp).
// Aboard, in the deck's frame.
inline bool same_walk(const WalkerState &a, const WalkerState &b) {
	if (a.deck != b.deck || (a.deck != 0 ? (a.berth != b.berth || a.drift != b.drift) : (a.position != b.position || a.velocity != b.velocity || a.aim != b.aim))) {
		return false;
	}
	return a.reference == b.reference && a.sea == b.sea && a.sea_to == b.sea_to &&
			a.mode == b.mode && a.normal == b.normal && a.flags == b.flags && a.dash == b.dash &&
			a.stamina == b.stamina && a.rest == b.rest && a.action == b.action && a.action_ticks == b.action_ticks &&
			a.buffer == b.buffer && a.buffer_ticks == b.buffer_ticks && a.poise == b.poise &&
			a.poise_rest == b.poise_rest && a.focus == b.focus && a.ability_latch == b.ability_latch &&
			a.weapon == b.weapon && a.rounds == b.rounds && a.settle == b.settle && a.shot_settle == b.shot_settle &&
			std::memcmp(a.loadout, b.loadout, sizeof(a.loadout)) == 0 && std::memcmp(a.cooldown, b.cooldown, sizeof(a.cooldown)) == 0;
}

// What the body is doing, for drawing it on other machines: the mode in the low four bits, the move in
// the eight above them, crouched in bit 12 (POSE_CROUCH); bits 13-14 an NPC's awareness, set by the server
// (POSE_AWARE_SHIFT: 0 unaware, 1 suspicious, 2 alerted). Replicated with every entity (EntityState::pose).
constexpr uint16_t POSE_CROUCH = 1u << 12;
// A DM in flight (FLAG_NOCLIP): drawn as one, and nobody's body to bump into.
constexpr uint16_t POSE_NOCLIP = 1u << 15;
// Aboard something that floats: with the mode, which needs only three of its four bits.
constexpr uint16_t POSE_ABOARD = 1u << 3;
constexpr int POSE_AWARE_SHIFT = 13;
// A walker carried from one zone's frame into the next's by a rigid transform (planet-demo
// docs/SYSTEM_WORLD.md, "Zone moves"): its place and its aimed point moved, every direction it keeps turned.
// `p_with_deck`: what it stands on goes with it (planet-demo docs/SHIPS.md), and its place there is the same.
inline WalkerState carry_state(const WalkerState &p_state, const Transform3D &p_carry, bool p_with_deck = false) {
	const Basis turn = p_carry.basis.orthonormalized();
	WalkerState s = p_state;
	const Vector3 aboard_reference = s.reference;
	if (s.deck != 0 && !p_with_deck) {
		// What it stood on stays in the zone it left.
		s.reference = Vector3(); // a fresh one (transport)
		s.deck = 0;
		s.flags &= ~FLAG_HELM;
	}
	s.position = p_carry.xform(s.position);
	s.velocity = turn.xform(s.velocity);
	s.rotation = (turn.get_quaternion() * s.rotation).normalized();
	s.reference = s.deck != 0 ? aboard_reference : turn.xform(s.reference); // aboard, the deck's own
	s.normal = s.deck != 0 ? s.normal : turn.xform(s.normal);
	if (s.aim != Vector3()) {
		s.aim = p_carry.xform(s.aim);
	}
	return s;
}

// An input chosen in one zone's frame, for a walker carried into the next's: its aim (an offset -- a DM's
// flight, an ability's target) turned with it. Moving and yaw are the walker's own, and need nothing.
inline WalkerInput carry_input(const WalkerInput &p_input, const Basis &p_turn) {
	WalkerInput in = p_input;
	if (!(in.buttons & BUTTON_TURN)) {
		in.aim = p_turn.xform(in.aim); // a ship's own axes went over with it
	}
	return in;
}

inline uint16_t pose_of(const WalkerState &p_state) {
	return uint16_t((p_state.mode & 7u) | (p_state.deck != 0 ? POSE_ABOARD : 0u) | (uint16_t(p_state.action) << 4) | ((p_state.flags & FLAG_CROUCH) ? POSE_CROUCH : 0u) |
			((p_state.flags & FLAG_NOCLIP) ? POSE_NOCLIP : 0u));
}
inline uint8_t pose_action(uint16_t p_pose) { return uint8_t((p_pose >> 4) & 0xFFu); }

// planet-demo docs/CHARACTER.md. Six modes: on the ground, in the air, climbing, gliding, and (docs/SWIMMING.md)
// swimming and under water.
//
// The walker knows the world only through ray casts: the first surface met going from one point to
// another. Rays work against every kind of ground -- convex colliders, trimeshes (which have no inside),
// the planet's own collider, and the analytic planet below -- so the same walker climbs a planet, a box
// level made of StaticBody3Ds, or the inside of a hollow sphere. Two sources, either or both, nearest hit
// wins:
//
//  - the physics space (`space`): any colliders, filtered by `collision_mask`, less `exclude` (the
//    player's own body). Not yet on the network: the headless server has no physics world, so online
//    play uses only the analytic ground on both ends, which agree to the bit.
//  - the analytic ground: the planet's field below f, less dug-out spheres, plus shells (a ball, a
//    hollow sphere). Exact and cheap, and what the server and clients share.
//
// Down is toward `gravity_centre` (a planet), or along `uniform_down` when that is set (a level).
struct Walker {
	// Breath of the Wild's (planet-demo docs/CHARACTER.md): a run of 5.5 m/s, a sprint of 8, climbing
	// at 0.7 -- unboosted.
	double speed = 5.5;
	double sprint_speed = 8.0;
	// Crouched: a sneak, 2 m/s (the crouch walk's own pace, as BotW's sneak is about a walk's).
	double crouch_speed = 2.0;
	double fly_speed = 30.0; // a DM's flight (FLAG_NOCLIP), m/s
	// A blow in the back: a weapon's blow from within back_arc degrees of straight behind its target lands
	// back_multiplier times its damage and knocks it down, whatever its poise or armour -- positional, as
	// Dark Souls' backstab is, not by whether the target noticed (which no one can judge of a player in
	// PvP). A guard faces forward only, so it does not cover the back.
	double back_multiplier = 3.0;
	double back_arc = 50.0;
	double climb_speed = 0.7;
	double jump_speed = 7.0;
	double gravity = 20.0;
	double air_accel = 6.0;
	// A climb jump: a wind-up of dash_windup ticks holding still -- the body loading, as a climber's
	// does before a dyno -- then dash_ticks at dash_speed along the face (1.8 m in 0.3 s).
	double dash_speed = 6.0;
	uint8_t dash_ticks = 9;
	uint8_t dash_windup = 4;
	// The walk limit as rise over run: tan(45).
	double walk_slope = 1.0;
	// How high a step is walked up rather than climbed, and how far in front of the feet the body
	// meets a wall.
	double step_height = 0.45;
	double body_radius = 0.3;
	// Stand-in for climbable materials and objects: false makes nothing climbable.
	bool can_climb = true;

	// Movement feel (planet-demo docs/CHARACTER.md, milestone 4). On the ground the velocity eases
	// toward the stick's instead of taking it in one tick: quick enough to feel direct, slow enough to
	// have weight -- 0 to a run in an eighth of a second, a stop in a twelfth.
	double ground_accel = 40.0; // m/s^2 toward the wished velocity
	double ground_brake = 60.0; // m/s^2 when the stick is let go or turned against the way it goes

	// Stamina, per tick at 30 Hz. A full bar: 8 s of sprint, 11 s climbing, 33 s under the glider.
	uint16_t stamina_max = 1000;
	uint16_t sprint_cost = 4;
	uint16_t climb_cost = 3; // moving on a wall; holding still costs nothing, as in BotW
	uint16_t climb_jump_cost = 120;
	uint16_t glide_cost = 1;
	uint16_t stamina_regen = 12; // once rested: empty to full in under 3 s
	uint8_t stamina_rest_ticks = 30; // a second after spending before it refills

	// The glider: opened by jump in the air once past the top of a jump; a capped sink, steered.
	double glide_sink = 2.2; // m/s down at most
	double glide_brake = 25.0; // m/s^2 slowing a faster fall to the sink
	double glide_speed = 9.0; // horizontal, at full stick
	double glide_accel = 5.0;
	double glide_open_rise = 2.0; // rising faster than this, jump does not open it

	// Combat (planet-demo docs/COMBAT.md, COMBAT_DESIGN.md): every attack, ability, dodge and hit
	// reaction is a row of the move table (planet_net_moves.h), played by _run_move.
	double block_arc = 100.0; // degrees either side of the facing the guard covers
	double recoil_brake = 10.0; // m/s^2 slowing a knock-back
	// How many ticks a press waits for a move to allow it (a cancel window opening, a reaction ending).
	// 0: a press that cannot start at once is dropped.
	uint8_t buffer_ticks = 9;
	// Poise: a light's poise damage is 35 and a heavy's 70, so the second light in a row breaks it and a
	// heavy always does, unless armour takes some off. It refills after 2 s without a hit, in 1 s.
	uint16_t poise_max = 60;
	uint8_t poise_rest_ticks = 60;
	uint16_t poise_regen = 2;
	// Focus: a full bar 1000, back from empty in a little over 8 s.
	uint16_t focus_max = 1000;
	uint16_t focus_regen = 4;
	// An aimed ability with no aim lands this far ahead (or at its range, if shorter).
	double aim_ahead = 6.0;
	// Line of sight (sees()). An aimed ability is cast only where the caster sees the area it makes: from
	// its eye, eye_height over its feet, to cast_lift over the point -- not the ground itself, so a ledge's
	// top seen from below can be thrown onto, and a wall's far side cannot. A blow lands only on a body
	// whose middle, body_middle over its feet, is in sight of where the blow comes from -- an area's point,
	// aim_lift up, or the attacker's own middle.
	double eye_height = 1.5;
	double cast_lift = 1.0;
	double aim_lift = 0.3;
	double body_middle = 0.9;
	// How near its end a sight line may meet something and still see: the line to a point just over the
	// ground skims it, and a bump just short of the point is no wall.
	double sight_slack = 0.75;
	// Guns (planet-demo docs/SHOOTER.md). The muzzle, where a shot starts: over the feet and out to the right
	// of the way the body faces, at the shoulder a rifle is held to.
	double muzzle_height = 1.45;
	double muzzle_side = 0.22;
	// The bend (planet_bend.h): a shot runs straight as the planet is drawn flattened round its muzzle --
	// onto `bend_ground_radius` from the true `bend_radius`, wholly below `bend_fade_start` over the sea
	// (`bend_sea_radius` from the centre), not at all above `bend_fade_end` -- the game's own flattening
	// (gpu_world._drive_flatten). bend_ground_radius 0: shots straight, as in a level or on a large planet.
	double bend_ground_radius = 0.0;
	double bend_radius = 0.0;
	double bend_sea_radius = 0.0;
	double bend_fade_start = 40.0;
	double bend_fade_end = 900.0;
	// And heights drawn pressed down for an eye over `bend_relief_start`, to nothing at `bend_relief_end` (the same: never).
	double bend_relief_start = 0.0;
	double bend_relief_end = 0.0;
	// A ship this far over the ground is drawn where it truly is once the flattening is gone; the one a shooter is aboard
	// always is (planet-demo system/planet_game.gd _aloft).
	static constexpr double ALOFT_M = 60.0;
	// A point aimed at this near a ship is on it, or on somebody standing there.
	static constexpr double ON_SHIP = 2.0;
	// A shot's path is cast in chords this long: they sag from the bent path by step^2/8 times the
	// difference in curvature, 2 mm on a 5 km planet.
	static constexpr double SHOT_STEP = 8.0;
	// A turn sharper than this a tick (5 degrees: 150 a second) halves an aim's settle.
	static constexpr double SETTLE_TURN_COS = 0.9961946980917455;
	// Hit zones (Walker::shot_body): a head ball and a body capsule over the feet, lowered to LOW_ZONES of
	// their height crouched or rolling.
	static constexpr double HEAD_HEIGHT = 1.62;
	static constexpr double HEAD_RADIUS = 0.15;
	static constexpr double TRUNK_FROM = 0.2;
	static constexpr double TRUNK_TO = 1.3;
	static constexpr double TRUNK_RADIUS = 0.27;
	static constexpr double LOW_ZONES = 0.6;

	// The sea (planet_water.h; planet-demo docs/SWIMMING.md). Heights are the feet's: the body floats with them
	// float_depth under the surface, wades until the water is swim_enter over them, and stands again where it is
	// less than swim_leave deep -- apart, so a ripple does not have it in and out of the water.
	PlanetWater water;
	double float_depth = 1.32;
	double swim_enter = 1.45;
	double swim_leave = 1.1;
	double wade_from = 0.35; // water over the feet from which wading slows, to wade_slowest at swim_enter
	double wade_slowest = 0.45;
	double swim_speed = 2.8;
	double swim_sprint = 4.4;
	double swim_accel = 7.0;
	uint16_t swim_cost = 3; // a tick, swimming fast
	// The surface's spring: how hard the water bears a body toward where it floats, and how it damps it there.
	double swim_buoyancy = 14.0; // 1/s^2
	double swim_damping = 7.5; // 1/s
	double swim_lift_most = 32.0; // m/s^2: a fall from high goes deep
	double swim_rise_most = 4.0; // m/s, up, faster than the water
	double dive_speed = 3.4;
	double dive_sprint = 5.2;
	double dive_accel = 9.0;
	double dive_rise = 0.12; // m/s, let be
	double dive_room = 2.3; // m of water it takes to dive
	uint8_t dive_ticks = 18; // of going straight down, as it dives
	double flow_most = 1.1; // m/s the sea carries anything at, at the most
	double flow_depth = 5.0; // m down at which it carries a third as fast
	uint8_t gun_away_ticks = 24; // of swimming on, not aiming, before the gun goes on the back
	static constexpr double SEA_REACH = 16.0; // m over the sea's rest no wave comes to
	static constexpr double SWIM_CENTRE = 1.0; // the body's middle over its feet, swimming
	static constexpr double SWIM_RADIUS = 0.42;

	// What floats and can be stood on (planet_float.h), near this walker: set before each step, as body_feet is. A
	// flat deck, `half_x` by `half_z` about the frame's origin, -z the way it goes.
	struct Deck {
		uint64_t id = 0;
		Transform3D xf; // the deck's frame, in the world's
		Vector3 velocity; // m/s
		double half_x = 1.0;
		double half_z = 1.0;
		bool taken = false; // someone else is at its oar
		Vector3 helm; // where its oar, its wheel, is worked from
		// A ship (planet-demo docs/SHIPS.md): its floors and walls are a physics space of its own, in its frame.
		RID space;
		uint32_t mask = UINT32_MAX;
		AABB bounds; // of all that is solid of it
		Transform3D was; // its frame a tick ago
		bool ship() const { return space.is_valid(); }
	};
	// `r_deck` a tick ago, going as it goes now. `p_turning` rad/s about the world's axes.
	static void deck_was(Deck &r_deck, const Vector3 &p_turning, double p_dt) {
		const double rate = p_turning.length();
		const Basis back = rate > 1e-9 ? Basis(p_turning / rate, -rate * p_dt) : Basis();
		r_deck.was = Transform3D(back * r_deck.xf.basis, r_deck.xf.origin - r_deck.velocity * p_dt);
	}
	LocalVector<Deck> decks;
	const Deck *deck_of(uint64_t p_id) const {
		for (uint32_t i = 0; i < decks.size(); ++i) {
			if (decks[i].id == p_id) {
				return &decks[i];
			}
		}
		return nullptr;
	}
	// This walker is a deck's own (_aboard): the floor under it a box, one deep, its top's middle the origin.
	bool on_box = false;
	double box_x = 0.0;
	double box_z = 0.0;
	static constexpr double HELM_REACH = 1.8; // m from the oar it is taken from
	static constexpr double BOARD_FROM_WATER = 2.0; // m over the feet a deck is climbed onto, swimming
	static constexpr double BOARD_FROM_LAND = 1.1; // and wading or on a shore
	static constexpr double DECK_ROOM = 2.5; // m past a ship's bounds a jump inside its frame may go
	// It slides along a wall it walks into, rather than being stopped by it: aboard, where nothing is climbed.
	bool slides = false;

	// Down.
	Vector3 gravity_centre;
	Vector3 uniform_down; // zero: toward gravity_centre

	// The analytic ground.
	bool use_terrain = true; // the planet's field below f
	double radius = 150000.0; // the planet when there is no field
	Ref<PlanetField3D> field;
	// Dug-out spheres, planet space (planet-demo docs/DIGGING.md). Both ends must hold the same list
	// for predictions to match.
	LocalVector<Vector3> carve_centres;
	LocalVector<double> carve_radii;
	// Other bodies -- players, a training dummy -- that this walker cannot walk through: where each
	// stands (its feet) and its radius, set before each step by whoever steps it (the server from its
	// entities, a client from the newest it has of them, a game offline from its own). An upright
	// cylinder BODY_HEIGHT tall round each.
	LocalVector<Vector3> body_feet;
	LocalVector<double> body_radii;
	// An animal's (BodyShape) lies along the ground: half its length, the way it faces -- none for a person's -- and how tall it is.
	LocalVector<Vector3> body_along;
	LocalVector<double> body_tall;
	// For each, what it stands on that moves (0: nothing) and its place there, by which one aboard the same meets it:
	// where that is in the world is the deck's business (add_body).
	LocalVector<uint64_t> body_decks;
	LocalVector<Vector3> body_berths;
	void clear_bodies() {
		body_feet.clear();
		body_radii.clear();
		body_along.clear();
		body_tall.clear();
		body_decks.clear();
		body_berths.clear();
	}
	// After the decks are set. `p_feet` its place in the world, for one whose deck is not here.
	void add_body(const Vector3 &p_feet, double p_radius, uint64_t p_deck = 0, const Vector3 &p_berth = Vector3(), const Vector3 &p_along = Vector3(), double p_tall = BODY_HEIGHT) {
		const Deck *d = p_deck != 0 ? deck_of(p_deck) : nullptr;
		body_feet.push_back(d != nullptr ? d->xf.xform(p_berth) : p_feet);
		body_radii.push_back(p_radius);
		body_along.push_back(p_along);
		body_tall.push_back(p_tall);
		body_decks.push_back(d != nullptr ? p_deck : 0);
		body_berths.push_back(p_berth);
	}
	static constexpr double BODY_HEIGHT = 1.8;
	static constexpr double CLIMB_STEP = 0.3; // m: what stands out of a face no more than this, a climber steps onto
	static constexpr double UNDERSIDE_WALL_REACH = 0.6; // a wall this near behind, on an underside, is the one climbed
	// ... and that wall stands near upright (its normal this level): an inside corner, not the next facet
	// of a curve -- inside a hollow sphere the ceiling's own facets turned a climber back down.
	static constexpr double UNDERSIDE_WALL_LEVEL = 0.3;
	static constexpr double BODY_SEPARATE = 2.0; // m/s at most, pushing apart bodies that overlap
	// Shells: solid between an inner and an outer radius about a centre. Inner 0 is a ball. Not cut by
	// carves.
	LocalVector<Vector3> shell_centres;
	LocalVector<double> shell_inner;
	LocalVector<double> shell_outer;

	// The physics space.
	RID space;
	uint32_t collision_mask = UINT32_MAX;
	HashSet<RID> exclude;

	// cos(45) and cos(35): the walk limit and the climb's exit, as the vertical part of a normal.
	static constexpr double COS_WALK = 0.7071067811865476;
	static constexpr double COS_CLIMB_EXIT = 0.8191520442889918;

	Vector3 up_at(const Vector3 &p_point) const {
		if (uniform_down.length_squared() > 0.0) {
			return -uniform_down.normalized();
		}
		const Vector3 d = p_point - gravity_centre;
		return d.length_squared() > 0.0 ? d.normalized() : Vector3(0, 1, 0);
	}

	double field_radius(const Vector3 &p_dir) const {
		return field.is_valid() ? double(field->eval_radius(p_dir)) : radius;
	}

	// The bed under a place, the ice that floats over it left out (planet-demo docs/SEA_ICE.md).
	double bed_radius(const Vector3 &p_dir) const {
		return field.is_valid() ? double(field->eval_ground(p_dir)) : radius;
	}

	// The ground as a height along a direction from the planet's centre: f, then, while that point lies
	// inside a carve, the lower point where the radial line leaves the carve's sphere. Not what the
	// walker stands on (see cast()), but what the navigator and the deer do, and the camera's guess.
	double ground_radius(const Vector3 &p_dir) const {
		double r = field_radius(p_dir);
		for (int pass = 0; pass < 16 && !carve_centres.is_empty(); ++pass) {
			bool moved = false;
			for (uint32_t i = 0; i < carve_centres.size(); ++i) {
				const Vector3 &c = carve_centres[i];
				const double rc = carve_radii[i];
				const Vector3 d = p_dir * r - c;
				if (d.length_squared() >= rc * rc) {
					continue;
				}
				// |dir * t - c| = rc: t = (dir . c) -/+ sqrt((dir . c)^2 - |c|^2 + rc^2). The lower root.
				const double b = p_dir.dot(c);
				const double disc = b * b - c.length_squared() + rc * rc;
				if (disc <= 0.0) {
					continue;
				}
				const double t = b - Math::sqrt(disc);
				if (t < r) {
					r = t;
					moved = true;
				}
			}
			if (!moved) {
				break;
			}
		}
		return r;
	}

	// The ground for what is `p_r` from the middle: ground_radius, but under a floating slab the bed, the slab's underside in `r_lid`.
	double ground_under(const Vector3 &p_dir, double p_r, double &r_lid) const {
		r_lid = 1e30;
		if (field.is_valid()) {
			const Vector2 ice = field->floe_at(p_dir);
			if (ice != Vector2() && p_r < (ice.x + ice.y) * 0.5) {
				r_lid = ice.x;
				return bed_radius(p_dir);
			}
		}
		return ground_radius(p_dir);
	}

	Vector3 surface_point(const Vector3 &p_direction) const {
		const Vector3 dir = p_direction.normalized();
		return dir * ground_radius(dir);
	}

	// The analytic solid: ground below f not dug out, or any shell.
	bool inside(const Vector3 &p_point) const {
		if (on_box && p_point.y <= 0.0 && p_point.y >= -1.0 && Math::abs(p_point.x) <= box_x && Math::abs(p_point.z) <= box_z) {
			return true;
		}
		for (uint32_t i = 0; i < shell_centres.size(); ++i) {
			const double d2 = (p_point - shell_centres[i]).length_squared();
			if (d2 <= shell_outer[i] * shell_outer[i] && d2 >= shell_inner[i] * shell_inner[i]) {
				return true;
			}
		}
		if (!use_terrain) {
			return false;
		}
		const double r = p_point.length();
		if (field.is_valid() ? !field->solid_at(p_point / MAX(r, 1e-9), r) : r > radius) {
			return false;
		}
		for (uint32_t i = 0; i < carve_centres.size(); ++i) {
			if ((p_point - carve_centres[i]).length_squared() < carve_radii[i] * carve_radii[i]) {
				return false;
			}
		}
		return true;
	}

	bool has_analytic() const {
		return use_terrain || on_box || !shell_centres.is_empty();
	}

	// The analytic solid's surface between a point outside it and one inside, to a fraction of a
	// millimetre. Returns the outside end of the final interval, so the result is never inside.
	Vector3 boundary(const Vector3 &p_out, const Vector3 &p_in) const {
		Vector3 o = p_out;
		Vector3 i = p_in;
		for (int k = 0; k < 12; ++k) {
			const Vector3 mid = (o + i) * 0.5;
			if (inside(mid)) {
				i = mid;
			} else {
				o = mid;
			}
		}
		return o;
	}

	// A point on the analytic ground, put exactly on the terrain when that is what it is on: the height
	// the renderer and collider show, to the bit, rather than a bisection's sub-millimetre near it.
	Vector3 settle(const Vector3 &p_on) const {
		if (!use_terrain) {
			return p_on;
		}
		const Vector3 dir = p_on.normalized();
		const Vector3 exact = dir * field_radius(dir);
		// The exact point can round to either side of the solid's own test, so ask instead whether the
		// surface crosses the radial line within 2 mm of it.
		if ((exact - p_on).length_squared() < 1e-4 && !inside(exact + dir * 0.002) && inside(exact - dir * 0.002)) {
			return exact;
		}
		return p_on;
	}

	// Whether all of the way from a to b is over the highest the terrain can be (the field's own bound, a metre to spare): there is
	// nothing analytic to meet there. A crosshair's line from a ship's deck is 190 chords at 32 looks at the field each, 12 ms a tick
	// of them two kilometres over the highest peak.
	bool over_all_ground(const Vector3 &p_from, const Vector3 &p_to) const {
		if (!use_terrain || on_box || !shell_centres.is_empty()) {
			return false;
		}
		const double top = (field.is_valid() ? double(field->get_max_radius()) : radius) + 1.0;
		const Vector3 way = p_to - p_from;
		const double length2 = way.length_squared();
		const double nearest = length2 > 0.0 ? CLAMP(-p_from.dot(way) / length2, 0.0, 1.0) : 0.0;
		return (p_from + way * nearest).length_squared() > top * top;
	}

	// The first analytic surface from a (outside) toward b: marched, then bisected. The march step is a
	// sixteenth of the way, between 5 cm and 50 cm, so short probes find thin shells from their near side
	// and long casts stay affordable. False if a starts inside.
	bool analytic_cast(const Vector3 &p_from, const Vector3 &p_to, Vector3 &r_on) const {
		if (!has_analytic() || over_all_ground(p_from, p_to) || inside(p_from)) {
			return false;
		}
		const double length = (p_to - p_from).length();
		const double stride = CLAMP(length / 16.0, 0.05, 0.5);
		const int steps = MAX(1, int(Math::ceil(length / stride)));
		Vector3 prev = p_from;
		for (int k = 1; k <= steps; ++k) {
			const Vector3 q = p_from + (p_to - p_from) * (double(k) / steps);
			if (inside(q)) {
				r_on = settle(boundary(prev, q));
				return true;
			}
			prev = q;
		}
		return false;
	}

	bool physics_cast(const Vector3 &p_from, const Vector3 &p_to, Vector3 &r_on, Vector3 *r_normal = nullptr) const {
		return space_cast(space, collision_mask, exclude, p_from, p_to, r_on, r_normal);
	}

	static bool space_cast(const RID &p_space, uint32_t p_mask, const HashSet<RID> &p_exclude, const Vector3 &p_from, const Vector3 &p_to, Vector3 &r_on, Vector3 *r_normal = nullptr) {
		if (!p_space.is_valid() || PhysicsServer3D::get_singleton() == nullptr) {
			return false;
		}
		PhysicsDirectSpaceState3D *state = PhysicsServer3D::get_singleton()->space_get_direct_state(p_space);
		if (state == nullptr) {
			return false;
		}
		PS3DT::RayParameters params;
		params.exclude = p_exclude;
		params.collision_mask = p_mask;
		params.hit_from_inside = false;
		params.hit_back_faces = true;
		PS3DT::RayResult result;
		// A ray exactly along an edge between a trimesh's triangles can slip through between them -- a
		// walker heading straight down a sphere's meridian fell out of it. A miss is tried again nudged
		// 2 mm to either side before it is believed.
		const Vector3 d = p_to - p_from;
		Vector3 side_a;
		Vector3 side_b;
		tangents(d.length_squared() > 0.0 ? d.normalized() : Vector3(0, 1, 0), Vector3(0.267, 0.534, 0.802), side_a, side_b);
		const Vector3 nudges[3] = { Vector3(), side_a * 0.002, side_b * -0.002 };
		for (int k = 0; k < 3; ++k) {
			params.from = p_from + nudges[k];
			params.to = p_to + nudges[k];
			if (state->intersect_ray(params, result)) {
				r_on = result.position - nudges[k];
				if (r_normal != nullptr) {
					// The face as seen by the ray: a trimesh's back face reports the front's normal.
					*r_normal = result.normal.dot(d) > 0.0 ? -result.normal : result.normal;
				}
				return true;
			}
		}
		return false;
	}

	// The nearest ship's floor or wall met going from a to b, the ray taken into each one's frame.
	bool ship_cast(const Vector3 &p_from, const Vector3 &p_to, Vector3 &r_on, Vector3 *r_normal = nullptr) const {
		bool met = false;
		double best = 0.0;
		for (uint32_t i = 0; i < decks.size(); ++i) {
			const Deck &d = decks[i];
			if (!d.ship()) {
				continue;
			}
			const Vector3 a = d.xf.xform_inv(p_from);
			const Vector3 b = d.xf.xform_inv(p_to);
			const AABB box = d.bounds.grow(0.1);
			if (!box.has_point(a) && !box.has_point(b) && !box.intersects_segment(a, b)) {
				continue;
			}
			Vector3 on;
			Vector3 n;
			if (!space_cast(d.space, d.mask, HashSet<RID>(), a, b, on, &n)) {
				continue;
			}
			const double far = on.distance_squared_to(a);
			if (!met || far < best) {
				met = true;
				best = far;
				r_on = d.xf.xform(on);
				if (r_normal != nullptr) {
					*r_normal = d.xf.basis.xform(n);
				}
			}
		}
		return met;
	}

	// Whether a point is on a ship's floor or wall, to a few centimetres.
	bool on_ship(const Vector3 &p_point) const {
		for (uint32_t i = 0; i < decks.size(); ++i) {
			const Deck &d = decks[i];
			if (!d.ship()) {
				continue;
			}
			const Vector3 at = d.xf.xform_inv(p_point);
			if (!d.bounds.grow(0.1).has_point(at)) {
				continue;
			}
			for (int k = 0; k < 6; ++k) {
				Vector3 way;
				way[k / 2] = (k & 1) ? -0.04 : 0.04;
				Vector3 on;
				if (space_cast(d.space, d.mask, HashSet<RID>(), at + way, at - way, on)) {
					return true;
				}
			}
		}
		return false;
	}

	// (tangents() is below; the compiler sees the whole struct.)
	// The first surface met going from a to b: the nearer of the analytic ground, the colliders and the ships.
	// r_normal, if asked for, is the face's own normal where a collider was hit, and zero where the
	// analytic ground was (which has none to hand; see surface_normal()).
	bool cast(const Vector3 &p_from, const Vector3 &p_to, Vector3 &r_on, Vector3 *r_normal = nullptr) const {
		Vector3 a;
		Vector3 b;
		Vector3 nb;
		const bool ha = analytic_cast(p_from, p_to, a);
		bool hb = physics_cast(p_from, p_to, b, &nb);
		if (!decks.is_empty()) {
			Vector3 c;
			Vector3 nc;
			if (ship_cast(p_from, p_to, c, &nc) && (!hb || c.distance_squared_to(p_from) < b.distance_squared_to(p_from))) {
				hb = true;
				b = c;
				nb = nc;
			}
		}
		const bool use_b = hb && (!ha || b.distance_squared_to(p_from) < a.distance_squared_to(p_from));
		if (use_b) {
			r_on = b;
		} else if (ha) {
			r_on = a;
		}
		if (r_normal != nullptr) {
			*r_normal = use_b ? nb : Vector3();
		}
		return ha || hb;
	}

	// Whether nothing stands between two points -- the analytic ground, a collider -- but within `p_slack`
	// of the second: a body's own collider, the ground just under a point lifted off it.
	bool sees(const Vector3 &p_from, const Vector3 &p_to, double p_slack = 0.0) const {
		Vector3 hit;
		if (!cast(p_from, p_to, hit)) {
			return true;
		}
		return hit.distance_to(p_to) <= p_slack;
	}

	// Whether a point is inside something solid: the analytic ground, or a collider on the walker's layers
	// (a trimesh, having no inside, never is).
	bool solid_at(const Vector3 &p_point) const {
		if (inside(p_point)) {
			return true;
		}
		if (!space.is_valid() || PhysicsServer3D::get_singleton() == nullptr) {
			return false;
		}
		PhysicsDirectSpaceState3D *state = PhysicsServer3D::get_singleton()->space_get_direct_state(space);
		if (state == nullptr) {
			return false;
		}
		PS3DT::PointParameters params;
		params.position = p_point;
		params.exclude = exclude;
		params.collision_mask = collision_mask;
		PS3DT::ShapeResult result;
		return state->intersect_point(params, &result, 1) != 0;
	}

	// Whether a caster standing at `p_feet` sees `p_point` to cast an aimed ability at: from its eye to just
	// over the point, and that point, drawn back toward the eye a little, not inside anything -- the line's
	// slack would otherwise see a point just inside a wall's face, and cast through to its far side.
	bool can_cast_from(const Vector3 &p_feet, const Vector3 &p_point) const {
		const Vector3 eye = p_feet + up_at(p_feet) * eye_height;
		const Vector3 to = p_point + up_at(p_point) * cast_lift;
		const Vector3 back = eye - to;
		if (solid_at(back.length() > 0.15 ? to + back.normalized() * 0.15 : to)) {
			return false;
		}
		return sees(eye, to, sight_slack);
	}

	// Whether the ground at a point can be climbed. Materials and objects that cannot will answer here.
	bool climbable(const Vector3 &p_point) const {
		return can_climb && !on_ship(p_point);
	}

	// Local north, or any tangent where north is undefined. Only used to start a reference.
	static Vector3 local_north(const Vector3 &p_up) {
		Vector3 north = Vector3(0, 1, 0) - p_up * p_up.y;
		if (north.length_squared() < 1e-12) {
			north = Vector3(0, 0, -1) - p_up * p_up.z;
		}
		return north.normalized();
	}

	// The reference moved into the tangent plane at p_up, or a fresh one if there is none.
	static Vector3 transport(const Vector3 &p_reference, const Vector3 &p_up) {
		const Vector3 projected = p_reference - p_up * p_reference.dot(p_up);
		if (projected.length_squared() < 1e-12) {
			return local_north(p_up);
		}
		return projected.normalized();
	}

	// Rise over run from a to b: positive uphill.
	static double slope_between(const Vector3 &p_a, const Vector3 &p_b, const Vector3 &p_up) {
		const Vector3 d = p_b - p_a;
		const double rise = d.dot(p_up);
		const double run = (d - p_up * rise).length();
		if (run > 1e-9) {
			return rise / run;
		}
		return rise > 0.0 ? 1e9 : (rise < 0.0 ? -1e9 : 0.0);
	}

	// Sticks a point to the surface near it: into the face along -normal, from the nearest clear stand-off
	// (in the gap under a low overhang, far out from the face is already inside something else);
	// failing that, along down (over a convex edge onto the top, or onto the floor at the bottom); failing
	// that, back around a corner the way it came. p_along is the direction it moved.
	bool attach(const Vector3 &p_point, const Vector3 &p_normal, const Vector3 &p_along, Vector3 &r_on, Vector3 *r_normal = nullptr) const {
		const double a = 0.6;
		const Vector3 up = up_at(p_point);
		const Vector3 pairs[10] = {
			p_point + p_normal * 0.15, p_point - p_normal * a,
			p_point + p_normal * 0.03, p_point - p_normal * a,
			p_point + p_normal * a, p_point - p_normal * a,
			p_point + up * a, p_point - up * a,
			p_point - p_normal * a, p_point - p_normal * a - p_along * a,
		};
		for (int k = 0; k < 10; k += 2) {
			if (cast(pairs[k], pairs[k + 1], r_on, r_normal)) {
				return true;
			}
		}
		return false;
	}

	// Two tangents of a surface with this normal: any pair, for probing around a point.
	static void tangents(const Vector3 &p_normal, const Vector3 &p_hint, Vector3 &r_a, Vector3 &r_b) {
		r_a = p_hint - p_normal * p_normal.dot(p_hint);
		if (r_a.length_squared() < 1e-6) {
			r_a = local_north(p_normal);
		}
		r_a = r_a.normalized();
		r_b = p_normal.cross(r_a).normalized();
	}

	// The face's outward normal at a point on it, from four probes 0.25 m around it, each stuck to the
	// surface. Across an edge or a bend the probes land on both sides, so the normal turns smoothly and
	// a climber rolls over the top or round a corner instead of stopping at it. A collider's own normal
	// would not: it jumps at every edge of a box. Oriented to agree with p_normal, the guess.
	Vector3 surface_normal(const Vector3 &p_point, const Vector3 &p_normal) const {
		Vector3 a;
		Vector3 b;
		tangents(p_normal, up_at(p_point), a, b);
		const double h = 0.25;
		const Vector3 offsets[4] = { a, -a, b, -b };
		Vector3 q[4];
		Vector3 summed;
		int reported = 0;
		bool inside_corner = false;
		for (int k = 0; k < 4; ++k) {
			Vector3 face;
			// A probe whose way out along the face is blocked -- a wall or a ceiling at an inside corner, a
			// neighbouring block -- would start inside that and find only a face buried in it (a slab's end
			// against the pillar it juts from, facing into the pillar), or the wall it ran into: neither is
			// this face going on. Left out. Only for a collider, which says which way its face faces: the
			// analytic ground, rough at this scale, blocked probes along a plain cliff and the pit's walls
			// lost their normal.
			Vector3 blocked;
			Vector3 blocked_normal;
			if (cast(p_point + p_normal * 0.02, p_point + p_normal * 0.02 + offsets[k] * h, blocked, &blocked_normal) &&
					blocked_normal.length_squared() > 0.5) {
				q[k] = p_point + offsets[k] * h;
				inside_corner = true;
				continue;
			}
			if (!attach(p_point + offsets[k] * h, p_normal, offsets[k], q[k], &face)) {
				q[k] = p_point + offsets[k] * h;
			} else if (face.length_squared() > 0.5) {
				summed += face;
				++reported;
			}
		}
		// Colliders report their faces' normals, outward from where each probe met them: their average
		// blends across an edge just as smoothly, and unlike the probes' positions cannot come out
		// facing inward when a probe round a box's edge misses.
		// One is enough when another was left out: the probes' positions then are not all on the surface,
		// and their cross gives back the blend that left a climber under a ceiling beside a wall holding a
		// face 72 degrees down between the two, put back each tick into the corner it was leaving.
		if ((reported >= 2 || (reported >= 1 && inside_corner)) && summed.length_squared() > 1e-6) {
			return summed.normalized();
		}
		Vector3 n = (q[0] - q[1]).cross(q[2] - q[3]);
		if (n.length_squared() < 1e-12) {
			return p_normal;
		}
		n = n.normalized();
		return n.dot(p_normal) < 0.0 ? -n : n;
	}

	// Stands a walker on the first ground below a point: teleports and spawns. From inside something it
	// looks from 20 km up instead. A noclip walker (a DM) is put at the point itself, in the air: stood on the
	// ground by the client's jump and lifted back by the server's, a DM's /goto was drawn on the ground for a
	// round trip and then snapped up to where it asked.
	WalkerState place(const WalkerState &p_state, const Vector3 &p_point) const {
		const Vector3 up = up_at(p_point);
		Vector3 on = p_point;
		if (!(p_state.flags & FLAG_NOCLIP) && !cast(p_point, p_point - up * 20000.0, on) && !cast(p_point + up * 20000.0, p_point - up * 20000.0, on)) {
			on = has_analytic() && use_terrain ? surface_point(p_point) : p_point;
		}
		WalkerState out = p_state;
		out.position = on;
		out.velocity = Vector3();
		out.mode = MODE_GROUND;
		out.normal = Vector3();
		out.flags = p_state.flags & (FLAG_NO_CLIMB | FLAG_NOCLIP); // what the walker is, not what it was doing
		out.dash = 0;
		if (out.deck != 0) {
			out.deck = 0;
			out.reference = Vector3();
			return _floated(out, p_state);
		}
		return _floated(out, p_state);
	}

	// The rest of place(): over water too deep to stand in, at its surface and swimming, not on its bed.
	WalkerState _floated(const WalkerState &p_placed, const WalkerState &p_was) const {
		WalkerState out = p_placed;
		out.reference = transport(p_was.deck != 0 ? Vector3() : p_was.reference, up_at(out.position));
		out.sea = out.sea_to;
		const Wet wet = (out.flags & FLAG_NOCLIP) ? Wet() : wet_at(out.position, double(out.sea) / 1000.0, water.now());
		if (wet.on && wet.over > swim_enter) {
			out.position = out.position.normalized() * (wet.surface - float_depth);
			out.mode = MODE_SWIM;
		}
		return out;
	}

	// The water at a place: `over` how much of it is above the point (below 0: the point is out of it), `surface` how
	// far its top is from the planet's middle, `column` how deep it is, top to bed.
	struct Wet {
		bool on = false;
		double over = -1.0e6;
		double surface = 0.0;
		double column = 0.0;
	};

	// The waves where there is ice: hardly any.
	void _stilled(const Vector3 &p_dir, double r_high[SeaWaves::MOVING]) const {
		static_assert(SeaWaves::MOVING == 3);
		const Vector3 high = field->sea_calmed(p_dir, Vector3(r_high[0], r_high[1], r_high[2]));
		for (int s = 0; s < SeaWaves::MOVING; ++s) {
			r_high[s] = high[s];
		}
	}

	// Only the sea's: where the ground is under its level. A cave under the bed is dry.
	Wet wet_at(const Vector3 &p_point, double p_rough, double p_seconds) const {
		Wet out;
		if (!water.on || !use_terrain || field.is_null() || !field->has_water() || !sea_waves().ready) {
			return out;
		}
		const double r = p_point.length();
		const double sea = field->get_sea_level_radius();
		if (r > sea + SEA_REACH || r < 1.0) {
			return out;
		}
		const Vector3 dir = p_point / r;
		const double bed = bed_radius(dir);
		if (bed >= sea || r < bed - 1.5) {
			return out;
		}
		double high[SeaWaves::MOVING];
		water.heights(p_rough, sea - bed, high);
		_stilled(dir, high);
		out.surface = sea + water.height_at(dir * sea, high, p_seconds);
		out.over = out.surface - r;
		out.column = out.surface - bed;
		out.on = true;
		return out;
	}

	// Whether there is a sea at all.
	bool has_sea() const { return water.on && use_terrain && field.is_valid() && field->has_water() && sea_waves().ready; }

	// How far the sea's top is from the planet's middle over a place `p_deep` m deep at rest, and how fast it goes up there.
	double sea_top(const Vector3 &p_dir, double p_deep, double p_rough, double p_seconds, double &r_rise) const {
		double high[SeaWaves::MOVING];
		water.heights(p_rough, p_deep, high);
		_stilled(p_dir, high);
		const double sea = field->get_sea_level_radius();
		r_rise = water.rise(p_dir * sea, high, p_seconds);
		return sea + water.height_at(p_dir * sea, high, p_seconds);
	}

	// How the sea carries what is in it at a place, `p_over` m under its top, m/s along the ground: with the waves, so
	// that a swimmer let be goes about with the water it is drawn in and slowly on with it. Never faster than
	// flow_most, well under what anyone swims: it can always be swum against.
	Vector3 flow_at(const Vector3 &p_point, double p_rough, double p_seconds, double p_over = 0.0) const {
		if (!water.on || !use_terrain || field.is_null() || !field->has_water() || !sea_waves().ready || p_point.length_squared() < 1.0) {
			return Vector3();
		}
		const double sea = field->get_sea_level_radius();
		const Vector3 dir = p_point.normalized();
		const double deep = sea - bed_radius(dir);
		if (deep <= 0.0) {
			return Vector3();
		}
		double high[SeaWaves::MOVING];
		water.heights(p_rough, deep, high);
		_stilled(dir, high);
		Vector3 v = water.flow(dir * sea, high, p_seconds);
		// Less down in it, and by the shore, where it would only wash one about.
		v *= PlanetDetMath::exp(-MAX(p_over, 0.0) / flow_depth) * MIN(deep / 3.0, 1.0);
		return v / std::sqrt(1.0 + v.length_squared() / (flow_most * flow_most));
	}

	static Quaternion facing_rotation(const Vector3 &p_forward, const Vector3 &p_up) {
		return Basis(p_forward.cross(p_up), p_up, -p_forward).get_rotation_quaternion();
	}

	// Facing a face: into it, upright. On a ceiling or floor, where into it is straight up or down, the
	// fallback.
	static Vector3 face_forward(const Vector3 &p_normal, const Vector3 &p_up, const Vector3 &p_fallback) {
		Vector3 f = -(p_normal - p_up * p_normal.dot(p_up));
		if (f.length_squared() < 0.01) {
			f = p_fallback - p_up * p_fallback.dot(p_up);
		}
		if (f.length_squared() < 1e-12) {
			f = local_north(p_up);
		}
		return f.normalized();
	}

	// The move the walker is in.
	static const Move &move_of(const WalkerState &p_state) { return moves().get(p_state.action); }

	// Whether hits pass through this walker this tick: a move's untouchable window (the dodge's).
	bool invulnerable(const WalkerState &p_state) const {
		if (p_state.action == ACTION_DEATH || (p_state.flags & FLAG_NOCLIP)) {
			return true;
		}
		const Move &m = move_of(p_state);
		return p_state.action_ticks >= m.invulnerable_from && p_state.action_ticks < m.invulnerable_to;
	}

	// Whether this tick's move can hit: one that hits, inside its window.
	bool hitting(const WalkerState &p_state) const {
		const Move &m = move_of(p_state);
		return m.hits() && p_state.action_ticks >= m.hit_from && p_state.action_ticks < m.hit_to;
	}

	// Whether the move in `p_state` reaches a body standing at `p_feet` with radius `p_radius`, by its hit's
	// shape: within reach in the arc in front, within its radius all round, or within its radius of the
	// aim point -- and the body's feet within its height, and its middle in sight of where the blow comes
	// from (a rock landing on the far side of a wall does not hit a body on this side, nor a sword through
	// it). Judged by the server (and offline the game), never predicted.
	bool swing_reaches(const WalkerState &p_state, const Vector3 &p_feet, double p_radius) const {
		const Move &m = move_of(p_state);
		if (!m.hits()) {
			return false;
		}
		const Vector3 up = up_at(p_state.position);
		const Vector3 centre = m.shape == SHAPE_AREA ? p_state.aim : p_state.position;
		const Vector3 d = p_feet - centre;
		const double dv = d.dot(up);
		if (Math::abs(dv) > m.height) {
			return false;
		}
		const Vector3 dh = d - up * dv;
		const double dist = dh.length();
		bool within = false;
		if (m.shape == SHAPE_AROUND || m.shape == SHAPE_AREA) {
			within = dist <= m.radius + p_radius;
		} else if (dist <= m.reach + p_radius) {
			within = dist <= p_radius + body_radius // touching
					|| _facing(p_state, up).dot(dh / dist) >= Math::cos(Math::deg_to_rad(m.arc));
		}
		if (!within) {
			return false;
		}
		const Vector3 from = m.shape == SHAPE_AREA ? p_state.aim + up * aim_lift : p_state.position + up * body_middle;
		return sees(from, p_feet + up_at(p_feet) * body_middle, p_radius + 0.3);
	}

	// The same of a body standing on something that moves (`p_deck`, and its place there): aboard the one the blow is
	// struck on, judged in its frame, where how it goes and where anyone thinks it is do not come into it. The decks
	// near are set.
	bool swing_reaches_aboard(const WalkerState &p_state, uint64_t p_deck, const Vector3 &p_berth, const Vector3 &p_feet, double p_radius) const {
		if (p_state.deck != 0 && p_state.deck == p_deck) {
			const Deck *d = deck_of(p_deck);
			if (d != nullptr) {
				return _deck_walker(*d).swing_reaches(_in_deck(p_state, d->xf), p_berth, p_radius);
			}
		}
		return swing_reaches(p_state, p_feet, p_radius);
	}

	// Where an aimed move lands, as an offset from the caster: `p_aim` kept within the move's range (its
	// flat part, `r_flat`); with none, straight along `p_face`.
	Vector3 _landing(const Move &p_move, const Vector3 &p_aim, const Vector3 &p_up, const Vector3 &p_face, Vector3 &r_flat) const {
		Vector3 off = p_aim;
		const double rise = off.dot(p_up);
		r_flat = off - p_up * rise;
		const double far = r_flat.length();
		if (far < 0.01) {
			r_flat = p_face * MIN(aim_ahead, p_move.range);
			off = r_flat;
		} else if (far > p_move.range) {
			off = r_flat * (p_move.range / far) + p_up * rise;
			r_flat = r_flat * (p_move.range / far);
		}
		return off;
	}

	// Whether a guard held in `p_state` faces a blow from `p_from`.
	bool guards(const WalkerState &p_state, const Vector3 &p_from) const {
		if (p_state.action != ACTION_BLOCK || p_state.mode != MODE_GROUND) {
			return false;
		}
		const Vector3 up = up_at(p_state.position);
		Vector3 d = p_from - p_state.position;
		d -= up * d.dot(up);
		if (d.length_squared() < 1e-12) {
			return true;
		}
		return _facing(p_state, up).dot(d.normalized()) >= Math::cos(Math::deg_to_rad(block_arc));
	}

	// A hit landing: knocked back along `p_push` (m/s, flattened onto the ground) into a reaction move
	// (ACTION_STAGGER, ACTION_BLOCKED on the guard, ...). On a wall, knocked off it -- as a rock knocks a
	// climber off in Breath of the Wild -- falling, not grabbing a face again until on its feet. In the air
	// only the push.
	WalkerState recoil(const WalkerState &p_state, const Vector3 &p_push, uint8_t p_reaction) const {
		WalkerState out = p_state;
		const Vector3 up = up_at(p_state.position);
		const Vector3 push = p_push - up * p_push.dot(up);
		if (p_state.mode == MODE_CLIMB) {
			// Off the face and away from it: of the push only what goes away from the wall or along it.
			// Its part into the wall (a blow from below, its attacker in front of the face) cancelled the
			// way out and once put the climber through the wall.
			const Vector3 n = p_state.normal;
			const Vector3 along = p_push - n * p_push.dot(n);
			out.mode = MODE_AIR;
			out.flags |= FLAG_NO_GRAB;
			out.position = p_state.position + n * 0.1;
			out.velocity = along + n * MAX(2.5, p_push.dot(n));
			out.action = ACTION_NONE;
			out.action_ticks = 0;
			out.dash = 0;
			return out;
		}
		if (p_state.mode != MODE_GROUND) {
			out.velocity += push;
			return out;
		}
		out.action = p_reaction;
		out.action_ticks = 1;
		out.velocity = push;
		return out;
	}

	// The reaction move for a Reaction.
	static uint8_t reaction_move(uint8_t p_reaction) {
		switch (p_reaction) {
			case REACT_FLINCH:
				return ACTION_FLINCH;
			case REACT_STAGGER:
				return ACTION_STAGGER;
			case REACT_KNOCKDOWN:
				return ACTION_KNOCKDOWN;
			default:
				return ACTION_NONE;
		}
	}

	// A hit by `p_attack` landing (not guarded, not dodged): its poise damage, less the armour of the move
	// the walker is in, comes off its poise. Broken -- poise at 0 -- the hit's reaction lands and poise is
	// full again; a fragile move (a cast) is interrupted by any hit, a flinch at least. Otherwise the walker
	// takes it and carries on: a trade. `r_reaction` is the reaction move that landed, or ACTION_NONE.
	// Judged by the server (and offline the game), never predicted: the client is corrected to it.
	WalkerState take_hit(const WalkerState &p_state, const Move &p_attack, const Vector3 &p_away, uint8_t &r_reaction) const {
		WalkerState out = p_state;
		const Move &now = move_of(p_state);
		uint16_t damage = p_attack.poise_damage;
		if (now.armour > 0 && p_state.action_ticks >= now.armour_from && p_state.action_ticks < now.armour_to) {
			damage = damage > now.armour ? uint16_t(damage - now.armour) : uint16_t(0);
		}
		out.poise = damage >= out.poise ? uint16_t(0) : uint16_t(out.poise - damage);
		out.poise_rest = poise_rest_ticks;
		out.settle = 0; // a hit throws the aim off
		uint8_t reaction = REACT_NONE;
		if (out.poise == 0) {
			reaction = p_attack.reaction;
			out.poise = poise_max;
		}
		if (now.fragile && reaction == REACT_NONE) {
			reaction = REACT_FLINCH;
		}
		r_reaction = reaction_move(reaction);
		if (r_reaction != ACTION_NONE) {
			out = recoil(out, p_away * p_attack.push, r_reaction);
		}
		return out;
	}

	// A blow by the move in `p_attacker` landing on `r_target` -- the one rule for it, the server's and
	// offline play's alike: through a dodge's untouchable ticks nothing; on a guard facing it, its guard
	// cost in stamina and a push back, or, without that much, the guard broken and the body staggered;
	// otherwise its damage, and its poise damage through Walker::take_hit. `r_target` is changed to what
	// the blow leaves; `r_reaction` is the reaction move it caused, `r_damage` the health it takes (the
	// caller keeps health: it is not walker state). Returns a HitResult.
	uint8_t strike(const WalkerState &p_attacker, WalkerState &r_target, uint8_t &r_reaction, int &r_damage, double p_guard_break_push = 4.0) const {
		return strike(move_of(p_attacker), p_attacker, r_target, r_reaction, r_damage, p_guard_break_push);
	}

	// The same by a move that is not the one in `p_attacker`: an animal's, as hard as its size makes it.
	uint8_t strike(const Move &m, const WalkerState &p_attacker, WalkerState &r_target, uint8_t &r_reaction, int &r_damage, double p_guard_break_push) const {
		const Vector3 up = up_at(r_target.position);
		// Pushed away from where the blow came from: the attacker, or where an area landed.
		Vector3 away = r_target.position - (m.shape == SHAPE_AREA ? p_attacker.aim : p_attacker.position);
		away -= up * away.dot(up);
		away = away.length_squared() > 1e-12 ? away.normalized() : Vector3();
		r_reaction = ACTION_NONE;
		r_damage = 0;
		if (invulnerable(r_target)) {
			return HIT_DODGED;
		}
		if (guards(r_target, m.shape == SHAPE_AREA ? p_attacker.aim : p_attacker.position)) {
			if (r_target.stamina >= m.guard_cost) {
				r_target.stamina = uint16_t(r_target.stamina - m.guard_cost);
				r_target.rest = stamina_rest_ticks;
				r_reaction = ACTION_BLOCKED;
				r_target = recoil(r_target, away * m.guard_push, ACTION_BLOCKED);
				return HIT_BLOCKED;
			}
			r_target.stamina = 0;
			r_target.flags |= FLAG_EXHAUSTED;
			r_reaction = ACTION_STAGGER;
			r_target = recoil(r_target, away * p_guard_break_push, ACTION_STAGGER);
			return HIT_GUARD_BROKEN;
		}
		if (m.kind == KIND_ATTACK && from_behind(r_target, p_attacker.position)) {
			// In the back: back_multiplier times the damage, and down, whatever its poise or armour.
			Move back = m;
			back.poise_damage = UINT16_MAX;
			back.reaction = REACT_KNOCKDOWN;
			r_damage = int(Math::round(double(m.damage) * back_multiplier));
			r_target = take_hit(r_target, back, away, r_reaction);
			return HIT_BACK;
		}
		r_damage = m.damage;
		r_target = take_hit(r_target, m, away, r_reaction);
		return HIT_STRUCK;
	}

	// Whether a blow from `p_from` comes at `p_state`'s back: within back_arc of straight behind it, across
	// the ground. A body on a wall or in the air has no back to strike.
	bool from_behind(const WalkerState &p_state, const Vector3 &p_from) const {
		if (p_state.mode != MODE_GROUND) {
			return false;
		}
		const Vector3 up = up_at(p_state.position);
		Vector3 d = p_from - p_state.position;
		d -= up * d.dot(up);
		if (d.length_squared() < 1e-8) {
			return false;
		}
		return -_facing(p_state, up).dot(d.normalized()) >= Math::cos(Math::deg_to_rad(back_arc));
	}

	// Guns (planet-demo docs/SHOOTER.md).

	// Up for a body: aboard, the deck's, which its rotation stands on.
	Vector3 body_up(const WalkerState &p_state) const {
		return p_state.deck != 0 ? Basis(p_state.rotation).get_column(1) : up_at(p_state.position);
	}

	// Where a shot from `p_state` starts.
	Vector3 muzzle(const WalkerState &p_state) const {
		const Vector3 up = body_up(p_state);
		return p_state.position + up * muzzle_height + _facing(p_state, up).cross(up) * muzzle_side;
	}

	// The planet as drawn round an eye at `p_eye`, flattened as the game draws it there.
	Bend bend_at(const Vector3 &p_eye) const {
		Bend b;
		b.centre = gravity_centre;
		b.radius = bend_radius;
		b.drawn = bend_radius;
		if (bend_ground_radius > 0.0 && bend_radius > 0.0 && uniform_down.length_squared() == 0.0) {
			const double over_sea = (p_eye - gravity_centre).length() - bend_sea_radius;
			b.drawn = Bend::drawn_for(bend_radius, bend_ground_radius, Bend::amount_at(over_sea, bend_fade_start, bend_fade_end));
			b.relief = Bend::relief_at(over_sea, bend_relief_start, bend_relief_end);
		}
		return b;
	}

	// A shot's path from `p_from` through `p_through` out to `p_range`, as true points every SHOT_STEP: the
	// line straight as the planet is drawn round `p_from`, so a shot that looks straight bends down with the
	// planet, and passes through the point it was aimed at.
	void shot_path(const Vector3 &p_from, const Vector3 &p_through, double p_range, LocalVector<Vector3> &r_points) const {
		const Bend b = bend_at(p_from);
		Vector3 way = b.drawn_way(p_from, p_through);
		if (way == Vector3()) {
			way = -up_at(p_from);
		}
		b.path_along(p_from, way, p_range, SHOT_STEP, r_points);
	}

	// What is on the screen is not all drawn alike: the planet flattened round the eye, its heights pressed down from high up,
	// and ships in the air where they truly are. So a line straight on the screen truly runs two ways at once, and is met by
	// each thing on the way that thing is drawn: `ground`, for the planet and all that stands on it, and `air`, truly straight.
	// Point k of both is k steps along the line as it is seen, so what is met first on either is what is seen first.
	struct Line {
		LocalVector<Vector3> ground;
		LocalVector<Vector3> air;
	};
	static void line_along(const Bend &p_bend, const Vector3 &p_from, const Vector3 &p_way, double p_range, Line &r_line) {
		p_bend.path_along(p_from, p_way, p_range, SHOT_STEP, r_line.ground);
		Bend straight;
		straight.path_along(p_from, p_way, p_range, SHOT_STEP, r_line.air);
	}

	// Whether a ship is drawn where it truly is, for one aboard `p_own` whose planet is drawn by `p_bend`.
	bool drawn_apart(const Deck &p_deck, uint64_t p_own, const Bend &p_bend) const {
		if (!p_deck.ship()) {
			return false;
		}
		if (p_deck.id == p_own) {
			return true;
		}
		if (p_bend.radius <= 0.0 || p_bend.flattened()) {
			return false;
		}
		const Vector3 at = p_deck.xf.origin - gravity_centre;
		return at.length() - field_radius(at.normalized()) > ALOFT_M;
	}

	// The way a shot from `p_from` goes, as seen, to pass through `p_through` where that is drawn: on a ship drawn apart (of
	// `decks`), straight; anywhere else, as the planet is drawn.
	Vector3 shot_way(const Vector3 &p_from, const Vector3 &p_through, uint64_t p_own) const {
		const Bend b = bend_at(p_from);
		for (uint32_t i = 0; b.bent() && i < decks.size(); ++i) {
			if (drawn_apart(decks[i], p_own, b) && decks[i].bounds.grow(ON_SHIP).has_point(decks[i].xf.xform_inv(p_through))) {
				return (p_through - p_from).normalized();
			}
		}
		return b.drawn_way(p_from, p_through);
	}

	// The first of a ship's floors and walls along a path: r_on on the ship as it lies now, and how far along (the chord and the
	// fraction of it). `p_times`, if given: point k is passed that many seconds from now, the ship going on at its velocity.
	bool trace_ship(const Deck &p_deck, const LocalVector<Vector3> &p_points, const LocalVector<double> *p_times, Vector3 &r_on, double &r_along) const {
		if (!p_deck.ship()) {
			return false;
		}
		const AABB box = p_deck.bounds.grow(0.1);
		for (uint32_t k = 0; k + 1 < p_points.size(); ++k) {
			const Vector3 a = p_deck.xf.xform_inv(p_points[k] - (p_times != nullptr ? p_deck.velocity * (*p_times)[k] : Vector3()));
			const Vector3 b = p_deck.xf.xform_inv(p_points[k + 1] - (p_times != nullptr ? p_deck.velocity * (*p_times)[k + 1] : Vector3()));
			if (!box.has_point(a) && !box.has_point(b) && !box.intersects_segment(a, b)) {
				continue;
			}
			Vector3 on;
			if (space_cast(p_deck.space, p_deck.mask, HashSet<RID>(), a, b, on)) {
				const double len = a.distance_to(b);
				r_along = double(k) + (len > 1e-9 ? a.distance_to(on) / len : 0.0);
				r_on = p_deck.xf.xform(on);
				return true;
			}
		}
		return false;
	}

	// The first surface along a line as it is drawn -- the ground and what is built on it, and the ships of `decks` -- with
	// the ship it is on (0: none). How far along: the chord and the fraction of it. Leaves `decks` as they were.
	bool trace_line(const Line &p_line, const Bend &p_bend, uint64_t p_own, const LocalVector<double> *p_times, Vector3 &r_on, double &r_along, uint64_t &r_deck) {
		LocalVector<Deck> ships;
		SWAP(ships, decks);
		int chord = -1;
		const bool ground = trace(p_line.ground, r_on, nullptr, chord);
		SWAP(ships, decks);
		bool met = ground;
		r_deck = 0;
		r_along = double(p_line.ground.size());
		if (ground) {
			const double len = p_line.ground[chord].distance_to(p_line.ground[chord + 1]);
			r_along = double(chord) + (len > 1e-9 ? p_line.ground[chord].distance_to(r_on) / len : 0.0);
		}
		for (uint32_t i = 0; i < decks.size(); ++i) {
			Vector3 on;
			double along = 0.0;
			if (trace_ship(decks[i], drawn_apart(decks[i], p_own, p_bend) ? p_line.air : p_line.ground, p_times, on, along) && along < r_along) {
				met = true;
				r_along = along;
				r_on = on;
				r_deck = decks[i].id;
			}
		}
		return met;
	}

	// The first surface along a path of points -- the analytic ground, a collider -- and the chord it is in
	// (from point r_chord to the next); false for none.
	bool trace(const LocalVector<Vector3> &p_points, Vector3 &r_on, Vector3 *r_normal, int &r_chord) const {
		for (uint32_t k = 0; k + 1 < p_points.size(); ++k) {
			if (cast(p_points[k], p_points[k + 1], r_on, r_normal)) {
				r_chord = int(k);
				return true;
			}
		}
		r_chord = -1;
		return false;
	}

	// For scripts (PlanetCharacter, PlanetNetClient, PlanetNetServer): the bend's settings, a shot's path, a
	// line drawn straight from an eye whose flattening is at `p_amount` (a camera's: where the crosshair
	// points), and the first surface along a path: {point, normal, chord} or {}.
	void set_bend(double p_ground_radius, double p_radius, double p_sea_radius, double p_fade_start, double p_fade_end, double p_relief_start = 0.0, double p_relief_end = 0.0) {
		bend_ground_radius = MAX(p_ground_radius, 0.0);
		bend_radius = MAX(p_radius, 0.0);
		bend_sea_radius = p_sea_radius;
		bend_fade_start = p_fade_start;
		bend_fade_end = p_fade_end;
		bend_relief_start = p_relief_start;
		bend_relief_end = p_relief_end;
	}
	// {ground_radius, radius, sea_radius, fade_start, fade_end, relief_start, relief_end}: what a script can compare between a server and its
	// client (they must bend alike).
	Dictionary bend_info() const {
		Dictionary d;
		d["ground_radius"] = bend_ground_radius;
		d["radius"] = bend_radius;
		d["sea_radius"] = bend_sea_radius;
		d["fade_start"] = bend_fade_start;
		d["fade_end"] = bend_fade_end;
		d["relief_start"] = bend_relief_start;
		d["relief_end"] = bend_relief_end;
		return d;
	}
	PackedVector3Array shot_path_points(const Vector3 &p_from, const Vector3 &p_through, double p_range) const {
		LocalVector<Vector3> points;
		shot_path(p_from, p_through, p_range, points);
		return _packed(points);
	}
	// A shot fired from `p_from` the way `p_way` (as its shooter sees it) through `p_through`, for somebody else's eye or the
	// shooter's own: true points to draw. `p_above`: that eye is over the flattening, and draws the streak where it truly is.
	PackedVector3Array shot_line_points(const Vector3 &p_from, const Vector3 &p_way, const Vector3 &p_through, double p_range, bool p_above) const {
		const Bend b = bend_at(p_from);
		Line line;
		if (!b.flattened() && !p_above) {
			// From over the flattening, seen from the ground: truly from the gun to where it was aimed. The way it went for its
			// shooter, past hills drawn low, is nobody else's.
			const Vector3 truly = p_through - p_from;
			line_along(Bend(), p_from, truly.length_squared() > 1e-9 ? truly : p_way, p_range, line);
			return _packed(line.air);
		}
		line_along(b, p_from, p_way, p_range, line);
		return _packed(p_above && !b.flattened() ? line.air : line.ground);
	}
	// What a line drawn straight from an eye meets first, each thing where it is drawn (Line): {ground, air: the line's points;
	// and where it meets something, point, along (chord and fraction), deck (0: no ship)}. `p_amount`: the picture's.
	Dictionary pick(const Vector3 &p_eye, const Vector3 &p_dir, double p_range, double p_amount, uint64_t p_own) {
		Bend b = bend_at(p_eye);
		if (bend_ground_radius > 0.0 && uniform_down.length_squared() == 0.0) {
			b.drawn = Bend::drawn_for(bend_radius, bend_ground_radius, p_amount);
		}
		Line line;
		line_along(b, p_eye, p_dir, p_range, line);
		Dictionary d;
		d["ground"] = _packed(line.ground);
		d["air"] = _packed(line.air);
		Vector3 on;
		double along = 0.0;
		uint64_t deck = 0;
		if (trace_line(line, b, p_own, nullptr, on, along, deck)) {
			d["point"] = on;
			d["along"] = along;
			d["deck"] = int64_t(deck);
		}
		return d;
	}
	PackedVector3Array drawn_path_points(const Vector3 &p_eye, const Vector3 &p_dir, double p_range, double p_amount) const {
		Bend b;
		b.centre = gravity_centre;
		b.radius = bend_radius;
		b.drawn = bend_ground_radius > 0.0 && uniform_down.length_squared() == 0.0
				? Bend::drawn_for(bend_radius, bend_ground_radius, p_amount)
				: bend_radius;
		LocalVector<Vector3> points;
		b.path_along(p_eye, p_dir, p_range, SHOT_STEP, points);
		return _packed(points);
	}
	Dictionary trace_points(const PackedVector3Array &p_points) const {
		LocalVector<Vector3> points;
		for (const Vector3 &v : p_points) {
			points.push_back(v);
		}
		Vector3 on;
		Vector3 normal;
		int chord = -1;
		Dictionary d;
		if (trace(points, on, &normal, chord)) {
			d["point"] = on;
			d["normal"] = normal;
			d["chord"] = chord;
		}
		return d;
	}
	static PackedVector3Array _packed(const LocalVector<Vector3> &p_points) {
		PackedVector3Array out;
		out.resize(int(p_points.size()));
		for (uint32_t k = 0; k < p_points.size(); ++k) {
			out.set(int(k), p_points[k]);
		}
		return out;
	}

	// What others are told of an aim (EntityState::aim): 0 not aiming a gun; else the pitch of the way it points, as
	// the planet is drawn round its muzzle (1 straight down .. 255 straight up), over how settled it is (0..255) --
	// 0 for a gun that does not glint (Gun::glint). Presentation: the glint (planet-demo docs/SHOOTER.md).
	uint16_t aim_word(const WalkerState &p_state) const {
		const Gun &gun = moves().gun(p_state.weapon);
		if (!gun.is_gun()) {
			return 0;
		}
		if (p_state.action != ACTION_AIM) {
			return (p_state.flags & FLAG_STOWED) ? 1 : 0; // not aiming: 1 its gun stowed, 0 in its hands
		}
		const Vector3 from = muzzle(p_state);
		const Vector3 way = bend_at(from).drawn_way(from, p_state.aim);
		if (way == Vector3()) {
			return 0;
		}
		const double pitch = Math::asin(CLAMP(way.dot(body_up(p_state)), -1.0, 1.0));
		const uint32_t p = 1u + uint32_t(Math::round((pitch + Math::PI * 0.5) / Math::PI * 254.0));
		const uint32_t full = MAX(1u, uint32_t(gun.settle_ticks) * 2u);
		const uint32_t g = gun.glint ? MIN(255u, uint32_t(p_state.settle) * 255u / full) : 0u;
		return uint16_t((MIN(p, 255u) << 8) | g);
	}

	// The way a line drawn straight from `p_from` goes to pass through `p_through`, as the planet is drawn round
	// `p_from` (Bend::drawn_way).
	Vector3 drawn_way(const Vector3 &p_from, const Vector3 &p_through) const { return bend_at(p_from).drawn_way(p_from, p_through); }

	// Whether a body is drawn low for a shot: crouched, or rolling.
	static bool low_body(const WalkerState &p_state) {
		return (p_state.flags & FLAG_CROUCH) || move_of(p_state).kind == KIND_DODGE;
	}

	// Where the chord `p_a`-`p_b` first meets the hit zones of a body standing at `p_feet` (up `p_up`): the
	// fraction along it, -1 for not at all, and `r_head` whether the head was met first. The zones are fixed
	// shapes in the body's frame, not its animated skeleton's, so server and clients agree without animating.
	static double shot_body(const Vector3 &p_a, const Vector3 &p_b, const Vector3 &p_feet, const Vector3 &p_up, bool p_low, bool &r_head) {
		const double k = p_low ? LOW_ZONES : 1.0;
		const double head = _ball_hit(p_a, p_b, p_feet + p_up * (HEAD_HEIGHT * k), HEAD_RADIUS);
		const double trunk = _capsule_hit(p_a, p_b, p_feet + p_up * (TRUNK_FROM * k), p_feet + p_up * (TRUNK_TO * k), TRUNK_RADIUS);
		if (head < 0.0 && trunk < 0.0) {
			r_head = false;
			return -1.0;
		}
		r_head = head >= 0.0 && (trunk < 0.0 || head <= trunk);
		return r_head ? head : trunk;
	}

	// The point nearest `p_to` of the line `p_along` either way of `p_middle`.
	static Vector3 nearest_along(const Vector3 &p_middle, const Vector3 &p_along, const Vector3 &p_to) {
		const double ll = p_along.length_squared();
		return ll > 1e-12 ? p_middle + p_along * CLAMP((p_to - p_middle).dot(p_along) / ll, -1.0, 1.0) : p_middle;
	}

	// The same as shot_body of an animal standing at `p_feet`, facing `p_forward`: its head, its trunk, the neck between
	// them, and its legs, fore and hind.
	static double shot_animal(const Vector3 &p_a, const Vector3 &p_b, const Vector3 &p_feet, const Vector3 &p_up, const Vector3 &p_forward, const BodyShape &p_body, bool &r_head) {
		const Vector3 stands = p_feet + p_forward * p_body.middle;
		const Vector3 middle = stands + p_up * MAX(p_body.height - p_body.radius, p_body.radius);
		const Vector3 fore = middle + p_forward * p_body.half;
		const Vector3 hind = middle - p_forward * p_body.half;
		const Vector3 head_at = p_feet + p_forward * p_body.head_ahead + p_up * p_body.head_up;
		const double leg = p_body.radius * 0.35;
		double body = -1.0;
		auto take = [&body](double p_t) {
			if (p_t >= 0.0 && (body < 0.0 || p_t < body)) {
				body = p_t;
			}
		};
		take(_capsule_hit(p_a, p_b, hind, fore, p_body.radius));
		take(_capsule_hit(p_a, p_b, fore, head_at, MIN(p_body.head_radius, p_body.radius) * 0.8));
		take(_capsule_hit(p_a, p_b, stands + p_forward * p_body.half + p_up * leg, fore, leg));
		take(_capsule_hit(p_a, p_b, stands - p_forward * p_body.half + p_up * leg, hind, leg));
		const double head = p_body.head_radius > 0.0 ? _ball_hit(p_a, p_b, head_at, p_body.head_radius) : -1.0;
		r_head = head >= 0.0 && (body < 0.0 || head <= body + 1e-9);
		return r_head ? head : body;
	}

	// The zones of one that has its own (PlanetNetServer::set_zone_source): capsules and boxes, ZONE_SIZE numbers each -- one end,
	// the other, how thick, which part of it (BodyPart), and of a box how far it goes to either side of that line, square to it (a
	// capsule: zero) -- in its frame. A box is as thick either way across that; a capsule is round. A shot goes on through them:
	// they may lie in one another.
	static constexpr int ZONE_SIZE = 11;

	// Where the line through `p_a` and `p_b` is in the box round `p_from`-`p_to`, `p_wide` to either side and `p_thick` across, as
	// fractions of a-b. False if it goes by.
	static bool _box_span(const Vector3 &p_a, const Vector3 &p_b, const Vector3 &p_from, const Vector3 &p_to, const Vector3 &p_wide, double p_thick, double &r_in, double &r_out) {
		const Vector3 half = (p_to - p_from) * 0.5;
		const Vector3 across = half.cross(p_wide);
		const double size = across.length();
		if (size < 1e-12) {
			return false;
		}
		const Vector3 sides[3] = { half, p_wide, across * (p_thick / size) };
		const Vector3 at = p_a - (p_from + p_to) * 0.5;
		const Vector3 way = p_b - p_a;
		r_in = -1e300;
		r_out = 1e300;
		for (const Vector3 &side : sides) {
			const double far = side.length_squared();
			const double from = at.dot(side);
			const double goes = way.dot(side);
			if (Math::abs(goes) < 1e-15) {
				if (Math::abs(from) > far) {
					return false;
				}
				continue;
			}
			const double one = (-far - from) / goes;
			const double other = (far - from) / goes;
			r_in = MAX(r_in, MIN(one, other));
			r_out = MIN(r_out, MAX(one, other));
		}
		return r_out > r_in;
	}

	// Those the line `p_a`-`p_b` goes through, added to `r_sections` in metres along the shot, `p_along` of them behind `p_a`. A
	// zone already there from the piece of the path before goes on. `p_on`: the path ends in `p_b`, but not the shot.
	static void shot_through(const Vector3 &p_a, const Vector3 &p_b, double p_along, bool p_on, const Vector3 &p_feet, const Basis &p_turned, const double *p_zones, int p_count, LocalVector<ShotSection> &r_sections) {
		const double length = p_a.distance_to(p_b);
		if (length < 1e-9) {
			return;
		}
		for (int i = 0; i < p_count; ++i) {
			const double *z = p_zones + i * ZONE_SIZE;
			double in = 0.0;
			double out = 0.0;
			const Vector3 from = p_feet + p_turned.xform(Vector3(z[0], z[1], z[2]));
			const Vector3 to = p_feet + p_turned.xform(Vector3(z[3], z[4], z[5]));
			const Vector3 wide(z[8], z[9], z[10]);
			if (wide == Vector3() ? !_capsule_span(p_a, p_b, from, to, z[6], in, out) : !_box_span(p_a, p_b, from, to, p_turned.xform(wide), z[6], in, out)) {
				continue;
			}
			in = MAX(in, 0.0);
			out = p_on ? out : MIN(out, 1.0);
			if (out <= in) {
				continue;
			}
			ShotSection s;
			s.zone = i;
			s.part = CLAMP(int(z[7]), 0, PART_COUNT - 1);
			s.from = p_along + in * length;
			s.to = p_along + out * length;
			bool known = false;
			for (ShotSection &had : r_sections) {
				if (had.zone == i) {
					had.from = MIN(had.from, s.from);
					had.to = MAX(had.to, s.to);
					known = true;
				}
			}
			if (!known) {
				r_sections.push_back(s);
			}
		}
	}

	// How far a shot that goes through `p_power` metres of plain flesh gets through what is on its way: `r_sections` in the
	// order it comes to them, measured from where it goes in, without those it does not reach, the last cut where it stops.
	// Where zones lie in one another it is in the hardest of them, once; between them (the legs) nothing stops it. Returns how
	// deep it stopped, -1 if it came out.
	static double shot_pierce(LocalVector<ShotSection> &r_sections, double p_power, const BodyPart *p_parts) {
		if (r_sections.is_empty()) {
			return -1.0;
		}
		struct Sooner {
			bool operator()(const ShotSection &p_l, const ShotSection &p_r) const { return p_l.from != p_r.from ? p_l.from < p_r.from : p_l.zone < p_r.zone; }
		};
		r_sections.sort_custom<Sooner>();
		const double start = r_sections[0].from;
		LocalVector<double> edges;
		for (ShotSection &s : r_sections) {
			s.from -= start;
			s.to -= start;
			edges.push_back(s.from);
			edges.push_back(s.to);
		}
		edges.sort();
		double left = MAX(p_power, 0.0);
		double stopped = -1.0;
		for (uint32_t k = 0; k + 1 < edges.size() && stopped < 0.0; ++k) {
			const double wide = edges[k + 1] - edges[k];
			if (wide <= 0.0) {
				continue;
			}
			const double mid = edges[k] + wide * 0.5;
			double soaks = 0.0;
			for (const ShotSection &s : r_sections) {
				if (s.from <= mid && s.to >= mid) {
					soaks = MAX(soaks, p_parts[s.part].soaks);
				}
			}
			if (soaks * wide > left) {
				stopped = edges[k] + left / soaks;
			}
			left -= soaks * wide;
		}
		if (stopped >= 0.0) {
			uint32_t kept = 0;
			while (kept < r_sections.size() && r_sections[kept].from <= stopped) {
				r_sections[kept].to = MIN(r_sections[kept].to, stopped);
				++kept;
			}
			r_sections.resize(kept);
		}
		return stopped;
	}

	// A shot by the move in `p_attacker` striking `r_target`, in the head or not: the one rule for it. No
	// guard stops it and no back doubles it; a roll's untouchable ticks do not let it through (a roll lowers
	// the head instead: low_body), a body down or dead does. Its damage (the head's in the head), and its poise
	// damage through take_hit. `r_reaction` the reaction move it caused, `r_damage` the health it takes.
	uint8_t shot_strike(const WalkerState &p_attacker, WalkerState &r_target, bool p_head, uint8_t &r_reaction, int &r_damage) const {
		const Move &m = move_of(p_attacker);
		r_reaction = ACTION_NONE;
		r_damage = 0;
		if (invulnerable(r_target) && move_of(r_target).kind != KIND_DODGE) {
			return HIT_DODGED;
		}
		const Vector3 up = up_at(r_target.position);
		Vector3 away = r_target.position - p_attacker.position;
		away -= up * away.dot(up);
		away = away.length_squared() > 1e-12 ? away.normalized() : Vector3();
		r_damage = p_head ? m.head_damage : m.damage;
		r_target = take_hit(r_target, m, away, r_reaction);
		return p_head ? HIT_HEAD : HIT_STRUCK;
	}

	// Where the line on through `p_a` and `p_b` goes into a capsule and out of it, as fractions of the way between them.
	static bool _capsule_span(const Vector3 &p_a, const Vector3 &p_b, const Vector3 &p_lo, const Vector3 &p_hi, double p_radius, double &r_in, double &r_out) {
		const Vector3 d = p_b - p_a;
		const double dd = d.length_squared();
		bool met = false;
		auto take = [&](double p_in, double p_out) {
			r_in = met ? MIN(r_in, p_in) : p_in;
			r_out = met ? MAX(r_out, p_out) : p_out;
			met = true;
		};
		for (const Vector3 &end : { p_lo, p_hi }) {
			const Vector3 m = p_a - end;
			const double b = m.dot(d);
			const double disc = b * b - dd * (m.length_squared() - p_radius * p_radius);
			if (disc > 0.0) {
				const double root = Math::sqrt(disc);
				take((-b - root) / dd, (-b + root) / dd);
			}
		}
		const Vector3 axis = p_hi - p_lo;
		const double len = axis.length();
		if (len < 1e-9) {
			return met;
		}
		// The cylinder between the balls: inside its side, and between its ends.
		const Vector3 n = axis / len;
		const Vector3 m = p_a - p_lo;
		const double dn = d.dot(n);
		const double mn = m.dot(n);
		const Vector3 dp = d - n * dn;
		const Vector3 mp = m - n * mn;
		const double qa = dp.length_squared();
		const double qc = mp.length_squared() - p_radius * p_radius;
		double in = -1e300;
		double out = 1e300;
		if (qa > 1e-12 * dd) {
			const double qb = mp.dot(dp);
			const double disc = qb * qb - qa * qc;
			if (disc <= 0.0) {
				return met;
			}
			const double root = Math::sqrt(disc);
			in = (-qb - root) / qa;
			out = (-qb + root) / qa;
		} else if (qc > 0.0) {
			return met;
		}
		if (Math::abs(dn) > 1e-9) {
			const double t0 = -mn / dn;
			const double t1 = (len - mn) / dn;
			in = MAX(in, MIN(t0, t1));
			out = MIN(out, MAX(t0, t1));
		} else if (mn < 0.0 || mn > len) {
			return met;
		}
		if (out > in) {
			take(in, out);
		}
		return met;
	}

	static double _ball_hit(const Vector3 &p_a, const Vector3 &p_b, const Vector3 &p_centre, double p_radius) {
		const Vector3 d = p_b - p_a;
		const double dd = d.length_squared();
		if (dd < 1e-18) {
			return -1.0;
		}
		const Vector3 m = p_a - p_centre;
		const double b = m.dot(d);
		const double c = m.length_squared() - p_radius * p_radius;
		if (c <= 0.0) {
			return 0.0;
		}
		const double disc = b * b - dd * c;
		if (b > 0.0 || disc < 0.0) {
			return -1.0;
		}
		const double t = (-b - Math::sqrt(disc)) / dd;
		return t <= 1.0 ? t : -1.0;
	}

	static double _capsule_hit(const Vector3 &p_a, const Vector3 &p_b, const Vector3 &p_lo, const Vector3 &p_hi, double p_radius) {
		// The nearest of the cylinder between the ends and the balls at them.
		double best = -1.0;
		auto take = [&best](double t) {
			if (t >= 0.0 && (best < 0.0 || t < best)) {
				best = t;
			}
		};
		take(_ball_hit(p_a, p_b, p_lo, p_radius));
		take(_ball_hit(p_a, p_b, p_hi, p_radius));
		const Vector3 axis = p_hi - p_lo;
		const double len = axis.length();
		if (len < 1e-9) {
			return best;
		}
		const Vector3 n = axis / len;
		const Vector3 d = p_b - p_a;
		const Vector3 m = p_a - p_lo;
		const Vector3 dp = d - n * d.dot(n);
		const Vector3 mp = m - n * m.dot(n);
		const double qa = dp.length_squared();
		const double qb = mp.dot(dp);
		const double qc = mp.length_squared() - p_radius * p_radius;
		double t = -1.0;
		if (qc <= 0.0) {
			t = 0.0;
		} else if (qa > 1e-18) {
			const double disc = qb * qb - qa * qc;
			if (disc >= 0.0 && qb < 0.0) {
				t = (-qb - Math::sqrt(disc)) / qa;
			}
		}
		if (t >= 0.0 && t <= 1.0) {
			const double along = (m + d * t).dot(n);
			if (along >= 0.0 && along <= len) {
				take(t);
			}
		}
		return best;
	}

	~Walker() {
		if (deck_walker != nullptr) {
			memdelete(deck_walker);
		}
	}
	Walker() {}
	Walker(const Walker &) = delete;
	Walker &operator=(const Walker &) = delete;

	WalkerState step(const WalkerState &p_state, const WalkerInput &p_input, double p_dt) const {
		if (p_state.deck != 0) {
			return _aboard(p_state, p_input, p_dt);
		}
		const Vector3 up = up_at(p_state.position);
		const Vector3 north = transport(p_state.reference, up);
		const Vector3 east = north.cross(up);
		const double yaw = double(p_input.yaw);
		const Vector3 forward = north * PlanetDetMath::cos(yaw) + east * PlanetDetMath::sin(yaw);
		const Vector3 right = forward.cross(up);
		const double mx = CLAMP(double(p_input.move.x), -1.0, 1.0);
		const double my = CLAMP(double(p_input.move.y), -1.0, 1.0);
		Vector3 wish = forward * my + right * mx;
		if (wish.length_squared() > 1.0) {
			wish = wish.normalized();
		}
		if (p_state.flags & FLAG_NOCLIP) {
			// A DM's flight. Flown by its free camera, the input's aim is the velocity itself (a DM casts
			// nothing, so the aim is free): along the view, at the camera's speed, with no limit -- a DM
			// crosses a planet, or leaves it. Otherwise straight where it is steered, up by jump, down by
			// let-go, sprint four times faster.
			WalkerState out = p_state;
			if (p_input.aim.length_squared() > 0.0) {
				out.velocity = p_input.aim;
			} else {
				Vector3 fly = forward * my + right * mx + up * (((p_input.buttons & BUTTON_JUMP) ? 1.0 : 0.0) - ((p_input.buttons & BUTTON_DROP) ? 1.0 : 0.0));
				if (fly.length_squared() > 1.0) {
					fly = fly.normalized();
				}
				out.velocity = fly * ((p_input.buttons & BUTTON_SPRINT) ? fly_speed * 4.0 : fly_speed);
			}
			out.position = p_state.position + out.velocity * p_dt;
			out.mode = MODE_AIR;
			out.action = ACTION_NONE;
			out.action_ticks = 0;
			out.dash = 0;
			out.latch = p_input.buttons;
			out.reference = transport(p_state.reference, up_at(out.position));
			out.rotation = facing_rotation(forward, up);
			return out;
		}
		const uint16_t pressed = p_input.buttons & ~p_state.latch;
		const bool moving = wish.length_squared() > 1e-12;
		const bool sprinting = (p_input.buttons & BUTTON_SPRINT) && moving && !(p_state.flags & FLAG_EXHAUSTED);
		// Crouched, toggled by its press; a sprint or a jump stands it up (and a move, or leaving the ground,
		// below).
		bool crouched = (p_state.flags & FLAG_CROUCH) != 0;
		if (pressed & BUTTON_CROUCH) {
			crouched = !crouched;
		}
		if (sprinting || (pressed & BUTTON_JUMP)) {
			crouched = false;
		}
		// The water here. In it to the chest and more, it swims; to the shins, it wades.
		WalkerState out = p_state;
		uint8_t mode = p_state.mode;
		const bool swam = mode == MODE_SWIM || mode == MODE_DIVE;
		if (out.sea != out.sea_to) {
			// A step a tick while the waves bear it (0 to 1 in half a minute); at once while they do not.
			out.sea = !swam ? out.sea_to : uint16_t(out.sea < out.sea_to ? out.sea + 1 : out.sea - 1);
		}
		const Wet wet = wet_at(p_state.position, double(out.sea) / 1000.0, water.now());
		if (wet.on) {
			if (mode == MODE_GROUND && wet.over > swim_enter) {
				mode = MODE_SWIM;
			} else if ((mode == MODE_AIR || mode == MODE_GLIDE) && wet.over > 0.5 && wet.column > swim_enter) {
				mode = MODE_SWIM;
			}
		} else if (swam) {
			mode = MODE_AIR;
		}
		double run_speed = sprinting ? sprint_speed : (crouched ? crouch_speed : speed);
		if (wet.on && wet.over > wade_from) {
			run_speed *= 1.0 - (1.0 - wade_slowest) * MIN((wet.over - wade_from) / (swim_enter - wade_from), 1.0);
		}

		out.mode = mode;
		out.latch = p_input.buttons;
		// Poise refills after a rest without hits; focus all the time; cooldowns run down.
		if (out.poise_rest > 0) {
			--out.poise_rest;
		} else if (out.poise < poise_max) {
			out.poise = uint16_t(MIN(uint32_t(poise_max), uint32_t(out.poise) + poise_regen));
		}
		out.focus = uint16_t(MIN(uint32_t(focus_max), uint32_t(out.focus) + focus_regen));
		for (int k = 0; k < ABILITY_SLOTS; ++k) {
			if (out.cooldown[k] > 0) {
				--out.cooldown[k];
			}
		}
		const uint8_t pressed_abilities = p_input.abilities & ~p_state.ability_latch;
		out.ability_latch = p_input.abilities;
		// The input buffer: this tick's press, or one still waiting.
		const uint8_t pressed_intent = _intent(pressed, pressed_abilities);
		if (pressed_intent != INTENT_NONE) {
			out.buffer = pressed_intent;
			out.buffer_ticks = buffer_ticks;
		}
		const uint8_t intent = out.buffer_ticks > 0 ? out.buffer : uint8_t(INTENT_NONE);
		bool used_intent = false;
		// A climb jump is over once off the wall, however it left it.
		if (out.action == ACTION_CLIMB_JUMP && (p_state.mode != MODE_CLIMB || p_state.dash == 0)) {
			out.action = ACTION_NONE;
			out.action_ticks = 0;
		}
		bool spent = false;
		switch (mode) {
			case MODE_SWIM:
			case MODE_DIVE: {
				// A gun aimed or worked is swum with slowly, as it is walked with.
				const bool armed = moves().gun(p_state.weapon).is_gun() && p_state.action != ACTION_DEATH;
				const bool aims = armed && (p_input.buttons & BUTTON_AIM);
				const double steer = aims ? moves().get(ACTION_AIM).steer : (armed && _gun_move(p_state, p_state.action) ? move_of(p_state).steer : 1.0);
				const bool fast = sprinting && steer == 1.0;
				if (mode == MODE_SWIM) {
					spent = _swim(out, p_state, up, forward, right, wish * steer, mx * steer, my * steer, fast, pressed, p_input, wet, p_dt);
				} else {
					spent = _dive(out, p_state, up, forward, right, mx * steer, my * steer, fast, p_input, p_dt);
				}
				if (armed && (out.mode == MODE_SWIM || out.mode == MODE_DIVE)) {
					const Vector3 vh = p_state.velocity - up * p_state.velocity.dot(up);
					const Ground g{ up, forward, wish, vh, false, moving, p_input.aim, aims };
					used_intent = _gun_afloat(out, p_state, intent, g);
				}
			} break;
			case MODE_AIR:
				if ((pressed & BUTTON_JUMP) && p_state.velocity.dot(up) < glide_open_rise && _can_spend(p_state)) {
					out.mode = MODE_GLIDE;
					_glide(out, p_state, up, wish, p_dt);
					spent = _spend(out, glide_cost);
				} else {
					_air(out, p_state, up, wish * run_speed, p_dt);
				}
				break;
			case MODE_GLIDE:
				if ((pressed & (BUTTON_JUMP | BUTTON_DROP)) || !_can_spend(p_state)) {
					// Closed: falling again.
					out.mode = MODE_AIR;
					_air(out, p_state, up, wish * run_speed, p_dt);
				} else {
					_glide(out, p_state, up, wish, p_dt);
					spent = _spend(out, glide_cost);
				}
				break;
			case MODE_CLIMB:
				spent = _climb(out, p_state, forward, right, mx, my, pressed, p_dt);
				if (out.mode == MODE_CLIMB && wet.on && my < 0.0 && wet.over > swim_enter) {
					// Climbed down into the sea: off the face, afloat.
					out.position = out.position + out.normal * 0.45 - up * 0.4;
					out.mode = MODE_SWIM;
					out.normal = Vector3();
					out.action = ACTION_NONE;
					out.action_ticks = 0;
					out.dash = 0;
				}
				break;
			default: {
				const Vector3 vh = p_state.velocity - up * p_state.velocity.dot(up);
				const bool locked = (p_input.buttons & BUTTON_LOCK) && !sprinting;
				const Move &now = move_of(p_state);
				const Ground g{ up, forward, wish, vh, locked, moving, p_input.aim, (p_input.buttons & BUTTON_AIM) != 0 };
				const bool can_start = !now.committed() && intent != INTENT_NONE && _affords(out, intent, _intent_move(p_state, intent), 0)
						&& _castable(p_state, _intent_move(p_state, intent), g);
				if (!now.committed() && intent != INTENT_NONE && !can_start) {
					// Free to move but unable to pay, or to see where it would cast: the press is dropped, not
					// kept until stamina comes back -- the buffer is for presses a move is holding up.
					used_intent = true;
				}
				if (now.committed()) {
					// In a move: what a press may start part way through it (a cancel window), or on with it.
					const uint8_t next = _cancel_into(now, p_state, intent);
					if (next != ACTION_NONE && _affords(out, intent, next, _cancel_extra(now, p_state, intent)) && _castable(p_state, next, g)) {
						spent = _start_move(out, p_state, next, intent, _cancel_extra(now, p_state, intent), g, p_dt);
						used_intent = true;
					} else {
						_run_move(out, p_state, now, g, p_dt);
					}
				} else if (can_start) {
					spent = _start_move(out, p_state, _intent_move(p_state, intent), intent, 0, g, p_dt);
					used_intent = true;
				} else if (pressed & BUTTON_JUMP) {
					out.action = ACTION_NONE;
					out.action_ticks = 0;
					out.mode = MODE_AIR;
					out.velocity = _ease(vh, wish * run_speed, p_dt) + up * jump_speed;
					// From just above the ground, as letting go of a wall starts just off it: a path that
					// starts on the face stood on meets that face first wherever its back collides too (a
					// cliff's skin does, so the hollow inside of one can be climbed), and took it for a
					// ceiling, grabbing the top of the cliff from inside the rock.
					WalkerState launched = out;
					launched.position += up * 0.05;
					_air(out, launched, up, wish * run_speed, p_dt);
				} else if ((p_input.buttons & BUTTON_AIM) && moves().gun(p_state.weapon).is_gun() && (p_state.flags & FLAG_STOWED)) {
					// Aiming with the gun on the back: drawn first.
					spent = _start_move(out, p_state, moves().gun(p_state.weapon).draw, INTENT_STOW, 0, g, p_dt);
				} else if ((p_input.buttons & BUTTON_AIM) && moves().gun(p_state.weapon).is_gun()) {
					// Aiming, for as long as it is held: slow, facing the way of yaw (the camera's), crouched or not.
					const Move &aim = moves().get(ACTION_AIM);
					const Gun &gun = moves().gun(p_state.weapon);
					out.action = ACTION_AIM;
					out.action_ticks = p_state.action == ACTION_AIM ? uint8_t(MIN(255, p_state.action_ticks + 1)) : 1;
					_ground(out, p_state, up, _ease(vh, wish * (crouched ? crouch_speed : speed) * aim.steer, p_dt), p_dt);
					// Settling: 2 a tick standing, 1 moving, to its full; a hard turn (over SETTLE_TURN a tick) halves it.
					uint32_t settle = p_state.action == ACTION_AIM ? uint32_t(p_state.settle) + (moving ? 1u : 2u) : 0u;
					if (p_state.action == ACTION_AIM && _facing(p_state, up).dot(forward) < SETTLE_TURN_COS) {
						settle /= 2u;
					}
					out.settle = uint8_t(MIN(settle, uint32_t(MIN(255, 2 * int(gun.settle_ticks)))));
					// Where it is aimed, as it is aimed: the point under the crosshair (the input's aim), or ahead.
					out.aim = p_state.position + (p_input.aim.length_squared() > 1e-6 ? p_input.aim : forward * moves().get(gun.fire).range);
					if (out.mode == MODE_GROUND) {
						out.rotation = facing_rotation(forward, up);
					}
				} else if (p_input.buttons & BUTTON_BLOCK) {
					// Guarding, for as long as it is held: slow, facing the way of yaw.
					const Move &guard = moves().get(ACTION_BLOCK);
					out.action = ACTION_BLOCK;
					out.action_ticks = p_state.action == ACTION_BLOCK ? uint8_t(MIN(255, p_state.action_ticks + 1)) : 1;
					_ground(out, p_state, up, _ease(vh, wish * speed * guard.steer, p_dt), p_dt);
					if (out.mode == MODE_GROUND) {
						out.rotation = facing_rotation(forward, up);
					}
				} else {
					out.action = ACTION_NONE;
					out.action_ticks = 0;
					_ground(out, p_state, up, _ease(vh, wish * run_speed, p_dt), p_dt);
					if (sprinting && out.mode == MODE_GROUND) {
						spent = _spend(out, sprint_cost);
					}
					// Locked on: facing the target (yaw), whichever way it moves -- strafing.
					if (locked && out.mode == MODE_GROUND) {
						out.rotation = facing_rotation(forward, up);
					}
				}
			} break;
		}
		if (!decks.is_empty() && out.action != ACTION_DEATH) {
			_meet_decks(out, p_state, up, wish);
		}
		// A buffered press is used up by the move it started, or waits out its ticks.
		if (used_intent) {
			out.buffer = INTENT_NONE;
			out.buffer_ticks = 0;
		} else if (out.buffer_ticks > 0 && --out.buffer_ticks == 0) {
			out.buffer = INTENT_NONE;
		}
		// The ground's actions end off the ground; a climb jump is the wall's own (cleared above when it ends).
		const bool afloat = (out.mode == MODE_SWIM || out.mode == MODE_DIVE) && (out.action == ACTION_AIM || _gun_move(out, out.action));
		if (out.mode != MODE_GROUND && out.action != ACTION_NONE && out.action != ACTION_DEATH && !afloat && !(out.mode == MODE_CLIMB && out.action == ACTION_CLIMB_JUMP)) {
			out.action = ACTION_NONE;
			out.action_ticks = 0;
		}
		_rest(out, spent);
		if (out.action != ACTION_AIM) {
			out.settle = 0; // settled only while aiming
		}
		const Gun &held = moves().gun(out.weapon);
		const bool keeps_crouch = out.action == ACTION_NONE || out.action == ACTION_AIM ||
				(held.is_gun() && (out.action == held.fire || out.action == held.cycle || out.action == held.reload ||
						out.action == held.draw || out.action == held.stow));
		if (crouched && out.mode == MODE_GROUND && !swam && keeps_crouch) {
			out.flags |= FLAG_CROUCH;
		} else {
			out.flags &= ~FLAG_CROUCH;
		}
		if (out.deck == 0) {
			out.reference = transport(north, up_at(out.position));
		}
		return out;
	}


private:
	// ---------------------------------------------------------------- the water (planet-demo docs/SWIMMING.md)

	// A body in the water moved by `r_v` for a tick, its middle `p_lift` over its feet: stopped by what it meets and
	// slid along it, r_v with it. Whether anything was met, and its face.
	Vector3 _swum(const Vector3 &p_feet, const Vector3 &p_up, double p_lift, Vector3 &r_v, double p_dt, bool &r_met, Vector3 &r_face) const {
		r_met = false;
		Vector3 c = p_feet + p_up * p_lift;
		if (inside(c)) {
			Vector3 top;
			if (cast(c + p_up * 40.0, c, top)) {
				c = top + p_up * SWIM_RADIUS;
			}
		}
		for (int k = 0; k < 3; ++k) {
			const Vector3 d = r_v * p_dt;
			const double len = d.length();
			if (len < 1e-9) {
				break;
			}
			const Vector3 dir = d / len;
			Vector3 hit;
			Vector3 n;
			if (!cast(c, c + d + dir * SWIM_RADIUS, hit, &n)) {
				c += d;
				break;
			}
			if (n.length_squared() < 0.5) {
				n = surface_normal(hit, -dir);
			}
			r_met = true;
			r_face = n;
			if (k == 2) {
				r_v = Vector3();
				break;
			}
			// What goes into the face taken off, and a little out of it, so the next way along it is clear.
			r_v -= n * (MIN(r_v.dot(n), 0.0) * 1.02);
		}
		return c - p_up * p_lift;
	}

	// One tick on the surface. Held up by the water as by a spring, its velocity the water's when it is still: it
	// goes up and down with the waves, and a fall takes it under before it comes back up.
	bool _swim(WalkerState &r_out, const WalkerState &p_in, const Vector3 &p_up, const Vector3 &p_forward, const Vector3 &p_right, const Vector3 &p_wish, double p_mx, double p_my, bool p_sprinting, uint16_t p_pressed, const WalkerInput &p_input, const Wet &p_wet, double p_dt) const {
		const bool dead = p_in.action == ACTION_DEATH;
		r_out.mode = MODE_SWIM;
		r_out.normal = Vector3();
		r_out.flags &= ~FLAG_NO_GRAB;
		if (!dead && (p_pressed & (BUTTON_CROUCH | BUTTON_DROP | BUTTON_DODGE)) && p_wet.column > dive_room) {
			r_out.dash = dive_ticks;
			WalkerState from = p_in;
			from.dash = dive_ticks;
			return _dive(r_out, from, p_up, p_forward, p_right, p_mx, p_my, p_sprinting, p_input, p_dt);
		}
		r_out.dash = 0;
		const double rough = double(r_out.sea) / 1000.0;
		const Vector3 wish = dead ? Vector3() : p_wish;
		double vr = p_in.velocity.dot(p_up);
		Vector3 vh = p_in.velocity - p_up * vr;
		Vector3 dv = wish * (p_sprinting ? swim_sprint : swim_speed) + flow_at(p_in.position, rough, water.now()) - vh;
		// Fast into the water -- a dive off a cliff at a run -- it brakes harder than it can swim.
		const double most = MAX(swim_accel, vh.length() * 3.0) * p_dt;
		if (dv.length_squared() > most * most) {
			dv = dv.normalized() * most;
		}
		vh += dv;
		if (!body_feet.is_empty()) {
			vh = _round_bodies(p_in.position, p_up, vh, p_dt);
		}
		// The water where it is going, now, and where it is, a tick ago: how fast it bears it up.
		const double r = p_in.position.length();
		const Vector3 ahead = p_in.position + vh * p_dt;
		const Wet here = wet_at(ahead, rough, water.now());
		const Wet before = wet_at(p_in.position, rough, water.seconds_at(double(water.tick) - 1.0));
		const double surface = here.on ? here.surface : p_wet.surface;
		const double carried = here.on && before.on ? CLAMP((here.surface - before.surface) / p_dt, -14.0, 10.0) : 0.0;
		const double low = (surface - float_depth) - r; // how far under where it floats it is
		if (low < -float_depth - 0.4) {
			// Out of the water altogether: off the top of a wave.
			r_out.mode = MODE_AIR;
			r_out.velocity = vh + p_up * vr;
			return false;
		}
		// A storm's waves go up and down faster than anything falls; it is kept to them harder than its weight would.
		vr += CLAMP(swim_buoyancy * low + swim_damping * (carried - vr), -gravity * 2.5, carried > 2.0 ? swim_lift_most * 2.0 : swim_lift_most) * p_dt;
		vr = MIN(vr, MAX(carried, 0.0) + swim_rise_most);
		Vector3 v = vh + p_up * vr;
		bool met = false;
		Vector3 face;
		Vector3 feet = _swum(p_in.position, p_up, SWIM_CENTRE, v, p_dt, met, face);
		const bool moving = wish.length_squared() > 1e-6;
		if (moving) {
			r_out.rotation = facing_rotation(_turn_toward(_facing(p_in, p_up), wish.normalized(), p_up, 14.0), p_up);
		}
		if (met && moving && !(p_in.flags & (FLAG_EXHAUSTED | FLAG_NO_CLIMB)) && Math::abs(face.dot(p_up)) < COS_WALK && wish.dot(face) < -0.4) {
			// A wall, swum into: held, and climbed out of the water by.
			if (_grab(r_out, feet + p_up * 0.55, p_up, wish.normalized())) {
				return false;
			}
			r_out.mode = MODE_SWIM;
		}
		// The bed: stood on where it is shallow enough, kept off otherwise.
		Vector3 bed;
		if (cast(feet + p_up * 1.2, feet - p_up * 0.12, bed)) {
			const double bed_r = bed.length();
			if (surface - bed_r < swim_leave && surface_normal(bed, p_up).dot(p_up) >= COS_WALK) {
				r_out.mode = MODE_GROUND;
				r_out.position = bed;
				r_out.velocity = v - p_up * v.dot(p_up);
				return false;
			}
			if ((bed - feet).dot(p_up) > 0.0) {
				feet = bed;
				v -= p_up * MIN(v.dot(p_up), 0.0);
			}
		}
		r_out.position = feet;
		r_out.velocity = v;
		return p_sprinting && !dead ? _spend(r_out, swim_cost) : false;
	}

	struct Ground;

	// One of the moves of the gun it carries.
	static bool _gun_move(const WalkerState &p_state, uint8_t p_id) {
		const Gun &gun = moves().gun(p_state.weapon);
		return p_id != ACTION_NONE && gun.is_gun() && (p_id == gun.draw || p_id == gun.stow || p_id == gun.fire || p_id == gun.cycle || p_id == gun.reload);
	}

	// What the hands do with the gun in the water, the swimming done: drawn, aimed, fired, loaded and put away as on the
	// ground, by the same moves. Swum on with and not aimed, it goes on the back by itself: the arms are wanted.
	// Whether the press was used up.
	bool _gun_afloat(WalkerState &r_out, const WalkerState &p_in, uint8_t p_intent, const Ground &p_g) const {
		const Gun &gun = moves().gun(p_in.weapon);
		const Move &now = move_of(p_in);
		const bool at_it = _gun_move(p_in, p_in.action);
		const bool asks = p_intent == INTENT_LIGHT || p_intent == INTENT_RELOAD || p_intent == INTENT_STOW;
		uint8_t next = ACTION_NONE;
		if (asks) {
			const uint8_t id = at_it && now.committed() ? _cancel_into(now, p_in, p_intent) : _intent_move(p_in, p_intent);
			if (_gun_move(p_in, id) && _affords(r_out, p_intent, id, 0) && _castable(p_in, id, p_g)) {
				next = id;
			}
		}
		const bool used = next != ACTION_NONE || (asks && !(at_it && now.committed()));
		const bool stowed = (p_in.flags & FLAG_STOWED) != 0;
		uint8_t rest = 0;
		if (next == ACTION_NONE && !(at_it && now.committed())) {
			if (p_g.aiming && stowed) {
				next = gun.draw;
			} else if (!p_g.aiming && !stowed && p_g.moving) {
				rest = p_in.action == ACTION_NONE ? uint8_t(MIN(255, p_in.action_ticks + 1)) : 1;
				if (rest > gun_away_ticks) {
					next = gun.stow;
				}
			}
		}
		if (next != ACTION_NONE) {
			const Move &m = moves().get(next);
			r_out.action = next;
			r_out.action_ticks = 0;
			if (m.shape == SHAPE_SHOT) {
				(void)_let_fly(r_out, p_in, m, p_g, p_g.forward);
			}
			_work_gun(r_out, m);
		} else if (at_it && now.committed()) {
			r_out.action = p_in.action;
			r_out.action_ticks = p_in.action_ticks;
			_work_gun(r_out, now);
		} else if (p_g.aiming && !stowed) {
			r_out.action = ACTION_AIM;
			r_out.action_ticks = p_in.action == ACTION_AIM ? uint8_t(MIN(255, p_in.action_ticks + 1)) : 1;
			// Never as steady as standing, nor losing it to a turn of the water.
			uint32_t settle = p_in.action == ACTION_AIM ? uint32_t(p_in.settle) + 1u : 0u;
			if (p_in.action == ACTION_AIM && _facing(p_in, p_g.up).dot(p_g.forward) < SETTLE_TURN_COS) {
				settle /= 2u;
			}
			r_out.settle = uint8_t(MIN(settle, uint32_t(MIN(255, 2 * int(gun.settle_ticks)))));
			r_out.aim = p_in.position + (p_g.aim.length_squared() > 1e-6 ? p_g.aim : p_g.forward * moves().get(gun.fire).range);
		} else {
			r_out.action = ACTION_NONE;
			r_out.action_ticks = rest;
		}
		if (p_g.aiming) {
			r_out.rotation = facing_rotation(p_g.forward, p_g.up);
		}
		return used;
	}

	// One tick under water: along the way the camera looks (the input's aim) by the stick, up by jump, down by
	// crouch or let go; let be, it hangs there and hardly rises. For its first ticks, down, whatever is asked.
	bool _dive(WalkerState &r_out, const WalkerState &p_in, const Vector3 &p_up, const Vector3 &p_forward, const Vector3 &p_right, double p_mx, double p_my, bool p_sprinting, const WalkerInput &p_input, double p_dt) const {
		const bool dead = p_in.action == ACTION_DEATH;
		r_out.mode = MODE_DIVE;
		r_out.normal = Vector3();
		const Vector3 look = p_input.aim.length_squared() > 0.25 ? p_input.aim.normalized() : p_forward;
		Vector3 wish = dead ? Vector3() : look * p_my + p_right * p_mx + p_up * (((p_input.buttons & BUTTON_JUMP) ? 1.0 : 0.0) - ((p_input.buttons & (BUTTON_CROUCH | BUTTON_DROP)) ? 1.0 : 0.0));
		if (p_in.dash > 0) {
			r_out.dash = uint8_t(p_in.dash - 1);
			const Vector3 level = p_forward * p_my + p_right * p_mx;
			wish = (level * 0.6 - p_up).normalized();
		}
		if (wish.length_squared() > 1.0) {
			wish = wish.normalized();
		}
		const bool moving = wish.length_squared() > 1e-6;
		const double rough = double(r_out.sea) / 1000.0;
		const Wet was = wet_at(p_in.position, rough, water.now());
		Vector3 dv = (moving ? wish * (p_sprinting ? dive_sprint : dive_speed) : p_up * dive_rise) +
				flow_at(p_in.position, rough, water.now(), was.on ? was.over - float_depth : 0.0) - p_in.velocity;
		const double most = MAX(dive_accel, p_in.velocity.length() * 3.0) * p_dt;
		if (dv.length_squared() > most * most) {
			dv = dv.normalized() * most;
		}
		Vector3 v = p_in.velocity + dv;
		bool met = false;
		Vector3 face;
		Vector3 feet = _swum(p_in.position, p_up, SWIM_CENTRE, v, p_dt, met, face);
		// Kept off the bed.
		const Vector3 middle = feet + p_up * SWIM_CENTRE;
		Vector3 bed;
		if (cast(middle, middle - p_up * SWIM_RADIUS, bed)) {
			feet += p_up * (SWIM_RADIUS - (middle - bed).dot(p_up));
			v -= p_up * MIN(v.dot(p_up), 0.0);
		} else if (cast(middle, middle + p_up * SWIM_RADIUS, bed)) {
			// And off the ice over it: its middle against a floe's underside, it was held at the last of the slope down to it.
			feet -= p_up * (SWIM_RADIUS - (bed - middle).dot(p_up));
			v -= p_up * MAX(v.dot(p_up), 0.0);
		}
		const Vector3 level = wish - p_up * wish.dot(p_up);
		if (level.length_squared() > 0.01) {
			r_out.rotation = facing_rotation(_turn_toward(_facing(p_in, p_up), level.normalized(), p_up, 14.0), p_up);
		}
		r_out.position = feet;
		r_out.velocity = v;
		// Up again: it floats from where it would float.
		const Wet wet = wet_at(feet, double(r_out.sea) / 1000.0, water.now());
		if (!wet.on) {
			r_out.mode = MODE_AIR;
		} else if (r_out.dash == 0 && wet.over <= float_depth) {
			r_out.mode = MODE_SWIM;
		}
		return p_sprinting && !dead ? _spend(r_out, swim_cost) : false;
	}

	// ---------------------------------------------------------------- decks

	// A walker of a deck's own, for whoever is aboard one: its floor the deck, its down the deck's.
	mutable Walker *deck_walker = nullptr;

	// Off the deck, into the world's frame, with the deck's velocity.
	static void _leave_deck(WalkerState &r_out, const Deck &p_deck) {
		r_out.position = p_deck.xf.xform(r_out.berth);
		r_out.velocity = p_deck.xf.basis.xform(r_out.drift) + p_deck.velocity;
		r_out.reference = p_deck.xf.basis.xform(r_out.reference);
		r_out.deck = 0;
		r_out.berth = Vector3();
		r_out.drift = Vector3();
		r_out.flags &= ~FLAG_HELM;
	}

	// Onto it, at a place in its frame.
	void _board(WalkerState &r_out, const Deck &p_deck, const Vector3 &p_berth, const Vector3 &p_drift) const {
		r_out.deck = p_deck.id;
		r_out.berth = p_berth;
		r_out.drift = p_drift;
		r_out.mode = MODE_GROUND;
		r_out.normal = Vector3();
		r_out.dash = 0;
		r_out.flags &= ~FLAG_NO_GRAB;
		// Its own north, so that the two ends' yaws mean the same whatever each has the deck turned to.
		r_out.reference = Vector3(0, 0, -1);
		r_out.position = p_deck.xf.xform(p_berth);
		r_out.velocity = p_deck.velocity;
	}

	// This walker's own for one aboard `p_deck`: its floor the deck, its down the deck's, the others aboard where they
	// stand on it.
	Walker &_deck_walker(const Deck &p_deck) const {
		if (deck_walker == nullptr) {
			deck_walker = memnew(Walker);
		}
		Walker &w = *deck_walker;
		w.use_terrain = false;
		w.on_box = !p_deck.ship();
		w.box_x = p_deck.half_x;
		w.box_z = p_deck.half_z;
		w.space = p_deck.space;
		w.collision_mask = p_deck.mask;
		w.slides = p_deck.ship();
		w.uniform_down = Vector3(0, -1, 0);
		w.speed = speed;
		w.sprint_speed = sprint_speed;
		w.crouch_speed = crouch_speed;
		w.gravity = gravity > 0.0 ? gravity : 20.0; // where there is none outside, a ship makes its own
		w.jump_speed = jump_speed;
		w.can_climb = false;
		w.stamina_max = stamina_max;
		w.buffer_ticks = buffer_ticks;
		w.clear_bodies();
		for (uint32_t i = 0; i < body_feet.size(); ++i) {
			const bool with = i < body_decks.size() && body_decks[i] == p_deck.id;
			w.add_body(with ? body_berths[i] : p_deck.xf.xform_inv(body_feet[i]), body_radii[i], 0, Vector3(), p_deck.xf.basis.xform_inv(body_along[i]), body_tall[i]);
		}
		return w;
	}

	// A state aboard as its deck's walker has it. `p_xf` the deck's frame when the state was: where it looks and aims are
	// the world's, and turn with the deck only by being taken out of the frame they were put in.
	static WalkerState _in_deck(const WalkerState &p_state, const Transform3D &p_xf) {
		const Transform3D into = p_xf.affine_inverse(); // a rotation and a place: exact enough for bodies and aims
		WalkerState s = p_state;
		s.deck = 0;
		s.position = p_state.berth;
		s.velocity = p_state.drift;
		Vector3 way = into.basis.xform(p_state.rotation.xform(Vector3(0, 0, -1)));
		way.y = 0.0;
		s.rotation = way.length_squared() > 1e-8 ? facing_rotation(way.normalized(), Vector3(0, 1, 0)) : Quaternion();
		s.aim = into.xform(p_state.aim);
		s.sea = s.sea_to;
		return s;
	}

	// The first of the world -- its ground, its colliders, no ship -- going from a to b.
	bool _world_cast(const Vector3 &p_from, const Vector3 &p_to, Vector3 &r_on, Vector3 &r_normal) const {
		Vector3 a;
		Vector3 b;
		const bool ha = analytic_cast(p_from, p_to, a);
		const bool hb = physics_cast(p_from, p_to, b, &r_normal);
		if (hb && (!ha || b.distance_squared_to(p_from) < a.distance_squared_to(p_from))) {
			r_on = b;
			return true;
		}
		r_on = a;
		r_normal = up_at(a);
		return ha;
	}

	// Off a ship, and on the world's ground where that is a step away or less.
	void _off_ship(WalkerState &r_out, const Deck &p_deck) const {
		_leave_deck(r_out, p_deck);
		const Vector3 up = up_at(r_out.position);
		r_out.reference = transport(r_out.reference, up);
		if (r_out.velocity.dot(up) > 1.0) {
			return; // a jump
		}
		Vector3 on;
		Vector3 n;
		if (_world_cast(r_out.position + up * 1.2, r_out.position - up * (step_height + 0.15), on, n) && n.dot(up) >= COS_WALK) {
			r_out.position = on;
			r_out.mode = MODE_GROUND;
			r_out.velocity -= up * r_out.velocity.dot(up);
		}
	}

	// A tick aboard: the walker's own step, in the deck's frame.
	WalkerState _aboard(const WalkerState &p_state, const WalkerInput &p_input, double p_dt) const {
		const Deck *deck = deck_of(p_state.deck);
		if (deck == nullptr) {
			return p_state; // not here yet: held as it is (the server lets it go when it is gone)
		}
		Walker &w = _deck_walker(*deck);
		WalkerInput in = p_input;
		in.aim = deck->xf.basis.xform_inv(in.aim);
		WalkerState s = _in_deck(p_state, deck->was);
		const Vector3 oar = deck->helm;
		const uint16_t pressed = p_input.buttons & ~p_state.latch;
		WalkerState out;
		if (s.flags & FLAG_HELM) {
			// At the oar, the wheel: still, facing the way it goes, until it lets go or is struck.
			const Vector3 step = oar - s.position;
			const double reach = 2.5 * p_dt;
			WalkerInput still;
			still.buttons = p_input.buttons & ~uint16_t(BUTTON_JUMP | BUTTON_DODGE | BUTTON_LIGHT | BUTTON_HEAVY | BUTTON_BLOCK | BUTTON_AIM | BUTTON_CROUCH);
			out = w.step(s, still, p_dt);
			out.latch = p_input.buttons;
			out.position = step.length() <= reach ? oar : s.position + step.normalized() * reach;
			out.velocity = Vector3();
			out.rotation = Quaternion();
			// A ship rises by jump: only the key that took its wheel lets go of it.
			const uint16_t lets_go = deck->ship() ? uint16_t(BUTTON_USE) : uint16_t(BUTTON_USE | BUTTON_JUMP | BUTTON_DODGE | BUTTON_DROP);
			if ((pressed & lets_go) || out.action != ACTION_NONE || deck->taken) {
				out.flags &= ~FLAG_HELM;
			}
		} else {
			out = w.step(s, in, p_dt);
			if ((pressed & BUTTON_USE) && out.mode == MODE_GROUND && out.action == ACTION_NONE && !deck->taken && s.position.distance_to(oar) < HELM_REACH) {
				out.flags |= FLAG_HELM;
			}
		}
		out.deck = p_state.deck;
		out.berth = out.position;
		out.drift = out.velocity;
		out.rotation = deck->xf.basis.get_rotation_quaternion() * out.rotation;
		// Aimed at something off it, and not again this tick: that has not gone on with it.
		out.aim = out.aim == s.aim && deck->ship() && !deck->bounds.grow(ON_SHIP).has_point(s.aim) ? p_state.aim : deck->xf.xform(out.aim);
		if (deck->ship()) {
			bool off = false;
			if (out.mode != MODE_GROUND) {
				// In the air it is the ship's as long as there is some of the ship below it.
				Vector3 below;
				off = !deck->bounds.grow(DECK_ROOM).has_point(out.berth) ||
						!w.physics_cast(out.berth + Vector3(0, 0.3, 0), Vector3(out.berth.x, MIN(deck->bounds.position.y, out.berth.y) - 0.2, out.berth.z), below);
			} else if (!(out.flags & FLAG_HELM)) {
				// On a floor of it the world's ground comes up through: the foot of a ramp in a slope.
				const Vector3 feet = deck->xf.xform(out.berth);
				const Vector3 up = up_at(feet);
				Vector3 on;
				Vector3 n;
				off = (use_terrain && inside(feet + up * 0.1)) ||
						(physics_cast(feet + up * 1.2, feet + up * 0.1, on, &n) && n.dot(up) >= COS_WALK);
			}
			if (off) {
				_off_ship(out, *deck);
				return out;
			}
			out.position = deck->xf.xform(out.berth);
			out.velocity = deck->xf.basis.xform(out.drift) + deck->velocity;
			return out;
		}
		const bool over = Math::abs(out.berth.x) <= deck->half_x && Math::abs(out.berth.z) <= deck->half_z;
		if (out.mode != MODE_GROUND && (!over || out.berth.y < -0.3)) {
			_leave_deck(out, *deck);
			out.reference = transport(out.reference, up_at(out.position));
		} else {
			out.position = deck->xf.xform(out.berth);
			out.velocity = deck->xf.basis.xform(out.drift) + deck->velocity;
		}
		return out;
	}

	// A walker in the world by a ship: aboard once it stands on any of it, and pushed by what of it comes at it.
	// Returns whether it got on.
	bool _meet_ship(WalkerState &r_out, const WalkerState &p_in, const Vector3 &p_up, const Deck &p_d) const {
		const AABB room = p_d.bounds.grow(2.0);
		if (!room.has_point(p_d.xf.xform_inv(r_out.position)) && !room.has_point(p_d.was.xform_inv(p_in.position))) {
			return false;
		}
		const HashSet<RID> none;
		const Vector3 drift = p_d.xf.basis.xform_inv(r_out.velocity - p_d.velocity);
		Vector3 on;
		Vector3 n;
		if (r_out.mode == MODE_GROUND) {
			const Vector3 at = p_d.xf.xform_inv(r_out.position);
			if (space_cast(p_d.space, p_d.mask, none, at + Vector3(0, 0.3, 0), at - Vector3(0, 0.3, 0), on) && Math::abs(on.y - at.y) < 0.05) {
				_board(r_out, p_d, on, Vector3(drift.x, 0.0, drift.z));
				return true;
			}
		} else if (r_out.mode == MODE_AIR || r_out.mode == MODE_GLIDE) {
			// Its way through the ship's own frame, which may have come up to meet it.
			const Vector3 from = p_d.was.xform_inv(p_in.position) + Vector3(0, 0.05, 0);
			const Vector3 to = p_d.xf.xform_inv(r_out.position);
			if (space_cast(p_d.space, p_d.mask, none, from, to, on, &n) && n.y >= COS_WALK) {
				_board(r_out, p_d, on, Vector3(drift.x, 0.0, drift.z));
				return true;
			}
		}
		// Its hull, coming at the body: out of its way.
		const Vector3 from = p_d.was.xform_inv(p_in.position + p_up * body_middle);
		const Vector3 to = p_d.xf.xform_inv(r_out.position + p_up * body_middle);
		if (from.distance_squared_to(to) > 1e-10 && space_cast(p_d.space, p_d.mask, none, from, to + (to - from).normalized() * body_radius, on, &n)) {
			Vector3 out = p_d.xf.basis.xform(on + n * body_radius - to);
			const Vector3 way = p_d.xf.basis.xform(n);
			if (r_out.mode == MODE_GROUND) {
				out -= p_up * out.dot(p_up);
			}
			r_out.position += out;
			r_out.velocity += way * MAX(0.0, p_d.velocity.dot(way) - r_out.velocity.dot(way));
			if (r_out.mode == MODE_GROUND) {
				r_out.velocity -= p_up * r_out.velocity.dot(p_up);
			}
		}
		return false;
	}

	// After a tick of any other kind: landed on a deck, climbed onto one from the water or a shore, or kept off its
	// side and its underside.
	void _meet_decks(WalkerState &r_out, const WalkerState &p_in, const Vector3 &p_up, const Vector3 &p_wish) const {
		for (uint32_t i = 0; i < decks.size(); ++i) {
			const Deck &d = decks[i];
			if (d.ship()) {
				if (_meet_ship(r_out, p_in, p_up, d)) {
					return;
				}
				continue;
			}
			const Vector3 at = d.xf.xform_inv(r_out.position);
			const double beside = 0.35; // the hull's side meets the body's
			if (Math::abs(at.x) > d.half_x + beside || Math::abs(at.z) > d.half_z + beside || at.y > 0.3 || at.y < -4.0) {
				continue;
			}
			const bool over = Math::abs(at.x) <= d.half_x && Math::abs(at.z) <= d.half_z;
			const Vector3 berth(CLAMP(at.x, -(d.half_x - 0.3), d.half_x - 0.3), 0.0, CLAMP(at.z, -(d.half_z - 0.3), d.half_z - 0.3));
			if (r_out.mode == MODE_AIR || r_out.mode == MODE_GLIDE) {
				// The deck may have come up to meet it, so from a little under counts as from over it.
				const Vector3 was = d.xf.xform_inv(p_in.position);
				const Vector3 falling = d.xf.basis.xform_inv(r_out.velocity - d.velocity);
				if (over && at.y <= 0.02 && was.y > -0.35 && falling.y <= 0.0) {
					_board(r_out, d, Vector3(at.x, 0.0, at.z), Vector3(falling.x, 0.0, falling.z));
					return;
				}
				continue;
			}
			if (r_out.mode == MODE_DIVE) {
				// Under it: its middle kept a body's depth below the hull.
				const double under = at.y + SWIM_CENTRE + 0.9;
				if (under > 0.0) {
					r_out.position -= d.xf.basis.get_column(1) * under;
					r_out.velocity -= p_up * MAX(r_out.velocity.dot(p_up), 0.0);
				}
				continue;
			}
			if (r_out.mode != MODE_GROUND && r_out.mode != MODE_SWIM) {
				continue;
			}
			const double rise = -at.y; // the deck over the feet
			Vector3 toward = d.xf.basis.xform(berth - Vector3(at.x, 0.0, at.z));
			if (over) {
				toward = d.xf.origin - r_out.position;
			}
			toward -= p_up * toward.dot(p_up);
			const bool wanted = p_wish.length_squared() > 0.04 && toward.length_squared() > 1e-9 && p_wish.normalized().dot(toward.normalized()) > 0.35;
			if (rise > -0.3 && rise < (r_out.mode == MODE_SWIM ? BOARD_FROM_WATER : BOARD_FROM_LAND) && wanted && !(r_out.flags & FLAG_NO_CLIMB)) {
				_board(r_out, d, berth, Vector3());
				return;
			}
			if (rise > 0.0) {
				// Its side: out to it by the nearest way.
				const double x = d.half_x + beside - Math::abs(at.x);
				const double z = d.half_z + beside - Math::abs(at.z);
				Vector3 out;
				if (x < z) {
					out.x = at.x < 0.0 ? -x : x;
				} else {
					out.z = at.z < 0.0 ? -z : z;
				}
				out = d.xf.basis.xform(out);
				out -= p_up * out.dot(p_up);
				r_out.position += out;
			}
		}
	}

	// What a ground tick's input means for the move table.
	struct Ground {
		Vector3 up;
		Vector3 forward; // the way of yaw: the locked-on target's
		Vector3 wish; // the stick, in the ground plane, at most 1 long
		Vector3 vh; // the ground velocity
		bool locked;
		bool moving;
		Vector3 aim; // an aimed ability's or a shot's: offset from the position (WalkerInput::aim)
		bool aiming; // a gun held to the shoulder (BUTTON_AIM)
	};

	// Whether an aimed move (SHAPE_AREA) starting now could be cast: where it would land in sight of the
	// caster's eye. Any other move, always.
	bool _castable(const WalkerState &p_in, uint8_t p_id, const Ground &p_g) const {
		const Move &m = moves().get(p_id);
		if (m.shape == SHAPE_SHOT) {
			return p_g.aiming; // a shot only from the shoulder, for now: no hip fire (SHOOTER.md)
		}
		if (m.shape != SHAPE_AREA) {
			return true;
		}
		Vector3 flat;
		return can_cast_from(p_in.position, p_in.position + _landing(m, p_g.aim, p_g.up, _start_face(p_in, m, p_g), flat));
	}

	// The way a move starting now faces, before an aim turns it: a roll the stick's way, else the target
	// locked on, else the stick, else as it faced.
	Vector3 _start_face(const WalkerState &p_in, const Move &p_move, const Ground &p_g) const {
		if (p_move.root == ROOT_ROLL) {
			return p_g.moving ? p_g.wish.normalized() : _facing(p_in, p_g.up);
		}
		return p_g.locked ? p_g.forward : (p_g.moving ? p_g.wish.normalized() : _facing(p_in, p_g.up));
	}

	// What this tick's presses ask for, the strongest first: a dodge, an ability (the lowest slot), a
	// light, a heavy.
	static uint8_t _intent(uint16_t p_pressed, uint8_t p_abilities) {
		if (p_pressed & BUTTON_DODGE) {
			return INTENT_DODGE;
		}
		for (int k = 0; k < ABILITY_SLOTS; ++k) {
			if (p_abilities & (1u << k)) {
				return uint8_t(INTENT_ABILITY + k);
			}
		}
		if (p_pressed & BUTTON_LIGHT) {
			return INTENT_LIGHT;
		}
		if (p_pressed & BUTTON_HEAVY) {
			return INTENT_HEAVY;
		}
		if (p_pressed & BUTTON_RELOAD) {
			return INTENT_RELOAD;
		}
		if (p_pressed & BUTTON_STOW) {
			return INTENT_STOW;
		}
		return INTENT_NONE;
	}

	// The move an intent starts from where the walker is.
	static uint8_t _intent_move(const WalkerState &p_state, uint8_t p_intent) {
		const Gun &gun = moves().gun(p_state.weapon);
		if (gun.is_gun()) {
			// A gun's light press fires a chambered round, or works the action to chamber one; its reload
			// reloads. It has no heavy.
			if (p_intent == INTENT_LIGHT) {
				return (p_state.flags & FLAG_CHAMBERED) ? gun.fire : gun.cycle;
			}
			if (p_intent == INTENT_HEAVY) {
				return ACTION_NONE;
			}
		}
		switch (p_intent) {
			case INTENT_DODGE:
				return ACTION_DODGE;
			case INTENT_LIGHT:
				return move_of(p_state).kind == KIND_ATTACK ? move_of(p_state).next_light : ACTION_LIGHT;
			case INTENT_HEAVY:
				return ACTION_HEAVY;
			case INTENT_RELOAD:
				return gun.reload;
			case INTENT_STOW:
				return (p_state.flags & FLAG_STOWED) ? gun.draw : gun.stow;
			default:
				if (p_intent >= INTENT_ABILITY && p_intent < INTENT_ABILITY + ABILITY_SLOTS) {
					const uint8_t id = p_state.loadout[p_intent - INTENT_ABILITY];
					return moves().get(id).kind == KIND_ABILITY ? id : uint8_t(ACTION_NONE);
				}
				return ACTION_NONE;
		}
	}

	static uint8_t _intent_into(uint8_t p_intent) {
		switch (p_intent) {
			case INTENT_DODGE:
				return INTO_DODGE;
			case INTENT_LIGHT:
				return INTO_LIGHT;
			case INTENT_HEAVY:
				return INTO_HEAVY;
			case INTENT_RELOAD:
				return INTO_RELOAD;
			case INTENT_STOW:
				return INTO_STOW;
			default:
				return p_intent >= INTENT_ABILITY ? INTO_ABILITY : 0;
		}
	}

	// The cancel window of `p_move` open now for an intent, if any.
	static const MoveCancel *_window(const Move &p_move, const WalkerState &p_state, uint8_t p_intent) {
		const uint8_t into = _intent_into(p_intent);
		for (uint8_t i = 0; i < p_move.cancel_count && into != 0; ++i) {
			const MoveCancel &c = p_move.cancels[i];
			if ((c.into & into) && p_state.action_ticks >= c.from && p_state.action_ticks < c.to) {
				return &c;
			}
		}
		return nullptr;
	}

	static uint8_t _cancel_into(const Move &p_move, const WalkerState &p_state, uint8_t p_intent) {
		return _window(p_move, p_state, p_intent) != nullptr ? _intent_move(p_state, p_intent) : uint8_t(ACTION_NONE);
	}

	static uint16_t _cancel_extra(const Move &p_move, const WalkerState &p_state, uint8_t p_intent) {
		const MoveCancel *c = _window(p_move, p_state, p_intent);
		return c != nullptr ? c->extra_stamina : 0;
	}

	// Whether the move an intent asks for can be started: its stamina (plus a cancel's extra) with the
	// walker not exhausted, its focus, and an ability's slot off cooldown.
	bool _affords(const WalkerState &p_state, uint8_t p_intent, uint8_t p_id, uint16_t p_extra) const {
		const Move &m = moves().get(p_id);
		if (m.kind == KIND_NONE) {
			return false;
		}
		const uint32_t stamina = uint32_t(m.stamina) + p_extra;
		if (stamina > 0 && (p_state.stamina < stamina || (p_state.flags & FLAG_EXHAUSTED))) {
			return false;
		}
		if (p_state.focus < m.focus) {
			return false;
		}
		if (p_intent >= INTENT_ABILITY && p_intent < INTENT_ABILITY + ABILITY_SLOTS && p_state.cooldown[p_intent - INTENT_ABILITY] > 0) {
			return false;
		}
		// A gun's: a round to fire, one to chamber, room for more.
		const Gun &gun = moves().gun(p_state.weapon);
		if (gun.is_gun()) {
			const bool chambered = (p_state.flags & FLAG_CHAMBERED) != 0;
			const bool stowed = (p_state.flags & FLAG_STOWED) != 0;
			if (p_id == gun.draw) {
				return stowed;
			}
			if (p_id == gun.stow) {
				return !stowed;
			}
			if (stowed && (p_id == gun.fire || p_id == gun.cycle || p_id == gun.reload)) {
				return false; // on the back: drawn first
			}
			if (p_id == gun.fire) {
				return chambered && p_state.rounds > 0;
			}
			if (p_id == gun.cycle) {
				return !chambered && p_state.rounds > 0;
			}
			if (p_id == gun.reload) {
				return p_state.rounds < gun.capacity;
			}
		}
		return true;
	}

	// Starts a move: pays for it -- stamina, focus, an ability's cooldown -- faces the way it goes (an
	// aimed one toward its aim, else the target locked on, else the stick, else as it faced), and runs
	// its first tick. Returns whether it spent stamina.
	bool _start_move(WalkerState &r_out, const WalkerState &p_in, uint8_t p_id, uint8_t p_intent, uint16_t p_extra, const Ground &p_g, double p_dt) const {
		const Move &m = moves().get(p_id);
		r_out.action = p_id;
		r_out.action_ticks = 0;
		const uint32_t stamina = uint32_t(m.stamina) + p_extra;
		if (stamina > 0) {
			_spend(r_out, uint16_t(MIN(stamina, 65535u)));
		}
		r_out.focus = r_out.focus > m.focus ? uint16_t(r_out.focus - m.focus) : uint16_t(0);
		if (p_intent >= INTENT_ABILITY && p_intent < INTENT_ABILITY + ABILITY_SLOTS) {
			r_out.cooldown[p_intent - INTENT_ABILITY] = m.cooldown;
		}
		Vector3 face = _start_face(p_in, m, p_g);
		if (m.shape == SHAPE_SHOT) {
			face = _let_fly(r_out, p_in, m, p_g, face);
		}
		if (m.shape == SHAPE_AREA) {
			// Where it lands: the aim, flattened and kept within range; with none, straight ahead.
			Vector3 flat;
			r_out.aim = p_in.position + _landing(m, p_g.aim, p_g.up, face, flat);
			if (flat.length_squared() > 1e-6) {
				face = flat.normalized();
			}
		}
		return _begin(r_out, p_in, p_id, face, p_g, p_dt) || stamina > 0;
	}

	// A shot leaves the gun: the way the body faces for it.
	Vector3 _let_fly(WalkerState &r_out, const WalkerState &p_in, const Move &p_move, const Ground &p_g, const Vector3 &p_face) const {
		Vector3 face = p_face;
		// The point it is aimed through, as it was aimed (the path is cut at the range, not the point: drawn
		// back toward the feet along a true line, a point in the sky past the range came off the bent path,
		// and the shot curved up -- the user, 2026-12-05); with none, straight ahead at the muzzle's height.
		// The round leaves the gun.
		Vector3 off = p_g.aim;
		if (off.length_squared() < 1e-6) {
			off = p_face * p_move.range + p_g.up * muzzle_height;
		}
		r_out.aim = p_in.position + off;
		const Vector3 flat = off - p_g.up * off.dot(p_g.up);
		if (flat.length_squared() > 1e-6) {
			face = flat.normalized();
		}
		r_out.rounds = r_out.rounds > 0 ? uint8_t(r_out.rounds - 1) : uint8_t(0);
		r_out.flags &= ~FLAG_CHAMBERED;
		r_out.shot_settle = p_in.settle; // the server spreads the shot by it
		r_out.settle = 0;
		return face;
	}

	// A tick of a move's that has the gun at it, whatever carries the body meanwhile (_run_move's, on the ground).
	void _work_gun(WalkerState &r_out, const Move &p_move) const {
		r_out.action_ticks = uint8_t(MIN(255, r_out.action_ticks + 1));
		_gun_worked(r_out, p_move);
		if (r_out.action_ticks >= p_move.ticks) {
			r_out.action = ACTION_NONE;
			r_out.action_ticks = 0;
		}
	}

	void _gun_worked(WalkerState &r_out, const Move &p_move) const {
		// A gun's: its rounds in at load_at, one chambered at chamber_at.
		if (p_move.load_at != 0 && r_out.action_ticks == p_move.load_at) {
			const Gun &gun = moves().gun(r_out.weapon);
			const uint32_t room = gun.capacity > r_out.rounds ? uint32_t(gun.capacity - r_out.rounds) : 0u;
			r_out.rounds = uint8_t(r_out.rounds + MIN(room, uint32_t(gun.load)));
		}
		if (p_move.chamber_at != 0 && r_out.action_ticks == p_move.chamber_at && r_out.rounds > 0) {
			r_out.flags |= FLAG_CHAMBERED;
		}
		if (p_move.sling_at != 0 && r_out.action_ticks == p_move.sling_at) {
			const Gun &gun = moves().gun(r_out.weapon);
			if (r_out.action == gun.draw) {
				r_out.flags &= ~FLAG_STOWED;
			} else if (r_out.action == gun.stow) {
				r_out.flags |= FLAG_STOWED;
			}
		}
	}

	bool _begin(WalkerState &r_out, const WalkerState &p_in, uint8_t p_id, const Vector3 &face, const Ground &p_g, double p_dt) const {
		const Move &m = moves().get(p_id);
		WalkerState from = p_in;
		from.action = p_id;
		from.action_ticks = 0;
		from.rotation = facing_rotation(face, p_g.up);
		_run_move(r_out, from, m, p_g, p_dt, &face);
		return false;
	}

	// One tick of a move: steering, tracking and its own motion; over at its last tick. `p_along`, on the
	// tick it starts, is the way it goes.
	void _run_move(WalkerState &r_out, const WalkerState &p_in, const Move &p_move, const Ground &p_g, double p_dt, const Vector3 *p_along = nullptr) const {
		const uint8_t t = p_in.action_ticks;
		r_out.action = p_in.action;
		r_out.action_ticks = uint8_t(MIN(255, t + 1));
		Vector3 face = _facing(p_in, p_g.up);
		if (p_move.kind != KIND_REACTION && t < p_move.track_to) {
			// Tracking, through the windup: turned toward the target locked on, or the way the stick points.
			if (p_g.locked) {
				face = _turn_toward(face, p_g.forward, p_g.up, p_move.track_rate);
			} else if (p_g.moving) {
				face = _turn_toward(face, p_g.wish.normalized(), p_g.up, p_move.track_rate);
			}
		}
		const bool live_root = t >= p_move.root_from && t < p_move.root_to;
		Vector3 velocity;
		switch (p_move.root) {
			case ROOT_ROLL: {
				Vector3 along = p_along != nullptr ? *p_along : (p_g.vh.length_squared() > 1e-12 ? p_g.vh.normalized() : face);
				const double k = p_move.ticks > 0 ? double(t) / double(p_move.ticks) : 0.0;
				velocity = along * (p_move.root_speed + (p_move.root_end_speed - p_move.root_speed) * k);
			} break;
			case ROOT_BRAKE: {
				const double sp = p_g.vh.length();
				const double slower = MAX(0.0, sp - recoil_brake * p_dt);
				velocity = sp > 1e-9 ? p_g.vh * (slower / sp) : Vector3();
			} break;
			case ROOT_FACING:
				velocity = _ease(p_g.vh, p_g.wish * speed * p_move.steer + face * (live_root ? p_move.root_speed : 0.0), p_dt);
				break;
			default:
				velocity = _ease(p_g.vh, p_g.wish * speed * p_move.steer, p_dt);
				break;
		}
		_ground(r_out, p_in, p_g.up, velocity, p_dt);
		_gun_worked(r_out, p_move);
		if (r_out.mode == MODE_GROUND) {
			if (p_move.kind == KIND_REACTION) {
				r_out.rotation = p_in.rotation; // knocked back facing as it was
			} else if (p_move.root != ROOT_ROLL) {
				r_out.rotation = facing_rotation(face, p_g.up);
			}
		}
		if (r_out.action_ticks >= p_move.ticks && r_out.action != ACTION_DEATH) {
			r_out.action = ACTION_NONE;
			r_out.action_ticks = 0;
		}
	}

	// `p_from` turned about `p_up` toward `p_to` by at most `p_degrees` (0: all the way).
	static Vector3 _turn_toward(const Vector3 &p_from, const Vector3 &p_to, const Vector3 &p_up, double p_degrees) {
		if (p_degrees <= 0.0) {
			return p_to;
		}
		const double rate = p_degrees * (Math::PI / 180.0);
		const double c = PlanetDetMath::cos(rate);
		if (p_from.dot(p_to) >= c) {
			return p_to;
		}
		const Vector3 side = p_up.cross(p_from);
		const double s = PlanetDetMath::sin(rate) * (side.dot(p_to) >= 0.0 ? 1.0 : -1.0);
		return (p_from * c + side * s).normalized();
	}

	// The ground velocity eased toward the wished one: accelerating, or braking when the stick is let go
	// or turned against the way the body goes.
	Vector3 _ease(const Vector3 &p_velocity, const Vector3 &p_wish, double p_dt) const {
		const Vector3 dv = p_wish - p_velocity;
		const bool braking = p_wish.length_squared() < p_velocity.length_squared() || p_wish.dot(p_velocity) < 0.0;
		const double most = (braking ? ground_brake : ground_accel) * p_dt;
		if (dv.length_squared() <= most * most) {
			return p_wish;
		}
		return p_velocity + dv.normalized() * most;
	}

	// The way the body faces, flat on the ground.
	static Vector3 _facing(const WalkerState &p_state, const Vector3 &p_up) {
		Vector3 f = -Basis(p_state.rotation).get_column(2);
		f = f - p_up * f.dot(p_up);
		return f.length_squared() > 1e-12 ? f.normalized() : local_north(p_up);
	}

	bool _can_spend(const WalkerState &p_state) const {
		return p_state.stamina > 0 && !(p_state.flags & FLAG_EXHAUSTED);
	}

	// Spends stamina; empty, the walker is exhausted until it has refilled. Returns true (spent).
	bool _spend(WalkerState &r_out, uint16_t p_amount) const {
		r_out.stamina = p_amount >= r_out.stamina ? 0 : uint16_t(r_out.stamina - p_amount);
		if (r_out.stamina == 0) {
			r_out.flags |= FLAG_EXHAUSTED;
		}
		return true;
	}

	// After a tick: spent, rest starts again; rested, on the ground and not rolling, it refills.
	void _rest(WalkerState &r_out, bool p_spent) const {
		if (r_out.stamina > stamina_max) {
			r_out.stamina = stamina_max;
		}
		if (p_spent) {
			r_out.rest = stamina_rest_ticks;
			return;
		}
		if (r_out.rest > 0) {
			--r_out.rest;
			return;
		}
		if ((r_out.mode != MODE_GROUND && r_out.mode != MODE_SWIM) || r_out.action != ACTION_NONE) {
			return;
		}
		// Afloat it comes back half as fast.
		const uint32_t filled = uint32_t(r_out.stamina) + (r_out.mode == MODE_SWIM ? stamina_regen / 2 : stamina_regen);
		r_out.stamina = uint16_t(MIN(filled, uint32_t(stamina_max)));
		if (r_out.stamina == stamina_max) {
			r_out.flags &= ~FLAG_EXHAUSTED;
		}
	}

	// Under the glider: the fall eased to the sink, the horizontal velocity eased toward the stick's;
	// then the same path and landing as any flight.
	void _glide(WalkerState &r_out, const WalkerState &p_in, const Vector3 &p_up, const Vector3 &p_wish, double p_dt) const {
		double vr = p_in.velocity.dot(p_up) - gravity * p_dt;
		if (vr < -glide_sink) {
			vr = MIN(-glide_sink, p_in.velocity.dot(p_up) + glide_brake * p_dt);
		}
		Vector3 vh = p_in.velocity - p_up * p_in.velocity.dot(p_up);
		Vector3 dv = p_wish * glide_speed - vh;
		const double most = glide_accel * p_dt;
		if (dv.length_squared() > most * most) {
			dv = dv.normalized() * most;
		}
		vh += dv;
		_fly(r_out, p_in, p_up, vh + p_up * vr, vh, p_dt);
	}

	// Grabs whatever is in front of the body -- chest high first, then lower -- not what is at the feet:
	// under an overhang the feet are in the crease where it meets the ground, where the surface has no
	// one direction to climb.
	bool _grab(WalkerState &r_out, const Vector3 &p_feet, const Vector3 &p_up, const Vector3 &p_ahead) const {
		const double heights[3] = { 1.0, 0.6, 0.25 };
		for (int k = 0; k < 3; ++k) {
			const Vector3 from = p_feet + p_up * heights[k];
			Vector3 grip;
			if (cast(from, from + p_ahead * (body_radius + 0.5), grip)) {
				if (!climbable(grip) || (r_out.flags & FLAG_NO_CLIMB)) {
					return false;
				}
				r_out.mode = MODE_CLIMB;
				r_out.position = grip;
				r_out.velocity = Vector3();
				r_out.normal = surface_normal(grip, -p_ahead);
				r_out.rotation = facing_rotation(p_ahead, p_up);
				return true;
			}
		}
		return false;
	}

	// A velocity along the ground kept out of the other bodies: what would take it into one this tick
	// taken off, so it arrives touching and slides round, and one it overlaps pushed apart, over a tick
	// at most BODY_SEPARATE.
	Vector3 _round_bodies(const Vector3 &p_feet, const Vector3 &p_up, const Vector3 &p_velocity, double p_dt) const {
		Vector3 v = p_velocity;
		for (uint32_t i = 0; i < body_feet.size(); ++i) {
			// Of a long one, the part of it nearest.
			const Vector3 d = p_feet - nearest_along(body_feet[i], body_along[i], p_feet);
			const double dv = d.dot(p_up);
			if (dv > body_tall[i] || dv < -BODY_HEIGHT) {
				continue;
			}
			Vector3 dh = d - p_up * dv;
			const double reach = body_radius + body_radii[i];
			const double dist = dh.length();
			// Within a tick's travel of touching: closer than that, it arrives touching, not inside.
			if (dist >= reach + v.length() * p_dt + 0.02) {
				continue;
			}
			if (dist < 1e-6) {
				// Exactly on top of it: out the way it was going, or any way.
				dh = v.length_squared() > 1e-12 ? -v : Walker::local_north(p_up);
				dh -= p_up * dh.dot(p_up);
			}
			const Vector3 out = dh.normalized();
			const double into = v.dot(out);
			const double allowed = MAX(dist - reach, 0.0) / p_dt; // m/s of approach that just touches
			if (into < -allowed) {
				v -= out * (into + allowed);
			}
			const double overlap = reach - dist;
			if (overlap > 0.0) {
				v += out * MIN(overlap / p_dt, BODY_SEPARATE);
			}
		}
		return v;
	}

	void _ground(WalkerState &r_out, const WalkerState &p_in, const Vector3 &p_up, const Vector3 &p_velocity_in, double p_dt) const {
		const Vector3 p_velocity = body_feet.is_empty() ? p_velocity_in : _round_bodies(p_in.position, p_up, p_velocity_in, p_dt);
		// Still standing? The ground can be dug out from under a walker, or a platform end.
		Vector3 here;
		if (!cast(p_in.position + p_up * 0.3, p_in.position - p_up * 0.3, here)) {
			r_out.mode = MODE_AIR;
			r_out.velocity = Vector3();
			return;
		}
		r_out.position = here;
		r_out.velocity = Vector3();
		if (p_velocity.length_squared() == 0.0) {
			return;
		}
		Vector3 ahead = (p_velocity - p_up * p_velocity.dot(p_up)).normalized();
		Vector3 going = p_velocity;
		Vector3 next_feet = here + going * p_dt;
		// A wall in front, taller than a step: climb it, or be stopped by it.
		const Vector3 knee = here + p_up * step_height;
		Vector3 wall;
		Vector3 face;
		if (cast(knee, next_feet + p_up * step_height + ahead * body_radius, wall, &face)) {
			face -= p_up * face.dot(p_up);
			if (!slides || face.length_squared() < 0.1) {
				_grab(r_out, here, p_up, ahead);
				return;
			}
			// Along it instead, unless another is there too.
			face = face.normalized();
			const Vector3 along = p_velocity - face * p_velocity.dot(face);
			if (along.length_squared() < 0.04) {
				return;
			}
			ahead = (along - p_up * along.dot(p_up)).normalized();
			going = along;
			next_feet = here + going * p_dt;
			if (cast(knee, next_feet + p_up * step_height + ahead * body_radius, wall)) {
				return;
			}
		}
		// The ground under the next step.
		Vector3 next;
		if (!cast(next_feet + p_up * step_height, next_feet - p_up * 0.5, next)) {
			// Nothing within reach below: off the edge.
			r_out.mode = MODE_AIR;
			r_out.velocity = going;
			r_out.position = next_feet + p_up * 0.01;
			r_out.rotation = facing_rotation(ahead, p_up);
			return;
		}
		double slope = slope_between(here, next, p_up);
		if (Math::abs(slope) > walk_slope && Math::abs((next - here).dot(p_up)) <= step_height &&
				surface_normal(next, p_up).dot(p_up) >= COS_WALK) {
			// A stair or a kerb, up or down: a rise no taller than a step onto ground that is itself level
			// enough to walk. Steep over a step's short run, but walked, not climbed or fallen from.
			slope = 0.0;
		}
		if (slope > walk_slope) {
			// A slope too steep to walk up.
			if (!_grab(r_out, here, p_up, ahead) && climbable(next) && !(r_out.flags & FLAG_NO_CLIMB)) {
				r_out.mode = MODE_CLIMB;
				r_out.position = next;
				r_out.normal = surface_normal(next, -ahead);
				r_out.rotation = facing_rotation(ahead, p_up);
			}
			return;
		}
		if (slope < -walk_slope) {
			// The ground falls away more steeply than a walk: off the edge.
			r_out.mode = MODE_AIR;
			r_out.velocity = going;
			r_out.position = next_feet + p_up * 0.01;
			r_out.rotation = facing_rotation(ahead, p_up);
			return;
		}
		r_out.position = next;
		r_out.velocity = (next - p_in.position) / p_dt;
		r_out.rotation = facing_rotation(ahead, p_up);
	}

	void _air(WalkerState &r_out, const WalkerState &p_in, const Vector3 &p_up, const Vector3 &p_wish, double p_dt) const {
		const double vr = p_in.velocity.dot(p_up);
		Vector3 vh = p_in.velocity - p_up * vr;
		Vector3 dv = p_wish - vh;
		const double max_dv = air_accel * p_dt;
		if (dv.length_squared() > max_dv * max_dv) {
			dv = dv.normalized() * max_dv;
		}
		vh += dv;
		if (!body_feet.is_empty()) {
			vh = _round_bodies(p_in.position, p_up, vh, p_dt);
		}
		_fly(r_out, p_in, p_up, vh + p_up * (vr - gravity * p_dt), vh, p_dt);
	}

	// One tick of flight at velocity v (vh its horizontal part): along the path to wherever it first
	// meets something, and what that makes of the walker.
	void _fly(WalkerState &r_out, const WalkerState &p_in, const Vector3 &p_up, const Vector3 &v, const Vector3 &vh, double p_dt) const {
		const Vector3 from = p_in.position;
		// Inside the ground, however it got there: no path from in there meets anything, and the walker
		// would fall forever. Put it on the ground above it. Only when well in (5 cm): a walker standing
		// on the ground, as one is on the tick it jumps, is on its surface, and counted inside by a hair.
		if (has_analytic() && inside(from) && inside(from + p_up * 0.05)) {
			Vector3 top;
			if (cast(from + p_up * 50.0, from, top)) {
				r_out.mode = MODE_GROUND;
				r_out.position = top;
				r_out.velocity = vh;
				r_out.normal = Vector3();
				return;
			}
		}
		const Vector3 to = from + v * p_dt;
		if (vh.length_squared() > 1e-6) {
			r_out.rotation = facing_rotation(vh.normalized(), p_up);
		}
		Vector3 land;
		if (!cast(from, to, land)) {
			r_out.position = to;
			r_out.velocity = v;
			return;
		}
		// Landed this tick, where the path met the ground: a floor, a face, or -- jumping into one -- a
		// ceiling. The surface faces against the way we were going.
		const Vector3 land_up = up_at(land);
		const Vector3 n = surface_normal(land, v.length_squared() > 1e-12 ? -v.normalized() : land_up);
		if (n.dot(land_up) >= COS_WALK) {
			r_out.mode = MODE_GROUND;
			r_out.position = land;
			r_out.velocity = vh;
			r_out.normal = Vector3();
			r_out.flags &= ~FLAG_NO_GRAB;
		} else if (!(p_in.flags & (FLAG_NO_GRAB | FLAG_EXHAUSTED | FLAG_NO_CLIMB)) && climbable(land)) {
			r_out.mode = MODE_CLIMB;
			r_out.position = land;
			r_out.velocity = Vector3();
			r_out.normal = n;
			r_out.rotation = facing_rotation(face_forward(n, land_up, vh), land_up);
		} else {
			// Not holding on: slide down the face, keeping what of the velocity runs along it, just off
			// it so the next tick's path starts outside and can meet it again -- off along the face's
			// normal, or, where that is inside other ground, along its level part or straight up. Below
			// a ball's equator the normal points down, and where the ball is sunk into the ground the
			// step off it along that ended inside the ground: a path from inside it meets nothing, and the
			// walker fell through the planet (a slow climber let go there, out of stamina).
			r_out.mode = MODE_AIR;
			r_out.velocity = v - n * MIN(v.dot(n), 0.0);
			r_out.position = _outside(land, n, land_up);
		}
	}

	// A point just off a surface at p_on and outside all ground: off along p_normal, else its level part,
	// else straight up, else p_on itself.
	Vector3 _outside(const Vector3 &p_on, const Vector3 &p_normal, const Vector3 &p_up) const {
		if (!has_analytic()) {
			return p_on + p_normal * 0.02;
		}
		Vector3 level = p_normal - p_up * p_normal.dot(p_up);
		const Vector3 offs[3] = { p_normal, level.length_squared() > 1e-6 ? level.normalized() : p_up, p_up };
		for (int k = 0; k < 3; ++k) {
			const Vector3 q = p_on + offs[k] * 0.02;
			if (!inside(q)) {
				return q;
			}
		}
		return p_on;
	}

	// Climbing input. Forward is up the face -- up flattened onto it, whichever way the face leans, so on
	// an overhang's underside it climbs out toward the lip rather than back into the corner. Where up the
	// face stops meaning anything (a ceiling) forward becomes the camera's forward flattened onto it
	// instead, blended in as the face levels out. Right is the camera's right, flattened onto the face.
	static Vector3 climb_direction(const Vector3 &p_normal, const Vector3 &p_up, const Vector3 &p_forward, const Vector3 &p_right, double p_mx, double p_my) {
		const Vector3 u = p_up - p_normal * p_normal.dot(p_up);
		const Vector3 f = p_forward - p_normal * p_normal.dot(p_forward);
		const double ul = u.length();
		const double fl = f.length();
		const double w = CLAMP((ul - 0.2) / 0.3, 0.0, 1.0);
		Vector3 ahead = (ul > 1e-9 ? u / ul : Vector3()) * w + (fl > 1e-9 ? f / fl : Vector3()) * (1.0 - w);
		// Sideways is the climber's own right on the face (its up across its normal), as climbing games
		// take it -- the camera's right whenever the camera is behind it. The camera's right flattened onto
		// the face was nothing past an outside corner, where it points into the next face: a climber going
		// round one stopped dead on it.
		Vector3 side;
		if (ahead.length_squared() > 1e-12) {
			ahead = ahead.normalized();
			side = ahead.cross(p_normal).normalized();
			// The stick's right is the climber's left only with the camera in front of it, looking back at it.
			const Vector3 cam_side = p_right - p_normal * p_normal.dot(p_right);
			if (cam_side.length_squared() > 0.25 && cam_side.dot(side) < 0.0) {
				side = -side;
			}
		} else {
			side = p_right - p_normal * p_normal.dot(p_right);
			if (side.length_squared() > 1e-12) {
				side = side.normalized();
			}
		}
		return ahead * p_my + side * p_mx;
	}

	// Returns whether stamina was spent.
	bool _climb(WalkerState &r_out, const WalkerState &p_in, const Vector3 &p_forward, const Vector3 &p_right, double p_mx, double p_my, uint16_t p_pressed, double p_dt) const {
		const Vector3 here = p_in.position;
		const Vector3 up = up_at(here);
		Vector3 n = p_in.normal;
		if (n.length_squared() < 0.5) {
			n = up;
		}
		r_out.rotation = facing_rotation(face_forward(n, up, p_forward), up);
		if ((p_pressed & BUTTON_DROP) || (p_in.flags & FLAG_EXHAUSTED)) {
			// Let go -- or out of stamina, which lets go for you.
			r_out.mode = MODE_AIR;
			r_out.flags |= FLAG_NO_GRAB;
			r_out.dash = 0;
			r_out.position = here + n * 0.05;
			r_out.velocity = n;
			return false;
		}
		if ((p_pressed & BUTTON_JUMP) && p_my < 0.0) {
			// Jump with back held: leap off.
			r_out.mode = MODE_AIR;
			r_out.dash = 0;
			r_out.position = here + n * 0.05;
			r_out.velocity = up * jump_speed * 0.8 + n * 4.0;
			return false;
		}
		bool spent = false;
		if ((p_pressed & BUTTON_JUMP) && p_in.dash == 0 && p_in.stamina >= climb_jump_cost) {
			// A climb jump: a wind-up, then a lunge along the face, the way the stick points (onward if it
			// points nowhere). Its action says so to whoever draws it, here and on other machines.
			r_out.dash = dash_ticks + dash_windup;
			r_out.action = ACTION_CLIMB_JUMP;
			r_out.action_ticks = 0;
			spent = _spend(r_out, climb_jump_cost);
		}
		double my = p_my;
		double amount = MIN(Vector2(p_mx, p_my).length(), 1.0);
		double rate = climb_speed;
		if (r_out.dash > 0) {
			--r_out.dash;
			if (r_out.action == ACTION_CLIMB_JUMP && r_out.action_ticks < 255) {
				++r_out.action_ticks;
			}
			if (r_out.dash >= dash_ticks) {
				// Winding up: held still.
				amount = 0.0;
			} else {
				rate = dash_speed;
				if (amount < 1e-9) {
					my = 1.0;
				}
				amount = 1.0;
			}
			if (r_out.dash == 0 && r_out.action == ACTION_CLIMB_JUMP) {
				r_out.action = ACTION_NONE;
				r_out.action_ticks = 0;
			}
		}
		r_out.position = here;
		r_out.velocity = Vector3();
		Vector3 dir = climb_direction(n, up, p_forward, p_right, p_mx, my);
		if (amount < 1e-9 || dir.length_squared() < 1e-6) {
			return spent;
		}
		dir = dir.normalized();
		// On an underside -- under a hold, an overhang -- pushing on toward the wall it came up is climbing
		// up into the corner: out from under it is the way up, round its edge. Taken as onward into the
		// wall, a climber went onto the underside, back down the wall at the corner, up again, every
		// tick: rubber-banding 2 cm up and down for as long as the stick was held. Decided by the wall
		// being near along the way, not by flipping once, so it does not swing back a tick later; looking
		// out from under (a slab crawled along), forward is out already and nothing is met.
		// Turned out from under (below), it keeps on out while the stick says the same: beyond the probe's
		// reach the way pointed back at the wall, and the climber rocked there, 0.6 m out under a ceiling.
		const Vector3 was = p_in.velocity - n * n.dot(p_in.velocity);
		if (n.dot(up) < -0.5 && my > 0.0 && was.length() > 0.05 && was.normalized().dot(dir.normalized()) < -0.5) {
			dir = was.normalized() * dir.length();
		} else if (n.dot(up) < -0.5 && my > 0.0) {
			Vector3 corner;
			Vector3 corner_normal;
			if (cast(here + n * 0.02, here + n * 0.02 + dir * UNDERSIDE_WALL_REACH, corner, &corner_normal) &&
					corner_normal.length_squared() > 0.5 && Math::abs(corner_normal.normalized().dot(up)) < UNDERSIDE_WALL_LEVEL) {
				// Only the part of the way into the wall is turned away: along it, the climber goes on beside
				// the wall; pushed straight at it, out from under. Turned round whole, a climber under a
				// ceiling going along it and a little toward the wall went back and forth across the reach
				// of this probe, and nowhere.
				const Vector3 cn = corner_normal.normalized();
				const Vector3 along = dir - cn * MIN(dir.dot(cn), 0.0);
				dir = along.length() > 0.3 ? along.normalized() : -dir;
			}
		}
		if (p_in.dash == 0) {
			spent = _spend(r_out, climb_cost);
		}
		// Along the face, then back onto it -- in pieces no longer than a probe's reach is safe for.
		const double total = rate * amount * p_dt;
		const int pieces = int(Math::ceil(total / 0.1));
		Vector3 at = here;
		for (int k = 0; k < pieces; ++k) {
			const Vector3 target = at + dir * (total / pieces);
			Vector3 on;
			// Something across the way -- an inside corner, a slab's underside above a wall -- is the next
			// face: hold that. Checked along the path itself, just off the face, because a probe from a
			// point already inside a collider does not see that collider at all.
			Vector3 hit_normal;
			if (cast(at + n * 0.02, target + n * 0.02, on, &hit_normal)) {
				// Something shallow in the way -- a hold, a bump: no deeper than CLIMB_STEP out from the
				// face, the same face found again in front of it. Stepped onto, as a walker steps up a kerb,
				// rather than taken as the next face: its side faces turned a climber going sideways to
				// face along the wall, where its stick meant nothing, and it stopped dead against the first
				// hold it met. Only for a collider, which says which way its face faces.
				// The air it steps through must be clear -- out from the face, then along it at a step's
				// height -- or under a slab the probe starts inside it and finds the face behind.
				Vector3 over;
				Vector3 over_normal;
				Vector3 blocked;
				if (hit_normal.length_squared() > 0.5 && hit_normal.normalized().dot(dir) < -0.5 &&
						!cast(at + n * 0.02, at + n * CLIMB_STEP, blocked) &&
						!cast(at + n * CLIMB_STEP, target + n * CLIMB_STEP, blocked) &&
						cast(target + n * CLIMB_STEP, target - n * 0.1, over, &over_normal) &&
						over_normal.length_squared() > 0.5 && over_normal.normalized().dot(n) > 0.9 &&
						(over - at).dot(n) > 0.005) {
					at = over;
					continue;
				}
				// A collider says which way its face faces: take it -- at an inside corner the probes
				// straddle both faces and cannot. On the analytic ground, estimate it, guessing back along
				// the way we came and out from the old face: right for an inside corner and for the same
				// face curving into the path, which the old normal alone or -dir alone each gets wrong for
				// one of them.
				n = hit_normal.length_squared() > 0.5 ? hit_normal.normalized() : surface_normal(on, (n - dir).normalized());
				at = on;
				break;
			}
			if (!attach(target, n, dir, on)) {
				break; // nowhere to hold: stay where the last piece left us
			}
			n = surface_normal(on, n);
			at = on;
			const Vector3 next_dir = climb_direction(n, up_at(at), p_forward, p_right, p_mx, my);
			if (next_dir.length_squared() < 1e-6) {
				break;
			}
			dir = next_dir.normalized();
		}
		const Vector3 at_up = up_at(at);
		r_out.position = at;
		r_out.velocity = (at - p_in.position) / p_dt;
		r_out.normal = n;
		r_out.rotation = facing_rotation(face_forward(n, at_up, p_forward), at_up);
		// Over the top, or down at the bottom: walking again once the ground is gentle.
		if (n.dot(at_up) >= COS_CLIMB_EXIT) {
			r_out.mode = MODE_GROUND;
			r_out.normal = Vector3();
			r_out.dash = 0;
			// Over a top, mantle: step a body's width onto it, away from the wall just climbed, rather
			// than stand on the very lip.
			Vector3 wall = p_in.normal - at_up * p_in.normal.dot(at_up);
			if (wall.length_squared() > 0.25 && my > 0.0) {
				wall = wall.normalized();
				const Vector3 onto = at - wall * body_radius;
				Vector3 top;
				if (cast(onto + at_up * 0.3, onto - at_up * 0.5, top) && slope_between(at, top, at_up) > -walk_slope) {
					r_out.position = top;
				}
			}
		}
		return spent;
	}
};

} // namespace PlanetNet
