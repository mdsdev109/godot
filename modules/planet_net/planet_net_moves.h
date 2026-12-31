/**************************************************************************/
/*  planet_net_moves.h                                                    */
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

// Every attack, ability, dodge and hit reaction as a row of one table (planet-demo docs/COMBAT_DESIGN.md),
// played by one runner in the walker (Walker::_run_move). The server and every client compile the same
// table; its hash goes in the welcome, and a client whose table differs is refused rather than left
// mispredicting every move.
//
// Times are walker ticks at 30 Hz, counted from 0 on the tick a move starts; a window [from, to) covers
// the ticks from `from` up to but not including `to`. Speeds are m/s, distances m, angles degrees.

#include "core/math/planet_det_math.h"

#include <cstdint>
#include <cstring>

namespace PlanetNet {

// What the walker is doing on top of its mode: a move's id. The first nine are the actions from before
// the table, with their numbers; abilities start at 16.
enum WalkerAction : uint8_t {
	ACTION_NONE = 0,
	ACTION_DODGE = 1, // a committed roll along the ground
	// Combat (planet-demo docs/COMBAT.md). The two lights alternate along a combo, so a body on another
	// machine, which sees only the move, sees each swing start.
	ACTION_LIGHT = 2,
	ACTION_LIGHT_2 = 3,
	ACTION_HEAVY = 4,
	ACTION_BLOCK = 5, // the guard: lasts while it is held
	ACTION_STAGGER = 6, // hit hard: knocked back, no control (set by the server: Walker::recoil)
	ACTION_BLOCKED = 7, // a hit taken on the guard: pushed back a little
	ACTION_CLIMB_JUMP = 8, // a climb jump, a dyno (Walker::dash_windup, dash_ticks): the wall's, not the table's
	ACTION_FLINCH = 9, // hit, poise broken by a light blow: a short interruption
	ACTION_KNOCKDOWN = 10, // hit, poise broken by a crushing blow: on the floor
	ACTION_DEATH = 11, // health gone: down for good (whoever owns the body decides what follows)
	// Abilities: not the weapon's (COMBAT_DESIGN.md section 4). Slotted in WalkerState::loadout.
	ACTION_EMBER = 16, // an aimed burst on the ground: mobile, fragile
	ACTION_GUST = 17, // a cone that blows back what is in front: mobile, fragile
	ACTION_SLAM = 18, // the blade driven into the ground, crushing what is round: committed, armoured
	ACTION_THROW_ROCK = 19, // a rock thrown at where a target is: what an NPC has for one it cannot reach
	// Guns (planet-demo docs/SHOOTER.md): the weapon's, as the sword's swings were. A gun's fire, cycle and
	// reload are its row's (Gun); aiming is every gun's.
	ACTION_AIM = 20, // held: over the shoulder, slow, facing the way of yaw
	ACTION_FIRE_BOLT = 21, // a bolt-action shot, and the bolt worked after it
	ACTION_CYCLE_BOLT = 22, // the bolt worked alone: a round chambered after a cycle was cut short
	ACTION_RELOAD_BOLT = 23, // five rounds by a stripper clip
	ACTION_DRAW_GUN = 24, // the gun off the back into the hands (FLAG_STOWED cleared at its sling tick)
	ACTION_STOW_GUN = 25, // the gun onto the back (FLAG_STOWED set at its sling tick)
	// An animal's blows (planet-demo docs/WILDLIFE.md, "What they do in a fight"): it has no walker, so its server says when one lands
	// (PlanetNetServer::strike_with), and how hard for its size.
	ACTION_BITE = 26,
	ACTION_RAM = 27, // with its horns, its head or its fore feet: it knocks back
	ACTION_COUNT = 28,
};

// What the walker carries (WalkerState::weapon): what its light press and its aim do.
enum WeaponKind : uint8_t {
	WEAPON_SWORD = 0, // the light and heavy swings, the guard
	WEAPON_BOLT = 1, // the bolt-action rifle
	WEAPON_COUNT = 2,
};

// What a blow did to what it reached (Walker::strike; MSG_HIT).
enum HitResult : uint8_t {
	HIT_STRUCK = 1,
	HIT_BLOCKED = 2, // on the guard: stamina, no damage
	HIT_GUARD_BROKEN = 3, // on a guard without the stamina to hold it: staggered, no damage
	HIT_DODGED = 4, // through a dodge's untouchable ticks (or a body down)
	HIT_BACK = 5, // a weapon's blow in the back (Walker::from_behind): back_multiplier times its damage
	HIT_HEAD = 6, // a shot in the head zone (Walker::shot_body): the move's head_damage
};

enum MoveKind : uint8_t {
	KIND_NONE = 0, // not a move: no row
	KIND_ATTACK, // the weapon's
	KIND_DODGE,
	KIND_GUARD, // held, not timed: anything may start from it, as from standing
	KIND_REACTION, // done to the walker by a hit (Walker::recoil): no control
	KIND_ABILITY,
	KIND_WALL, // climbing's own (the climb jump); the ground's runner leaves it alone
	KIND_AIM, // held, not timed, like the guard: a gun's fire may start from it
	KIND_RELOAD, // a gun's: committed, but a dodge cuts it short, the rounds not yet in left out
};

// How a move moves the body on its own, on top of what the stick still may (Move::steer).
enum MoveRoot : uint8_t {
	ROOT_NONE = 0,
	ROOT_FACING, // a lunge along the way the body faces, eased into like the stick
	ROOT_ROLL, // along the way it started, at a speed easing from root_speed to root_end_speed (the dodge)
	ROOT_BRAKE, // what it was pushed with, braking at Walker::recoil_brake (a hit reaction)
};

// Where a move's hit lands.
enum HitShape : uint8_t {
	SHAPE_NONE = 0,
	SHAPE_ARC, // within reach of the body, within `arc` either side of its facing
	SHAPE_AROUND, // within `radius` of the body, all round
	SHAPE_AREA, // within `radius` of the aim point (WalkerState::aim), which is within `range` of the body
	SHAPE_SHOT, // the first body or surface on the shot's path from the muzzle through the aim point, out to
	//             `range` (Walker::shot_path: bent as the planet is drawn flattened)
};

// What a hit does to a body whose poise it breaks.
enum Reaction : uint8_t {
	REACT_NONE = 0,
	REACT_FLINCH,
	REACT_STAGGER,
	REACT_KNOCKDOWN,
};

// What a press can start, for cancel windows and the input buffer.
enum Intent : uint8_t {
	INTENT_NONE = 0,
	INTENT_LIGHT = 1,
	INTENT_HEAVY = 2,
	INTENT_DODGE = 3,
	INTENT_ABILITY = 4, // + the slot, 0..5: 4..9
	INTENT_RELOAD = 10,
	INTENT_STOW = 11, // the gun drawn if it is stowed, stowed if it is drawn
};
constexpr int ABILITY_SLOTS = 6;

enum CancelInto : uint8_t {
	INTO_LIGHT = 1,
	INTO_HEAVY = 2,
	INTO_DODGE = 4,
	INTO_ABILITY = 8,
	INTO_RELOAD = 16,
	INTO_STOW = 32,
};

struct MoveCancel {
	uint8_t into = 0; // CancelInto bits
	uint8_t from = 0;
	uint8_t to = 255;
	uint16_t extra_stamina = 0; // on top of what the move started costs (a dodge out of a swing)
};

struct Move {
	const char *name = "";
	uint8_t kind = KIND_NONE;
	uint8_t ticks = 0; // how long; 0 for the guard, held
	// What starting it costs.
	uint16_t stamina = 0;
	uint16_t focus = 0;
	uint16_t cooldown = 0; // ticks before its slot may start it again (abilities)

