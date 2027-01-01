/**************************************************************************/
/*  planet_vessel.h                                                       */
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

// What players ride and steer together: a raft, a ship (planet-demo docs/SHIPS.md). `Vessel` is all a tick of one
// needs, `step_vessels` that tick: the server's, and every client's that is near it, run on the same state to the same
// place. The server sends it exactly in each snapshot.

#include "planet_float.h"
#include "planet_net_protocol.h"

namespace PlanetNet {

struct Vessel {
	uint64_t id = 0;
	uint16_t type = 0;
	Vector3 position;
	Quaternion rotation;
	Vector3 velocity;
	double spin = 0.0; // rad/s about up: what floats
	Vector3 whirl; // rad/s about its own axes: a ship
	double level = NAN; // FloatBody's. A ship: how far the sea has it, 0 to 1 (ShipBody::sea)
	uint8_t still = 0; // what floats: FloatBody's. A ship: 1 while it lies on something
	uint16_t sea = 0; // how rough the sea is round it, per mille
	uint64_t helmsman = 0; // who steers: 0 nobody, or somebody on another server
	Vector3 stick; // right, ahead, up; each -1 to 1
	double throttle = 0.0; // a ship's, 0 to 1: the speed ahead it is set to
	uint8_t keys = 0; // HelmKey bits, whoever steers holds down
	uint8_t locked = 0; // its controls stay as they are, whoever is at its helm or nobody: `kept` and `kept_twist`
	uint8_t key_was = 0; // the lock's key was down already
	uint8_t left = 0; // ticks nobody has steered it, not locked
	Vector3 kept;
	Vector3 kept_twist;
	Vector3 twist; // a ship's turning, about its own axes: nose up, nose left, leant left; each -1 to 1
	uint32_t stick_until = 0; // the last tick it is good for
	double knock = 0.0; // m/s it met something at this tick, the hardest: for whoever draws it, never sent

