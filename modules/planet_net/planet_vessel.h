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
	double spin = 0.0; // rad/s about up
	double level = NAN; // FloatBody's
	uint8_t still = 0;
	uint16_t sea = 0; // how rough the sea is round it, per mille
	uint64_t helmsman = 0; // who steers: 0 nobody, or somebody on another server
	Vector3 stick; // right, ahead, up; each -1 to 1
	uint32_t stick_until = 0; // the last tick it is good for
	double knock = 0.0; // m/s it met something at this tick, the hardest: for whoever draws it, never sent

	bool held(uint32_t p_tick) const { return stick_until >= p_tick; }
	// Everything that is sent, equal.
	bool same(const Vessel &p_o) const {
		return id == p_o.id && type == p_o.type && position == p_o.position && rotation == p_o.rotation && velocity == p_o.velocity &&
				spin == p_o.spin && (level == p_o.level || (Math::is_nan(level) && Math::is_nan(p_o.level))) && still == p_o.still && sea == p_o.sea &&
				helmsman == p_o.helmsman && stick == p_o.stick && stick_until == p_o.stick_until;
	}
};

// Ticks a stick is good for past the one it was held on: the next, and one more should its word be late.
constexpr uint32_t STICK_TICKS = 2;

// What a walker at a helm steers by.
inline Vector3 helm_stick(const WalkerInput &p_input) {
	const double up = ((p_input.buttons & BUTTON_JUMP) ? 1.0 : 0.0) - ((p_input.buttons & BUTTON_CROUCH) ? 1.0 : 0.0);
	return Vector3(CLAMP(double(p_input.move.x), -1.0, 1.0), CLAMP(double(p_input.move.y), -1.0, 1.0), up);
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
	w.f64(v.level);
	w.u8(v.still);
	w.u16(v.sea);
	w.u64(v.helmsman);
	// Two of the stick's are the input's own floats, the third a button's.
	w.f32(float(v.stick.x));
	w.f32(float(v.stick.y));
	w.f32(float(v.stick.z));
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
	v.level = r.f64();
	v.still = r.u8();
	v.sea = r.u16();
	v.helmsman = r.u64();
	v.stick.x = r.f32();
	v.stick.y = r.f32();
	v.stick.z = r.f32();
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
	static constexpr double RIGHTS = 0.5; // rad/s it is brought upright at, far over
	static constexpr double RUB = 5.0; // m/s^2 the ground it lies on takes off it
	static constexpr double PUSH_MOST = 1.0; // m a tick, out of what it is in

	static double _toward(double p_from, double p_to, double p_most) {
		const double d = p_to - p_from;
		return Math::abs(d) <= p_most ? p_to : p_from + (d > 0.0 ? p_most : -p_most);
	}

	// A tick of flight: way gathered and lost, turned, leant into the turn, moved.
	// `p_way`, turned as `p_from` is onto `p_to` by the shortest way round: how a heading over the ground and the way the nose
	// points go into one another, however far over it is. (Laid flat instead, a nose straight down heads nowhere: rounding
	// chose a way, and it was whipped round to that.) Upside down there is no shortest way, and it is over the nose.
	static Vector3 _leant(const Vector3 &p_way, const Vector3 &p_from, const Vector3 &p_to) {
		const double d = p_from.dot(p_to);
		if (d < -0.99999) {
			return p_way;
		}
		const Vector3 c = p_from.cross(p_to);
		return p_way * d + c.cross(p_way) + c * (c.dot(p_way) / (1.0 + d));
	}

	static void fly(Vessel &r_v, const FloatShape &p_shape, const Walker &p_walker, const Vector3 &p_stick, double p_dt) {
		// Where nothing weighs anything there is no up but its own, and nothing to lean against.
		const Basis b(r_v.rotation);
		const bool weightless = p_walker.gravity <= 0.0;
		const Vector3 up = weightless ? b.get_column(1).normalized() : p_walker.up_at(r_v.position);
		Vector3 ahead = _leant(-b.get_column(2), b.get_column(1), up);
		ahead -= up * ahead.dot(up);
		ahead = ahead.length_squared() > 1e-8 ? ahead.normalized() : Walker::local_north(up);
		const Vector3 right = ahead.cross(up);
		double along = r_v.velocity.dot(ahead);
		double side = r_v.velocity.dot(right);
		double rise = r_v.velocity.dot(up);
		const double want = p_stick.y * (p_stick.y >= 0.0 ? p_shape.speed : p_shape.back);
		const bool gathers = want * along >= 0.0 && Math::abs(want) > Math::abs(along);
		along = _toward(along, want, (gathers ? p_shape.accel : p_shape.brake) * p_dt);
		side = _toward(side, 0.0, p_shape.grip * p_dt);
		rise = _toward(rise, p_stick.z * p_shape.climb, p_shape.lift * p_dt);
		const double way = CLAMP(Math::abs(along) / MAX(p_shape.speed, 0.1), 0.0, 1.0);
		const double turning = -p_stick.x * p_shape.turn * (0.55 + 0.45 * MIN(way * 3.0, 1.0));
		r_v.spin = _toward(r_v.spin, turning, p_shape.turn * 0.9 * p_dt);
		r_v.velocity = ahead * along + right * side + up * rise;
		r_v.position += r_v.velocity * p_dt;

		const Vector3 new_up = weightless ? up : p_walker.up_at(r_v.position);
		Vector3 heading = ahead.rotated(up, r_v.spin * p_dt);
		const double leans = weightless ? 0.0 : -r_v.spin / MAX(p_shape.turn, 1e-3) * way * p_shape.bank;
		const double lifts = weightless ? 0.0 : rise / MAX(p_shape.climb, 0.1) * p_shape.nose;
		const Vector3 lie = (new_up + right * leans - ahead * lifts).normalized();
		Vector3 top = b.get_column(1);
		if (top.dot(lie) > 0.85) {
			top = (top + (lie - top) * MIN(1.4 * p_dt, 1.0)).normalized();
		} else {
			// Far over -- come in from where up was another way: brought upright at a rate, not all at once.
			Vector3 axis = top.cross(lie);
			axis = axis.length_squared() > 1e-8 ? axis.normalized() : ahead;
			top = top.rotated(axis, MIN(RIGHTS * p_dt, top.angle_to(lie))).normalized();
		}
		heading = _leant(heading, new_up, top);
		heading -= top * heading.dot(top);
		heading = heading.length_squared() > 1e-8 ? heading.normalized() : Walker::local_north(top);
		r_v.rotation = Basis(heading.cross(top), top, -heading).get_rotation_quaternion();
	}

	// How far a ball at `p_at` is into the ground or a collider, and the way out of it.
	static double _into(const Walker &p_walker, const Vector3 &p_at, double p_radius, const Ref<SphereShape3D> &p_ball, Vector3 &r_out) {
		double deepest = 0.0;
		if (p_walker.use_terrain) {
			const Vector3 dir = p_at.normalized();
			const double over = p_at.length() - p_walker.ground_radius(dir);
			if (over < p_radius) {
				Vector3 a;
				Vector3 b;
				Walker::tangents(dir, Walker::local_north(dir), a, b);
				const double e = MAX(p_radius * 0.5, 0.5);
				const double ga = p_walker.ground_radius((p_at + a * e).normalized()) - p_walker.ground_radius((p_at - a * e).normalized());
				const double gb = p_walker.ground_radius((p_at + b * e).normalized()) - p_walker.ground_radius((p_at - b * e).normalized());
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

	// What a push `p_n` at `p_arm` from its middle does to it: `p_dv` m/s along p_n, and the turn that goes with it.
	static void _pushed(Vessel &r_v, const FloatShape &p_shape, const Vector3 &p_up, const Vector3 &p_arm, const Vector3 &p_n, double p_dv) {
		r_v.velocity += p_n * p_dv;
		const double around = p_shape.around();
		r_v.spin = CLAMP(r_v.spin + p_up.dot(p_arm.cross(p_n)) * p_dv / MAX(around * around * 0.4, 0.25), -1.2, 1.2);
	}

	// Kept out of the ground and whatever is built on it, its speed into them taken off and a little given back.
	static void meet_world(Vessel &r_v, const FloatShape &p_shape, const Walker &p_walker, double p_dt) {
		const Vector3 up = p_walker.up_at(r_v.position);
		bool lies = false;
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
			const double closing = -(r_v.velocity + (up * r_v.spin).cross(at)).dot(n);
			if (closing > 0.0) {
				r_v.knock = MAX(r_v.knock, closing);
				_pushed(r_v, p_shape, up, at, n, closing * (closing > 1.0 ? 1.0 + BOUNCE : 1.0));
			}
			lies = lies || n.dot(up) > 0.7;
		}
		if (lies) {
			const Vector3 level = r_v.velocity - up * r_v.velocity.dot(up);
			const double was = level.length();
			if (was > 0.0) {
				r_v.velocity -= level * (MIN(RUB * p_dt, was) / was);
			}
			r_v.spin -= r_v.spin * MIN(2.0 * p_dt, 1.0);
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
		const double closing = ((r_a.velocity + (up * r_a.spin).cross(arm_a)) - (r_b.velocity + (up * r_b.spin).cross(arm_b))).dot(way);
		if (closing > 0.0) {
			const double dv = closing * (1.0 + BOUNCE);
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
		const Vector3 stick = v.held(p_tick) ? v.stick : Vector3();
		if (!v.held(p_tick)) {
			v.helmsman = 0;
		}
		if (shape->ship) {
			ShipBody::fly(v, *shape, p_walker, stick, p_dt);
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
}

} // namespace PlanetNet