	// Steering: how much of the walk speed the stick still moves the body with; whether the legs keep
	// walking under it (drawn on the upper body only); and tracking -- until `track_to` the body may still
	// turn toward the locked-on target (or the stick, not locked), at most `track_rate` degrees a tick
	// (0: at once), and after that it holds the way it faces.
	double steer = 0.0;
	bool upper_body = false;
	uint8_t track_to = 0;
	double track_rate = 0.0;

	uint8_t root = ROOT_NONE;
	uint8_t root_from = 0;
	uint8_t root_to = 0;
	double root_speed = 0.0;
	double root_end_speed = 0.0;

	// Hits pass through the body in this window.
	uint8_t invulnerable_from = 0;
	uint8_t invulnerable_to = 0;
	// Poise: in this window the poise damage the body takes is less by `armour` (hyper-armour); a
	// fragile move is interrupted by any hit, its poise or not.
	uint16_t armour = 0;
	uint8_t armour_from = 0;
	uint8_t armour_to = 0;
	bool fragile = false;

	// Its hit, live in [hit_from, hit_to).
	uint8_t shape = SHAPE_NONE;
	uint8_t hit_from = 0;
	uint8_t hit_to = 0;
	double reach = 0.0; // SHAPE_ARC: from the body's centre to the target's surface
	double arc = 0.0; // SHAPE_ARC: degrees either side of the facing
	double radius = 0.0; // SHAPE_AROUND, SHAPE_AREA
	double range = 0.0; // SHAPE_AREA: how far from the body the aim point may be
	double height = 1.6; // a target's feet this far above or below still in it
	uint16_t damage = 0;
	uint16_t head_damage = 0; // SHAPE_SHOT: in the head zone instead of `damage`
	uint16_t poise_damage = 0;
	uint8_t reaction = REACT_NONE; // when poise breaks
	double push = 0.0; // m/s the struck body is knocked back with
	uint16_t guard_cost = 0; // stamina a guard spends taking it; without that much it breaks
	double guard_push = 0.0;