	bool held(uint32_t p_tick) const { return stick_until >= p_tick; }
	// Everything that is sent, equal.
	bool same(const Vessel &p_o) const {
		return id == p_o.id && type == p_o.type && position == p_o.position && rotation == p_o.rotation && velocity == p_o.velocity &&
				spin == p_o.spin && whirl == p_o.whirl && twist == p_o.twist && throttle == p_o.throttle && keys == p_o.keys && locked == p_o.locked &&
				key_was == p_o.key_was && left == p_o.left && kept == p_o.kept && kept_twist == p_o.kept_twist && (level == p_o.level || (Math::is_nan(level) && Math::is_nan(p_o.level))) && still == p_o.still && sea == p_o.sea &&
				helmsman == p_o.helmsman && stick == p_o.stick && stick_until == p_o.stick_until;
	}
};

// Ticks a stick is good for past the one it was held on: the next, and one more should its word be late.
constexpr uint32_t STICK_TICKS = 2;

// What a walker at a helm steers by. A client's word: anything may be in it.
inline double _stick_axis(double p_v) { return Math::is_finite(p_v) ? CLAMP(p_v, -1.0, 1.0) : 0.0; }
inline Vector3 helm_stick(const WalkerInput &p_input) {
	const double up = ((p_input.buttons & BUTTON_JUMP) ? 1.0 : 0.0) - ((p_input.buttons & BUTTON_CROUCH) ? 1.0 : 0.0);
	return Vector3(_stick_axis(p_input.move.x), _stick_axis(p_input.move.y), up);
}
enum HelmKey : uint8_t {
	HELM_STOP = 1, // the throttle shut at once
	HELM_LOCK = 2, // pressed: the controls locked as they are, or unlocked. Locked, no other does anything
};
inline uint8_t helm_keys(const WalkerInput &p_input) {
	if (!(p_input.buttons & BUTTON_TURN)) {
		return 0;
	}
	return ((p_input.buttons & BUTTON_DROP) ? HELM_STOP : 0) | ((p_input.buttons & BUTTON_LOCK) ? HELM_LOCK : 0);
}
inline Vector3 helm_turn(const WalkerInput &p_input) {
	if (!(p_input.buttons & BUTTON_TURN)) {
		return Vector3();
	}
	return Vector3(_stick_axis(p_input.aim.x), _stick_axis(p_input.aim.y), _stick_axis(p_input.aim.z));
}

inline void write_vessel(Writer &w, const Vessel &v) {
	w.u64(v.id);
	w.u16(v.type);
	w.f64(double(v.position.x));
	w.f64(double(v.position.y));
	w.f64(double(v.position.z));
	w.f64(double(v.rotation.x));
	w.f64(double(v.rotation.y));
	w.f64(double(v.rotation.z));
	w.f64(double(v.rotation.w));
	w.f64(double(v.velocity.x));
	w.f64(double(v.velocity.y));
	w.f64(double(v.velocity.z));
	w.f64(v.spin);
	w.f64(double(v.whirl.x));
	w.f64(double(v.whirl.y));
	w.f64(double(v.whirl.z));
	w.f64(v.level);
	w.u8(v.still);
	w.u16(v.sea);
	w.u64(v.helmsman);
	// The stick's and the twist's are the input's own floats, or a button's.
	w.f32(float(v.stick.x));
	w.f32(float(v.stick.y));
	w.f32(float(v.stick.z));
	w.f32(float(v.twist.x));
	w.f32(float(v.twist.y));
	w.f32(float(v.twist.z));
	w.f64(v.throttle);
	w.u8(v.keys);
	w.u8(v.locked);
	w.u8(v.key_was);
	w.u8(v.left);
	w.f32(float(v.kept.x));
	w.f32(float(v.kept.y));
	w.f32(float(v.kept.z));
	w.f32(float(v.kept_twist.x));
	w.f32(float(v.kept_twist.y));
	w.f32(float(v.kept_twist.z));
	w.u32(v.stick_until);
}

inline Vessel read_vessel(Reader &r) {
	Vessel v;
	v.id = r.u64();
	v.type = r.u16();
	v.position.x = r.f64();
	v.position.y = r.f64();
	v.position.z = r.f64();
	v.rotation.x = r.f64();
	v.rotation.y = r.f64();
	v.rotation.z = r.f64();
	v.rotation.w = r.f64();
	v.velocity.x = r.f64();
	v.velocity.y = r.f64();
	v.velocity.z = r.f64();
	v.spin = r.f64();
	v.whirl.x = r.f64();
	v.whirl.y = r.f64();
	v.whirl.z = r.f64();
	v.level = r.f64();
	v.still = r.u8();
	v.sea = r.u16();
	v.helmsman = r.u64();
	v.stick.x = r.f32();
	v.stick.y = r.f32();
	v.stick.z = r.f32();
	v.twist.x = r.f32();
	v.twist.y = r.f32();
	v.twist.z = r.f32();
	v.throttle = r.f64();
	v.keys = r.u8();
	v.locked = r.u8();
	v.key_was = r.u8();
	v.left = r.u8();
	v.kept.x = r.f32();
	v.kept.y = r.f32();
	v.kept.z = r.f32();
	v.kept_twist.x = r.f32();
	v.kept_twist.y = r.f32();
	v.kept_twist.z = r.f32();
	v.stick_until = r.u32();
	return v;
}

// Into another zone's frame, by a rigid transform.
inline void carry_vessel(Vessel &r_v, const Transform3D &p_carry) {
	const Basis turn = p_carry.basis.orthonormalized();
	r_v.position = p_carry.xform(r_v.position);
	r_v.velocity = turn.xform(r_v.velocity);
	r_v.rotation = (turn.get_quaternion() * r_v.rotation).normalized();
	r_v.level = NAN;
}

struct ShipBody {
	static constexpr double BOUNCE = 0.12; // of the speed it met something at, given back
	static constexpr double TURN_EASE = 0.9; // of its rate a second: how soon a turn is gathered
	static constexpr double TURN_STOP = 1.8; // and stopped. Less, and struck with its throttle open it was levered over round its bow
	static constexpr double THROTTLE_RATE = 0.6; // of the whole of it a second
	static constexpr double WHIRL_MOST = 1.2; // rad/s, struck
	static constexpr double RUB = 5.0; // m/s^2 the ground it lies on takes off it
	static constexpr double PUSH_MOST = 1.0; // m a tick, out of what it is in

	static double _toward(double p_from, double p_to, double p_most) {
		const double d = p_to - p_from;
		return Math::abs(d) <= p_most ? p_to : p_from + (d > 0.0 ? p_most : -p_most);
	}

	// One way it goes, brought toward the one steered.
	static double _going(double p_v, double p_want, double p_gather, double p_lose, double p_dt) {
		const bool gathers = p_want * p_v >= 0.0 && Math::abs(p_want) > Math::abs(p_v);
		return _toward(p_v, p_want, (gathers ? p_gather : p_lose) * p_dt);
	}

	// What it turns at in the world, rad/s: a ship about any axis, what floats about up.
	static Vector3 turning(const Vessel &p_v, const FloatShape &p_shape, const Vector3 &p_up) {
		return p_shape.ship ? Basis(p_v.rotation).xform(p_v.whirl) : p_up * p_v.spin;
	}

	static constexpr uint8_t LEFT_MOST = 30; // ticks without anyone at its helm before its throttle shuts: its pilot may be on their way from another server

	// The controls, a tick: `r_stick` and `r_twist` what it goes by. Ahead opens the throttle, astern shuts it, and it stays
	// where it is left for as long as there is anyone at the helm. Locked, all of it stays as it was.
	static void controls(Vessel &r_v, bool p_held, Vector3 &r_stick, Vector3 &r_twist, double p_dt) {
		r_stick = p_held ? r_v.stick : Vector3();
		r_twist = p_held ? r_v.twist : Vector3();
		const uint8_t keys = p_held ? r_v.keys : 0;
		if ((keys & HELM_LOCK) && !r_v.key_was) {
			r_v.locked = r_v.locked ? 0 : 1;
			r_v.kept = r_v.locked ? r_stick : Vector3();
			r_v.kept_twist = r_v.locked ? r_twist : Vector3();
		}
		if (p_held) {
			// Let go of only as far as somebody at the helm is known to have. A server held up leaves out ticks, in which nobody
			// steers, and goes on with the last it heard: L still down is then the same press, not another.
			r_v.key_was = (keys & HELM_LOCK) ? 1 : 0;
		}
		r_v.left = p_held || r_v.locked ? 0 : MIN(int(r_v.left) + 1, int(LEFT_MOST));
		if (r_v.locked) {
			r_stick = r_v.kept;
			r_twist = r_v.kept_twist;
		} else if (r_v.left >= LEFT_MOST) {
			r_v.throttle = 0.0;
		} else if (keys & HELM_STOP) {
			r_v.throttle = 0.0;
		} else if (p_held) {
			r_v.throttle = CLAMP(r_v.throttle + double(r_stick.y) * THROTTLE_RATE * p_dt, 0.0, 1.0);
		}
	}

	// Its throttle shut and its controls unlocked: it comes to a stop.
	static void let_go(Vessel &r_v) {
		r_v.throttle = 0.0;
		r_v.locked = 0;
		r_v.kept = Vector3();
		r_v.kept_twist = Vector3();
	}

	static constexpr double SEA_TAKES = 0.8; // a second, of all of it: how soon the sea has a ship let be in it
	static constexpr double SEA_LETS = 1.6; // and lets go of one steered up or down
	static constexpr double SEA_MOST = 2.4; // times its weight, what it is borne up with at the most: held under and let go, it does not leap
	static constexpr double SEA_FALLS = 12.0; // m/s^2 it falls with at the least, out of the water: it keeps to the back of a wave
	static constexpr double SEA_STILL = 6.0; // m over it, of sea that leaves half of the waves' going up and down
	static constexpr double SEA_STEEP = 0.3; // how far up or down its nose is, for its throttle to be that
	static constexpr double DEEP = 45.0; // m: no deeper bed is felt by the waves