	// Cancel windows: what a press may start part way through it.
	MoveCancel cancels[4];
	uint8_t cancel_count = 0;
	uint8_t next_light = ACTION_LIGHT; // the light a light press continues the combo with

	// A gun's own: the tick a round is chambered by it (a fire's cycle, a cycle alone, a reload: 0 none),
	// and the tick a reload's rounds go in (0 none). Cut short before either, it did not happen.
	uint8_t chamber_at = 0;
	uint8_t load_at = 0;
	// Drawing and stowing: the tick the gun leaves the back for the hands (draw), or the hands for the back
	// (stow). Cut short before it, it did not.
	uint8_t sling_at = 0;

	bool hits() const { return shape != SHAPE_NONE; }
	bool committed() const { return kind == KIND_ATTACK || kind == KIND_DODGE || kind == KIND_REACTION || kind == KIND_ABILITY || kind == KIND_RELOAD; }
	bool held() const { return kind == KIND_GUARD || kind == KIND_AIM; }
	void cancel(uint8_t p_into, uint8_t p_from, uint8_t p_to = 255, uint16_t p_extra = 0) {
		if (cancel_count < 4) {
			cancels[cancel_count++] = MoveCancel{ p_into, p_from, p_to, p_extra };
		}
	}
};

// A gun: the moves its presses start and what it holds. One row per WeaponKind; the sword's is empty.
struct Gun {
	const char *name = "";
	uint8_t fire = ACTION_NONE;
	uint8_t cycle = ACTION_NONE;
	uint8_t reload = ACTION_NONE;
	uint8_t draw = ACTION_NONE;
	uint8_t stow = ACTION_NONE;
	uint8_t capacity = 0; // rounds in the gun
	uint8_t load = 0; // rounds a reload puts in at most (never short of them)
	// Settling (planet-demo docs/SHOOTER.md, "Settling and the glint"): aiming, the walker's settle builds 2 a tick
	// standing, 1 moving, to 2 * settle_ticks; a shot spreads from spread_max (just shouldered) to spread_min
	// (settled), radians, drawn by the server. `glint`: a settled aim shows a glint toward where it points -- the
	// gun's to say (the user, 2026-12-05: "customizable what the glint shows for ... default to shown for all").
	uint8_t settle_ticks = 15;
	double spread_max = 0.05;
	double spread_min = 0.0015;
	bool glint = true;
	// Travel (planet-demo docs/SHOOTER.md, "Travel time"): a shot's first `instant` metres are judged on the tick it is
	// fired, its targets where its shooter saw them; past that it is a bullet the server moves `speed` m/s along its
	// path, judged against what is there as it gets there. speed 0: all of it at once.
	double speed = 800.0;
	double instant = 100.0;
	// Metres of an animal's flesh its shot goes on through (Walker::shot_pierce): what it reaches in there it wounds.
	double pierce = 0.0;