	// The sea under its hull, a tick (planet-demo docs/SHIPS.md, "On the water"). It is a force and nothing else: of the water its
	// columns are in, up, and its weight down. `level` is how far the sea has it: all of it while nobody steers it up or down, none
	// once somebody does, or once there is no sea under it; what the flight computer holds (fly) is the rest. So there is no moment it is set
	// down or lifts off. Let be, and left in the air by a wave going from under it, it falls back in; taken off the water by whoever
	// steers it, nothing at all is done to it.
	static void sea(Vessel &r_v, const FloatShape &p_shape, const Walker &p_walker, const Vector3 &p_stick, double p_dt) {
		if (p_shape.columns.is_empty() || !p_walker.has_sea()) {
			return;
		}
		double has = Math::is_nan(r_v.level) ? 0.0 : r_v.level;
		const double rest = p_walker.field->get_sea_level_radius();
		const Vector3 up = p_walker.up_at(r_v.position);
		const Basis b(r_v.rotation);
		double bears = 0.0; // of its weight
		Vector3 tips; // m, the lever of it
		double rises = 0.0; // m/s, the water past it
		Vector3 rocks; // and round it
		double wet = 0.0; // m^2 of its columns
		bool over = false; // there is sea under it
		double across = 0.0;
		double along = 0.0;
		if (r_v.position.length() < rest + Walker::SEA_REACH + p_shape.reach) {
			const double rough = double(r_v.sea) / 1000.0;
			const double seconds = p_walker.water.now();
			const Vector3 whirl = b.xform(r_v.whirl);
			const Vector3 weight = b.xform(p_shape.weight);
			const double deep = rest - p_walker.bed_radius(up);
			const double upright = MIN(Math::abs(b.get_column(1).dot(up)), 1.0);
			const double aside = std::sqrt(1.0 - upright * upright);
			for (const FloatShape::Column &c : p_shape.columns) {
				const Vector3 arm = b.xform(Vector3(c.x, (c.low + c.high) * 0.5, c.z));
				const Vector3 at = r_v.position + arm;
				const Vector3 dir = at.normalized();
				const double depth = deep > DEEP ? deep : rest - p_walker.bed_radius(dir);
				if (depth <= 0.0) {
					continue;
				}
				over = true;
				double rise;
				const double top = p_walker.sea_top(dir, depth, rough, seconds, rise);
				// The deeper, the less the waves are felt.
				const double far = MAX(top - at.length() - (c.high - c.low), 0.0) / SEA_STILL;
				rise /= 1.0 + far * far;
				const double tall = (c.high - c.low) * upright + std::sqrt(c.area) * aside;
				const double under = CLAMP(0.5 + (top - at.length()) / tall, 0.0, 1.0);
				if (under <= 0.0) {
					continue;
				}
				const double share = c.area * (c.high - c.low) * under / p_shape.displaced;
				bears += share;
				tips += (arm - weight).cross(up) * share;
				// The water past it there, for what of it is in it: a deck of no height is not slammed as a hull is.
				const double in = c.area * MIN(under * 4.0, 1.0) * MIN((c.high - c.low) * 0.5, 1.0);
				const double past = rise * p_shape.follows - whirl.cross(arm).dot(up);
				const double x = c.x - p_shape.weight.x;
				const double z = c.z - p_shape.weight.z;
				rises += (rise - (r_v.velocity + whirl.cross(arm)).dot(up)) * in;
				rocks.x -= past * z * in;
				rocks.z += past * x * in;
				across += x * x * in;
				along += z * z * in;
				wet += in;
			}
		}
		// Whose it is. Locked, it goes on as it was steered: on the water, or through the tops of the waves.
		if (r_v.locked == 0) {
			const double nose = -b.get_column(2).dot(up);
			const bool steered = Math::abs(p_stick.z) > 0.01 || (r_v.throttle > 0.05 && Math::abs(nose) > SEA_STEEP);
			if (steered) {
				has = MAX(has - SEA_LETS * p_dt, 0.0);
			} else if (bears > 0.0) {
				has = MIN(has + SEA_TAKES * MIN(bears * 3.0, 1.0) * p_dt, 1.0);
			} else if (!over) {
				has = MAX(has - SEA_TAKES * p_dt, 0.0);
			}
		}
		r_v.level = has;
		if (bears > 0.0) {
			// Its way through the water, whoever's it is.
			const double speed = r_v.velocity.length();
			r_v.velocity -= r_v.velocity * MIN((0.05 + p_shape.sea_drag * speed) * MIN(bears, 1.0) * p_dt, MIN(1.0, 25.0 * p_dt / MAX(speed, 1e-6)));
		}
		if (has <= 0.0) {
			return;
		}
		// Wholly under, it comes up as it would lie: its bulk over its decks is not where its weight is trimmed for, and a high
		// stern would hang it by that.
		const double sunk = CLAMP((bears * p_shape.displaced / p_shape.whole - 0.7) / 0.3, 0.0, 1.0);
		tips = tips.lerp(b.get_column(1).cross(up) * (p_shape.steady * bears), sunk);
		const double most = bears > SEA_MOST ? SEA_MOST / bears : 1.0;
		double lift = (bears < 1.0 ? MAX(p_shape.weighs, SEA_FALLS) : p_shape.weighs) * (bears * most - 1.0);
		const Vector3 turn = b.xform_inv(tips) * (p_shape.weighs * most);
		Vector3 rocked(turn.x / p_shape.heft.x, 0.0, turn.z / p_shape.heft.z);
		if (wet > 0.0) {
			const double of = MIN(wet / p_shape.afloat_area, 1.0);
			lift += (2.0 - sunk) * p_shape.eases * p_shape.swing.y * (rises / wet) * of;
			rocked.x += 2.0 * p_shape.eases * p_shape.swing.x * (rocks.x / MAX(along, 0.1)) * of;
			rocked.z += 2.0 * p_shape.eases * p_shape.swing.z * (rocks.z / MAX(across, 0.1)) * of;
		}
		r_v.velocity += up * (lift * has * p_dt);
		r_v.whirl = (r_v.whirl + rocked * (has * p_dt)).limit_length(WHIRL_MOST);
	}

	// A tick of flight, on all six axes: pushed along any of its own three, turned about any of them. Ahead it goes as its
	// throttle is set; with that shut, astern as long as it is steered so. Any other way what it is not steered it loses,
	// turning and going both, and nothing levels it: which way is up is whoever steers' business.
	static void fly(Vessel &r_v, const FloatShape &p_shape, const Walker &p_walker, const Vector3 &p_stick, const Vector3 &p_twist, double p_dt) {
		const Basis b(r_v.rotation);
		// On the water (sea): up and down it goes as that has it, and so it rocks. Along it, it is held as ever: let be, it is moored.
		const double has = p_shape.columns.is_empty() || Math::is_nan(r_v.level) ? 0.0 : r_v.level;
		const Vector3 borne = has > 0.0 ? p_walker.up_at(r_v.position) * (r_v.velocity.dot(p_walker.up_at(r_v.position)) * has) : Vector3();
		Vector3 way = b.xform_inv(r_v.velocity - borne);
		way.x = _going(way.x, p_stick.x * p_shape.strafe, p_shape.lift, p_shape.grip, p_dt);
		way.y = _going(way.y, p_stick.z * p_shape.climb, p_shape.lift, p_shape.grip, p_dt);
		const double ahead = r_v.throttle > 0.0 ? r_v.throttle * p_shape.speed : MIN(double(p_stick.y), 0.0) * p_shape.back;
		way.z = -_going(-way.z, ahead, p_shape.accel, p_shape.brake, p_dt);
		const Vector3 rates(p_shape.pitch, p_shape.turn, p_shape.roll);
		for (int i = 0; i < 3; ++i) {
			if (r_v.still != 0 && p_twist[i] == 0.0) {
				continue; // held as it lies it would never be tipped flat by the ground it is set down on
			}
			const double let = i != 1 && p_twist[i] == 0.0 ? 1.0 - has : 1.0;
			r_v.whirl[i] = _going(r_v.whirl[i], p_twist[i] * rates[i], rates[i] * TURN_EASE, rates[i] * TURN_STOP * let, p_dt);
		}
		r_v.velocity = b.xform(way) + borne;
		const Vector3 from = r_v.position;
		r_v.position += r_v.velocity * p_dt;
		const double rate = r_v.whirl.length();
		if (rate > 0.0) {
			r_v.rotation = (r_v.rotation * Quaternion(r_v.whirl / rate, rate * p_dt)).normalized();
		}
		if (p_walker.gravity > 0.0) {
			// Round a planet straight on is along the ground, as it is drawn (planet-demo docs/FLATTENED_GROUND.md): level, it
			// stays level, and what is over it stays over it. Where nothing weighs anything there is no ground to go by.
			const Vector3 up = p_walker.up_at(from);
			const Vector3 new_up = p_walker.up_at(r_v.position);
			const Vector3 c = up.cross(new_up);
			const double d = up.dot(new_up);
			if (c.length_squared() > 0.0 && d > 0.0) {
				const Quaternion round = Quaternion(c.x, c.y, c.z, 1.0 + d).normalized();
				r_v.rotation = (round * r_v.rotation).normalized();
				r_v.velocity = round.xform(r_v.velocity);
			}
		}
	}