	bool is_gun() const { return fire != ACTION_NONE; }
};

struct MoveTable {
	Move moves[ACTION_COUNT];
	Gun guns[WEAPON_COUNT];
	uint64_t hash = 0;

	const Move &get(uint8_t p_id) const { return moves[p_id < ACTION_COUNT ? p_id : 0]; }
	const Gun &gun(uint8_t p_weapon) const { return guns[p_weapon < WEAPON_COUNT ? p_weapon : 0]; }

	// The table. Timings were measured from the clips that draw the weapon's moves (docs/COMBAT.md);
	// abilities' are chosen, and the clips stretched to them (COMBAT_DESIGN.md section 4).
	static MoveTable build() {
		MoveTable t;
		Move &none = t.moves[ACTION_NONE];
		none.name = "none";

		// The dodge: a roll along the ground the way the stick points (or the body faces), easing from 7.5
		// to 3 m/s, about 3.3 m; hits pass through ticks 2-11. Rolled into a wall or a body it plays out
		// its ticks where it is, untouchable as ever (it used to end there, and a roll at an attacker
		// standing close lost its untouchable ticks); off an edge it ends, as every ground move does.
		Move &dodge = t.moves[ACTION_DODGE];
		dodge.name = "dodge";
		dodge.kind = KIND_DODGE;
		dodge.ticks = 18;
		dodge.stamina = 150;
		dodge.root = ROOT_ROLL;
		dodge.root_from = 0;
		dodge.root_to = 18;
		dodge.root_speed = 7.5;
		dodge.root_end_speed = 3.0;
		dodge.invulnerable_from = 2;
		dodge.invulnerable_to = 12;

		// The lights: 22 ticks, live 9-13. No lunge of their own: a swing moves the body only as the stick
		// does, at 0.3 of the walk speed, the legs walking under it (it had a 1.5 m/s lunge, and a body swung
		// standing still slid half a metre on planted feet). Tracking the target (or the stick) through the
		// windup, 20 degrees a tick, then committed to the way it faces. Late in one, the next of the combo
		// or a heavy; once past its live ticks, a dodge out of it, dearer, or an ability.
		const uint8_t lights[2] = { ACTION_LIGHT, ACTION_LIGHT_2 };
		for (uint8_t id : lights) {
			Move &m = t.moves[id];
			m.name = id == ACTION_LIGHT ? "light" : "light_2";
			m.kind = KIND_ATTACK;
			m.ticks = 22;
			m.stamina = 60;
			m.steer = 0.3;
			m.track_to = 9;
			m.track_rate = 20.0;
			m.shape = SHAPE_ARC;
			m.hit_from = 9;
			m.hit_to = 14;
			m.reach = 2.0;
			m.arc = 60.0;
			m.damage = 10;
			m.poise_damage = 35;
			m.reaction = REACT_FLINCH;
			m.push = 3.0;
			m.guard_cost = 80;
			m.guard_push = 2.0;
			m.cancel(INTO_LIGHT | INTO_HEAVY, 13);
			m.cancel(INTO_DODGE, 14, 255, 30);
			m.cancel(INTO_ABILITY, 14);
			m.next_light = id == ACTION_LIGHT ? ACTION_LIGHT_2 : ACTION_LIGHT;
		}

		// The heavy: 36 ticks, live 14-19, planted -- no lunge and no steering; tracking slower and only
		// through the windup; a dodge or an ability late in its recovery, a light at its very end.
		Move &heavy = t.moves[ACTION_HEAVY];
		heavy.name = "heavy";
		heavy.kind = KIND_ATTACK;
		heavy.ticks = 36;
		heavy.stamina = 150;
		heavy.track_to = 14;
		heavy.track_rate = 12.0;
		heavy.shape = SHAPE_ARC;
		heavy.hit_from = 14;
		heavy.hit_to = 20;
		heavy.reach = 2.4;
		heavy.arc = 80.0;
		heavy.damage = 25;
		heavy.poise_damage = 70;
		heavy.reaction = REACT_STAGGER;
		// Hyper-armour from late in the windup through the live ticks: a light's poise damage (35) taken
		// off whole, so a heavy trades through a light rather than being interrupted by it.
		heavy.armour = 40;
		heavy.armour_from = 10;
		heavy.armour_to = 20;
		heavy.push = 5.0;
		heavy.guard_cost = 220;
		heavy.guard_push = 3.0;
		heavy.cancel(INTO_DODGE, 22, 255, 40);
		heavy.cancel(INTO_ABILITY, 22);
		heavy.cancel(INTO_LIGHT, 28);

		// The guard: while held, slow, facing the way of yaw.
		Move &guard = t.moves[ACTION_BLOCK];
		guard.name = "guard";
		guard.kind = KIND_GUARD;
		guard.steer = 0.35;

		// Reactions: pushed, braking, no control.
		Move &stagger = t.moves[ACTION_STAGGER];
		stagger.name = "stagger";
		stagger.kind = KIND_REACTION;
		stagger.ticks = 20;
		stagger.root = ROOT_BRAKE;
		Move &blocked = t.moves[ACTION_BLOCKED];
		blocked.name = "blocked";
		blocked.kind = KIND_REACTION;
		blocked.ticks = 10;
		blocked.root = ROOT_BRAKE;

		// A flinch: a light blow broke the poise. Short: a third of a second.
		Move &flinch = t.moves[ACTION_FLINCH];
		flinch.name = "flinch";
		flinch.kind = KIND_REACTION;
		flinch.ticks = 9;
		flinch.root = ROOT_BRAKE;
		// Knocked down: a crushing blow broke the poise. A second and a half on the floor, untouchable once
		// down until getting up, so a body on the floor cannot be held there.
		Move &knockdown = t.moves[ACTION_KNOCKDOWN];
		knockdown.name = "knockdown";
		knockdown.kind = KIND_REACTION;
		knockdown.ticks = 45;
		knockdown.root = ROOT_BRAKE;
		knockdown.invulnerable_from = 10;
		knockdown.invulnerable_to = 40;

		// Dead: down, untouchable, no control, for as long as whoever owns the body leaves it so.
		Move &death = t.moves[ACTION_DEATH];
		death.name = "death";
		death.kind = KIND_REACTION;
		death.ticks = 255;
		death.root = ROOT_BRAKE;
		death.invulnerable_to = 255;

		Move &climb_jump = t.moves[ACTION_CLIMB_JUMP];
		climb_jump.name = "climb_jump";
		climb_jump.kind = KIND_WALL;

		// Abilities (COMBAT_DESIGN.md section 4): focus and a cooldown, not the weapon's. Each ability's
		// windup is long enough to be seen and answered through a connection's latency (section 7): 300 ms
		// or more for anything meant to be dodged on sight.

		// Ember Burst: a burst on the ground where it is aimed, up to 14 m off. Cast walking, at half
		// speed, the legs free; any hit interrupts it. Live 400 ms after it starts -- its area is drawn on
		// the ground for everyone from the first tick.
		Move &ember = t.moves[ACTION_EMBER];
		ember.name = "ember_burst";
		ember.kind = KIND_ABILITY;
		ember.ticks = 26;
		ember.focus = 300;
		ember.cooldown = 240;
		ember.steer = 0.5;
		ember.upper_body = true;
		ember.fragile = true;
		ember.shape = SHAPE_AREA;
		ember.hit_from = 12;
		ember.hit_to = 14;
		ember.radius = 2.5;
		ember.range = 14.0;
		ember.height = 2.5;
		ember.damage = 20;
		ember.poise_damage = 45;
		ember.reaction = REACT_STAGGER;
		ember.push = 3.0;
		ember.guard_cost = 120;
		ember.guard_push = 2.0;
		ember.cancel(INTO_DODGE, 14);
		ember.cancel(INTO_LIGHT | INTO_HEAVY, 18);

		// Gust: a cone 4 m deep in front that blows what it catches back 2-3 m. Quick and mobile, little
		// damage: for making room. Fragile.
		Move &gust = t.moves[ACTION_GUST];
		gust.name = "gust";
		gust.kind = KIND_ABILITY;
		gust.ticks = 18;
		gust.focus = 200;
		gust.cooldown = 180;
		gust.steer = 0.6;
		gust.upper_body = true;
		gust.fragile = true;
		gust.track_to = 6;
		gust.track_rate = 25.0;
		gust.shape = SHAPE_ARC;
		gust.hit_from = 6;
		gust.hit_to = 8;
		gust.reach = 4.0;
		gust.arc = 40.0;
		gust.height = 2.0;
		gust.damage = 5;
		gust.poise_damage = 30;
		gust.reaction = REACT_FLINCH;
		gust.push = 8.0;
		gust.guard_cost = 60;
		gust.guard_push = 5.0;
		gust.cancel(INTO_DODGE, 8);
		gust.cancel(INTO_LIGHT | INTO_HEAVY, 10);

		// Ground Slam: the blade driven into the ground, crushing everything within 2.4 m -- knocked down if
		// its poise breaks. Committed: no steering, tracking only through the windup, armoured through the
		// blow. Stamina as well as focus. (It leapt 2.3 m first; drawn by a swing clip, the body slid along
		// the ground on planted feet. The leap comes back with an animation that leaps.)
		Move &slam = t.moves[ACTION_SLAM];
		slam.name = "ground_slam";
		slam.kind = KIND_ABILITY;
		slam.ticks = 34;
		slam.stamina = 120;
		slam.focus = 250;
		slam.cooldown = 360;
		slam.track_to = 8;
		slam.track_rate = 15.0;
		slam.armour = 60;
		slam.armour_from = 6;
		slam.armour_to = 22;
		slam.shape = SHAPE_AROUND;
		slam.hit_from = 18;
		slam.hit_to = 21;
		slam.radius = 2.4;
		slam.height = 1.8;
		slam.damage = 30;
		slam.poise_damage = 90;
		slam.reaction = REACT_KNOCKDOWN;
		slam.push = 6.0;
		slam.guard_cost = 260;
		slam.guard_push = 4.0;
		slam.cancel(INTO_DODGE, 28);

		// Thrown Rock: lobbed at where its target is -- on a wall, on a ledge out of reach -- landing 1.2 m
		// round that point two thirds of a second later -- let go at tick 10, a third of a second in the air,
		// so it can be seen coming. What a bandit has for a target it cannot reach (Breath of the Wild's
		// answer to a climber); a blow that breaks a climber's poise knocks it off the wall (Walker::recoil),
		// and its poise damage always does. Planted; no focus, a short cooldown.
		Move &rock = t.moves[ACTION_THROW_ROCK];
		rock.name = "thrown_rock";
		rock.kind = KIND_ABILITY;
		rock.ticks = 30;
		rock.cooldown = 75;
		rock.track_to = 10; // turning toward it till the rock leaves the hand
		rock.track_rate = 20.0;
		rock.shape = SHAPE_AREA;
		rock.hit_from = 20;
		rock.hit_to = 22;
		rock.radius = 1.2;
		rock.range = 22.0;
		rock.height = 3.0;
		rock.damage = 8;
		rock.poise_damage = 70;
		rock.reaction = REACT_FLINCH;
		rock.push = 2.0;
		rock.guard_cost = 60;
		rock.guard_push = 1.5;
		rock.cancel(INTO_DODGE, 18);

		// An animal's, of one a metre high at the back: a larger one's take more (strike_with's `power`). The windup is its clip's.
		Move &bite = t.moves[ACTION_BITE];
		bite.name = "bite";
		bite.kind = KIND_ABILITY; // not an attack: nothing extra in the back of who runs from it
		bite.ticks = 30;
		bite.damage = 14;
		bite.poise_damage = 25;
		bite.reaction = REACT_FLINCH;
		bite.push = 1.5;
		bite.guard_cost = 90;
		bite.guard_push = 1.0;
		Move &ram = t.moves[ACTION_RAM];
		ram.name = "ram";
		ram.kind = KIND_ABILITY;
		ram.ticks = 30;
		ram.damage = 18;
		ram.poise_damage = 50;
		ram.reaction = REACT_STAGGER;
		ram.push = 5.0;
		ram.guard_cost = 160;
		ram.guard_push = 2.5;

		// Guns (planet-demo docs/SHOOTER.md). Aiming: held, over the shoulder, at 0.45 of the walk speed,
		// facing the way of yaw (the camera's) as the guard does. A shot starts from it.
		Move &aim = t.moves[ACTION_AIM];
		aim.name = "aim";
		aim.kind = KIND_AIM;
		aim.steer = 0.45;
		aim.upper_body = true;

		// The bolt-action shot: the round leaves on the tick it starts, judged along the shot's path to the
		// first body or surface (Walker::shot_path). Then the bolt is worked: a second, the round in the
		// chamber at tick 24, walking at the aim's pace. A dodge from tick 6 cuts the cycle short, and the
		// next press works the bolt alone (ACTION_CYCLE_BOLT) before it can fire. A head shot kills a bandit
		// (120); two body shots do. Its poise damage, 70, breaks a fresh poise (60): staggered.
		Move &fire = t.moves[ACTION_FIRE_BOLT];
		fire.name = "fire_bolt";
		fire.kind = KIND_ATTACK;
		fire.ticks = 30;
		fire.steer = 0.45;
		fire.upper_body = true;
		fire.shape = SHAPE_SHOT;
		fire.hit_from = 1; // the tick it started: the runner has counted it by the time the server judges
		fire.hit_to = 2;
		fire.range = 1500.0; // the user, 2026-12-05: 1.5 km
		fire.damage = 70;
		fire.head_damage = 200;
		fire.poise_damage = 70;
		fire.reaction = REACT_STAGGER;
		fire.push = 1.5;
		fire.chamber_at = 24;
		fire.cancel(INTO_DODGE, 6);
		fire.cancel(INTO_RELOAD, 24);

		Move &cycle = t.moves[ACTION_CYCLE_BOLT];
		cycle.name = "cycle_bolt";
		cycle.kind = KIND_ATTACK;
		cycle.ticks = 18;
		cycle.steer = 0.45;
		cycle.upper_body = true;
		cycle.chamber_at = 14;
		cycle.cancel(INTO_DODGE, 0);

		// The reload: five rounds by a clip, in at tick 40 of 54, and the bolt closed on the top one. A
		// dodge cuts it short; before tick 40, nothing went in. Rounds are never short: what costs is the time.
		Move &reload = t.moves[ACTION_RELOAD_BOLT];
		reload.name = "reload_bolt";
		reload.kind = KIND_RELOAD;
		reload.ticks = 54;
		reload.steer = 0.5;
		reload.upper_body = true;
		reload.load_at = 40;
		reload.chamber_at = 40;
		reload.cancel(INTO_DODGE, 0);

		// Drawing the gun off the back, and stowing it there: 0.4 s each (the user, 2026-12-05), upper body, walking at
		// most of the pace; a dodge cuts either short. Every gun's.
		Move &draw = t.moves[ACTION_DRAW_GUN];
		draw.name = "draw_gun";
		draw.kind = KIND_RELOAD;
		draw.ticks = 12;
		draw.steer = 0.8;
		draw.upper_body = true;
		draw.sling_at = 7;
		draw.cancel(INTO_DODGE, 0);
		Move &stow = t.moves[ACTION_STOW_GUN];
		stow.name = "stow_gun";
		stow.kind = KIND_RELOAD;
		stow.ticks = 12;
		stow.steer = 0.8;
		stow.upper_body = true;
		stow.sling_at = 9;
		stow.cancel(INTO_DODGE, 0);

		Gun &bolt = t.guns[WEAPON_BOLT];
		bolt.name = "bolt_rifle";
		bolt.fire = ACTION_FIRE_BOLT;
		bolt.cycle = ACTION_CYCLE_BOLT;
		bolt.reload = ACTION_RELOAD_BOLT;
		bolt.draw = ACTION_DRAW_GUN;
		bolt.stow = ACTION_STOW_GUN;
		bolt.capacity = 5;
		bolt.load = 5;
		bolt.settle_ticks = 15; // half a second standing
		bolt.spread_max = 0.05; // 5 m at 100 m, just shouldered
		bolt.spread_min = 0.0003; // 3 cm at 100 m, 45 cm at 1.5 km, settled
		bolt.glint = true;
		bolt.speed = 800.0; // 1.5 km in under 2 s
		bolt.instant = 100.0; // an eighth of a second: about a connection's lag
		bolt.pierce = 0.8; // through most animals from the side, not lengthways, nor to the middle of the largest
		t.guns[WEAPON_SWORD].name = "sword";

		t.hash = t.compute_hash();
		return t;
	}