	// How far a ball at `p_at` is into the ground or a collider, and the way out of it.
	static double _into(const Walker &p_walker, const Vector3 &p_at, double p_radius, const Ref<SphereShape3D> &p_ball, Vector3 &r_out) {
		double deepest = 0.0;
		if (p_walker.use_terrain) {
			const Vector3 dir = p_at.normalized();
			const double r = p_at.length();
			double lid;
			double aside;
			const double over = r - p_walker.ground_under(dir, r, lid);
			if (lid - r < p_radius) {
				deepest = p_radius - (lid - r); // Up against the underside of a floe.
				r_out = -dir;
			}
			if (over < p_radius) {
				Vector3 a;
				Vector3 b;
				Walker::tangents(dir, Walker::local_north(dir), a, b);
				const double e = MAX(p_radius * 0.5, 0.5);
				const double ga = p_walker.ground_under((p_at + a * e).normalized(), r, aside) - p_walker.ground_under((p_at - a * e).normalized(), r, aside);
				const double gb = p_walker.ground_under((p_at + b * e).normalized(), r, aside) - p_walker.ground_under((p_at - b * e).normalized(), r, aside);
				const Vector3 n = (dir * (2.0 * e) - a * ga - b * gb).normalized();
				const double depth = p_radius - over * n.dot(dir);
				if (depth > deepest) {
					deepest = depth;
					r_out = n;
				}
			}
		}
		if (p_walker.space.is_valid() && PhysicsServer3D::get_singleton() != nullptr) {
			PhysicsDirectSpaceState3D *state = PhysicsServer3D::get_singleton()->space_get_direct_state(p_walker.space);
			if (state != nullptr) {
				PS3DT::ShapeParameters params;
				params.shape_rid = p_ball->get_rid();
				params.transform = Transform3D(Basis(), p_at);
				params.exclude = p_walker.exclude;
				params.collision_mask = p_walker.collision_mask;
				PS3DT::ShapeRestInfo info;
				if (state->rest_info(params, &info)) {
					Vector3 n = info.normal;
					const Vector3 d = p_at - info.point;
					if (n.length_squared() < 0.5) {
						n = d.length_squared() > 1e-9 ? d.normalized() : p_walker.up_at(p_at);
					}
					const double depth = p_radius - d.dot(n);
					if (depth > deepest) {
						deepest = depth;
						r_out = n;
					}
				}
			}
		}
		return deepest;
	}

	// How hard it is to turn, for its weight.
	static double _heft(const FloatShape &p_shape) {
		return MAX(p_shape.around() * p_shape.around() * 0.4, 0.25);
	}
	// The turn a push `p_n` at `p_arm` from its middle gives it: any way at all a ship, what floats only about up.
	static Vector3 _lever(const FloatShape &p_shape, const Vector3 &p_up, const Vector3 &p_arm, const Vector3 &p_n) {
		const Vector3 t = p_arm.cross(p_n);
		return p_shape.ship ? t : p_up * p_up.dot(t);
	}
	// How far what a push of 1 m/s is made at gives way: more, the further from its middle.
	static double _gives(const FloatShape &p_shape, const Vector3 &p_up, const Vector3 &p_arm, const Vector3 &p_n) {
		return 1.0 + _lever(p_shape, p_up, p_arm, p_n).length_squared() / _heft(p_shape);
	}
	static void _pushed(Vessel &r_v, const FloatShape &p_shape, const Vector3 &p_up, const Vector3 &p_arm, const Vector3 &p_n, double p_dv) {
		r_v.velocity += p_n * p_dv;
		const Vector3 turn = _lever(p_shape, p_up, p_arm, p_n) * (p_dv / _heft(p_shape));
		if (p_shape.ship) {
			r_v.whirl = (r_v.whirl + Basis(r_v.rotation).xform_inv(turn)).limit_length(WHIRL_MOST);
		} else {
			r_v.spin = CLAMP(r_v.spin + p_up.dot(turn), -WHIRL_MOST, WHIRL_MOST);
		}
	}

	// Kept out of the ground and whatever is built on it, its speed into them taken off and a little given back.
	static void meet_world(Vessel &r_v, const FloatShape &p_shape, const Walker &p_walker, double p_dt) {
		const Vector3 up = p_walker.up_at(r_v.position);
		bool lies = false;
		r_v.still = 0;
		for (uint32_t i = 0; i < p_shape.hull.size(); ++i) {
			const Vector4 &h = p_shape.hull[i];
			const Vector3 arm = Basis(r_v.rotation).xform(Vector3(h.x, h.y, h.z));
			Vector3 n;
			const double depth = _into(p_walker, r_v.position + arm, h.w, p_shape.balls[i], n);
			if (depth <= 0.0) {
				continue;
			}
			r_v.position += n * MIN(depth, PUSH_MOST);
			const Vector3 at = arm - n * h.w;
			const double closing = -(r_v.velocity + turning(r_v, p_shape, up).cross(at)).dot(n);
			if (closing > 0.0) {
				r_v.knock = MAX(r_v.knock, closing);
				_pushed(r_v, p_shape, up, at, n, closing * (closing > 1.0 ? 1.0 + BOUNCE : 1.0) / _gives(p_shape, up, at, n));
			}
			lies = lies || n.dot(up) > 0.7;
		}
		if (lies) {
			r_v.still = 1;
			const Vector3 level = r_v.velocity - up * r_v.velocity.dot(up);
			const double was = level.length();
			if (was > 0.0) {
				r_v.velocity -= level * (MIN(RUB * p_dt, was) / was);
			}
			r_v.whirl -= r_v.whirl * MIN(p_dt, 1.0);
		}
	}