	// FNV-1a over every field, written out one by one (not the struct's bytes, whose padding is
	// anything).
	uint64_t compute_hash() const {
		uint64_t h = 1469598103934665603ull;
		auto bytes = [&h](const void *p_data, size_t p_size) {
			const uint8_t *b = static_cast<const uint8_t *>(p_data);
			for (size_t i = 0; i < p_size; ++i) {
				h = (h ^ b[i]) * 1099511628211ull;
			}
		};
		auto u = [&bytes](uint64_t p_v) { bytes(&p_v, sizeof(p_v)); };
		auto d = [&bytes](double p_v) { bytes(&p_v, sizeof(p_v)); };
		for (const Move &m : moves) {
			bytes(m.name, std::strlen(m.name));
			u(m.kind);
			u(m.ticks);
			u(m.stamina);
			u(m.focus);
			u(m.cooldown);
			d(m.steer);
			u(m.upper_body);
			u(m.track_to);
			d(m.track_rate);
			u(m.root);
			u(m.root_from);
			u(m.root_to);
			d(m.root_speed);
			d(m.root_end_speed);
			u(m.invulnerable_from);
			u(m.invulnerable_to);
			u(m.armour);
			u(m.armour_from);
			u(m.armour_to);
			u(m.fragile);
			u(m.shape);
			u(m.hit_from);
			u(m.hit_to);
			d(m.reach);
			d(m.arc);
			d(m.radius);
			d(m.range);
			d(m.height);
			u(m.damage);
			u(m.poise_damage);
			u(m.reaction);
			d(m.push);
			u(m.guard_cost);
			d(m.guard_push);
			u(m.cancel_count);
			for (uint8_t i = 0; i < m.cancel_count; ++i) {
				u(m.cancels[i].into);
				u(m.cancels[i].from);
				u(m.cancels[i].to);
				u(m.cancels[i].extra_stamina);
			}
			u(m.next_light);
			u(m.head_damage);
			u(m.chamber_at);
			u(m.load_at);
			u(m.sling_at);
		}
		for (const Gun &g : guns) {
			bytes(g.name, std::strlen(g.name));
			u(g.fire);
			u(g.cycle);
			u(g.reload);
			u(g.draw);
			u(g.stow);
			u(g.capacity);
			u(g.load);
			u(g.settle_ticks);
			d(g.spread_max);
			d(g.spread_min);
			u(g.glint);
			d(g.speed);
			d(g.instant);
			d(g.pierce);
		}
		return h;
	}
};

inline const MoveTable &moves() {
	static const MoveTable table = MoveTable::build();
	return table;
}

} // namespace PlanetNet