	// Two of them, one a ship: apart, each by the other's share of the weight.
	static void meet(Vessel &r_a, const FloatShape &p_a, Vessel &r_b, const FloatShape &p_b, const Walker &p_walker) {
		const double near = p_a.around() + p_b.around();
		if (r_a.position.distance_squared_to(r_b.position) > near * near) {
			return;
		}
		const Vector3 up = p_walker.up_at(r_a.position);
		const Basis ta(r_a.rotation);
		const Basis tb(r_b.rotation);
		double deepest = 0.0;
		Vector3 way;
		Vector3 arm_a;
		Vector3 arm_b;
		for (int i = 0; i < p_a.ball_count(); ++i) {
			const Vector4 ha = p_a.ball(i);
			const Vector3 a = ta.xform(Vector3(ha.x, ha.y, ha.z));
			for (int j = 0; j < p_b.ball_count(); ++j) {
				const Vector4 hb = p_b.ball(j);
				const Vector3 b = tb.xform(Vector3(hb.x, hb.y, hb.z));
				const Vector3 d = (r_b.position + b) - (r_a.position + a);
				const double into = ha.w + hb.w - d.length();
				if (into > deepest) {
					deepest = into;
					way = d.length_squared() > 1e-8 ? d.normalized() : up;
					arm_a = a + way * ha.w;
					arm_b = b - way * hb.w;
				}
			}
		}
		if (deepest <= 0.0) {
			return;
		}
		const double total = p_a.mass + p_b.mass;
		const double share_a = p_b.mass / total;
		const double share_b = p_a.mass / total;
		const double out = MIN(deepest, PUSH_MOST);
		r_a.position -= way * (out * share_a);
		r_b.position += way * (out * share_b);
		const double closing = ((r_a.velocity + turning(r_a, p_a, up).cross(arm_a)) - (r_b.velocity + turning(r_b, p_b, up).cross(arm_b))).dot(way);
		if (closing > 0.0) {
			const double dv = closing * (1.0 + BOUNCE) / (share_a * _gives(p_a, up, arm_a, way) + share_b * _gives(p_b, up, arm_b, way));
			_pushed(r_a, p_a, up, arm_a, -way, dv * share_a);
			_pushed(r_b, p_b, up, arm_b, way, dv * share_b);
			r_a.knock = MAX(r_a.knock, closing * share_a);
			r_b.knock = MAX(r_b.knock, closing * share_b);
		}
	}
};

// Every one of them a tick on, to `p_tick`. In order of id: two ends holding the same come to the same.
inline void step_vessels(LocalVector<Vessel> &r_vessels, const HashMap<int, FloatShape> &p_shapes, const Walker &p_walker, uint32_t p_tick, double p_dt) {
	struct ById {
		bool operator()(const Vessel &p_a, const Vessel &p_b) const { return p_a.id < p_b.id; }
	};
	r_vessels.sort_custom<ById>();
	for (Vessel &v : r_vessels) {
		const FloatShape *shape = p_shapes.getptr(int(v.type));
		if (shape == nullptr) {
			continue;
		}
		v.knock = 0.0;
		Vector3 stick = v.held(p_tick) ? v.stick : Vector3();
		if (!v.held(p_tick)) {
			v.helmsman = 0;
		}
		if (shape->ship) {
			Vector3 twist;
			ShipBody::controls(v, v.held(p_tick), stick, twist, p_dt);
			ShipBody::sea(v, *shape, p_walker, stick, p_dt);
			ShipBody::fly(v, *shape, p_walker, stick, twist, p_dt);
			ShipBody::meet_world(v, *shape, p_walker, p_dt);
			continue;
		}
		if (v.still >= FloatBody::ASLEEP && !v.held(p_tick)) {
			v.velocity = Vector3();
			v.spin = 0.0;
			continue; // lying ashore
		}
		FloatBody b;
		b.position = v.position;
		b.velocity = v.velocity;
		b.rotation = v.rotation;
		b.spin = v.spin;
		b.level = v.level;
		b.still = v.still;
		b.step(*shape, p_walker, double(v.sea) / 1000.0, Vector2(stick.x, stick.y), p_dt);
		v.position = b.position;
		v.velocity = b.velocity;
		v.rotation = b.rotation;
		v.spin = b.spin;
		v.level = b.level;
		v.still = b.still;
	}
	for (uint32_t i = 0; i < r_vessels.size(); ++i) {
		const FloatShape *a = p_shapes.getptr(int(r_vessels[i].type));
		for (uint32_t j = i + 1; j < r_vessels.size(); ++j) {
			const FloatShape *b = p_shapes.getptr(int(r_vessels[j].type));
			if (a != nullptr && b != nullptr && (a->ship || b->ship)) {
				ShipBody::meet(r_vessels[i], *a, r_vessels[j], *b, p_walker);
			}
		}
	}
	for (Vessel &v : r_vessels) {
		// Locked, or left to itself, it does not go on into what it has run into.
		if ((v.locked || (v.throttle > 0.0 && !v.held(p_tick))) && (v.still != 0 || v.knock > 0.0)) {
			ShipBody::let_go(v);
		}
	}
}

} // namespace PlanetNet
