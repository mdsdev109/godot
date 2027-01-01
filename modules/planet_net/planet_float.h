/**************************************************************************/
/*  planet_float.h                                                        */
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

// What floats: a felled log, a raft (planet-demo docs/SWIMMING.md). The water under it is the walkers' (Walker::wet_at):
// it is borne up by the average of the water under a few of its points, leant as they lie, dragged, and run aground
// where the bed comes up to it. Its place is where its middle meets the water at rest; -z is the way it goes.
//
// One with a deck, or a ship (planet-demo docs/SHIPS.md), is a vessel: predicted by every client near it, from the
// server's exact state (planet_vessel.h). A log is moved by the server alone.

#include "planet_net_walker.h"

#include "scene/resources/3d/sphere_shape_3d.h"

namespace PlanetNet {

struct FloatShape {
	double half_x = 1.0; // m
	double half_z = 2.0;
	double draft = 0.2; // how much of it is under the water
	double top = 0.25; // how far over the water its top is
	bool deck = false; // stood on, and steered from its oar
	bool rolls = false; // down a slope, about its length: a log
	double mass = 1.0; // against the others it bumps
	double thrust = 1.7; // m/s^2 at full stick
	double turn = 0.6; // rad/s, about its up
	int circles = 3; // along its length, for what bumps into it
	double circle = 0.3; // their radius
	double circle_at = 0.8; // the outermost, of half_z

	// A ship: it flies, and its deck is whatever its interior holds -- a physics space of its own, static, at the
	// origin, the same on both ends, in the ship's axes (-z ahead, +y its up).
	bool ship = false;
	RID space;
	uint32_t mask = UINT32_MAX;
	AABB bounds; // of all of it that is solid
	Vector3 helm; // where whoever steers stands
	LocalVector<Vector4> hull; // what it meets the world and other vessels with: spheres, a radius in w
	LocalVector<Ref<SphereShape3D>> balls; // the same, for the physics space
	double reach = 1.0; // from its origin to the outermost of them
	double speed = 16.0; // m/s ahead, its throttle all the way open
	double back = 5.0; // and astern
	double accel = 3.0; // m/s^2, gathering way
	double brake = 4.5; // losing it
	double strafe = 6.0; // m/s, to either side
	double climb = 7.0; // m/s, along its own up and down
	double lift = 3.0; // m/s^2, gathering either of those
	double grip = 5.0; // m/s^2 taken off its going any way but the one it is steered
	double pitch = 0.32; // rad/s, its nose up and down
	double roll = 0.5; // rad/s, about its length

	// What of a ship holds water off, for the sea to bear it up by: upright columns of it, in its axes. None given, it does
	// not float, and the sea is nothing to it (planet-demo docs/SHIPS.md, "On the water").
	struct Column {
		double x = 0.0;
		double z = 0.0;
		double low = 0.0; // m, its foot and its head
		double high = 0.0;
		double area = 0.0; // m^2
	};
	LocalVector<Column> columns;
	double afloat = 0.0; // m over the sea its origin is, at rest in it
	double eases = 0.35; // how soon it stops rocking: of what would just not swing at all
	double follows = 0.5; // how much of the water's own rocking it is taken along by, rather than held back against
	double sea_drag = 0.02; // what the water takes off its way, by the square of it, a metre
	// Worked out from those (_trim).
	double displaced = 0.0; // m^3, at rest
	double whole = 0.0; // m^3, all of it under
	double steady = 0.0; // m, its weight under what bears it up, at rest
	double afloat_area = 0.0; // m^2, of all its columns
	double weighs = 0.0; // m/s^2, what it is borne up against
	Vector3 weight; // where that is: under the middle of what bears it up, so that it lies upright at rest
	Vector3 swing; // rad/s, how it rocks by itself: its nose up and down, up and down, about its length
	Vector3 heft; // m^2, how hard it is to rock so, for its weight

	// At rest upright, its origin `afloat` over the sea; its weight `p_steady` m under the middle of what
	// bears it up, as a keel's is: from any way it lies it comes upright again in the water. `p_periods` s, its own, as `swing`.
	void _trim(double p_steady, const Vector3 &p_periods) {
		double cut = 0.0;
		Vector3 middle;
		displaced = 0.0;
		whole = 0.0;
		steady = p_steady;
		afloat_area = 0.0;
		for (const Column &c : columns) {
			const double under = CLAMP(-afloat - c.low, 0.0, c.high - c.low);
			displaced += c.area * under;
			middle += Vector3(c.x, c.low + under * 0.5, c.z) * (c.area * under);
			afloat_area += c.area;
			whole += c.area * (c.high - c.low);
			cut += under > 0.0 ? c.area : 0.0;
		}
		if (displaced <= 0.0) {
			columns.clear();
			return;
		}
		middle /= displaced;
		double across = 0.0;
		double along = 0.0;
		for (const Column &c : columns) {
			if (c.low < -afloat) {
				across += c.area * (c.x - middle.x) * (c.x - middle.x);
				along += c.area * (c.z - middle.z) * (c.z - middle.z);
			}
		}
		weight = middle - Vector3(0, p_steady, 0);
		for (int i = 0; i < 3; ++i) {
			swing[i] = 2.0 * Math::PI / MAX(double(p_periods[i]), 0.5);
		}
		weighs = swing.y * swing.y * displaced / cut;
		heft.x = MAX(weighs * (middle.y - weight.y + along / displaced) / (swing.x * swing.x), 0.1);
		heft.z = MAX(weighs * (middle.y - weight.y + across / displaced) / (swing.z * swing.z), 0.1);
	}

	bool take(const Dictionary &p_shape) {
		half_x = p_shape.get("half_x", half_x);
		half_z = p_shape.get("half_z", half_z);
		draft = p_shape.get("draft", draft);
		top = p_shape.get("top", top);
		deck = p_shape.get("deck", deck);
		rolls = p_shape.get("rolls", rolls);
		mass = MAX(double(p_shape.get("mass", mass)), 0.01);
		thrust = p_shape.get("thrust", thrust);
		turn = p_shape.get("turn", turn);
		circles = CLAMP(int(p_shape.get("circles", circles)), 1, 5);
		circle = p_shape.get("circle", circle);
		circle_at = p_shape.get("circle_at", circle_at);
		ship = p_shape.get("ship", ship);
		if (ship) {
			deck = true;
			space = p_shape.get("space", RID());
			mask = uint32_t(int64_t(p_shape.get("mask", int64_t(mask))));
			bounds = p_shape.get("bounds", AABB());
			helm = p_shape.get("helm", Vector3());
			speed = p_shape.get("speed", speed);
			back = p_shape.get("back", back);
			accel = p_shape.get("accel", accel);
			brake = p_shape.get("brake", brake);
			grip = p_shape.get("grip", grip);
			climb = p_shape.get("climb", climb);
			lift = p_shape.get("lift", lift);
			strafe = p_shape.get("strafe", strafe);
			pitch = p_shape.get("pitch", pitch);
			roll = p_shape.get("roll", roll);
			top = 0.0;
			half_x = bounds.size.x * 0.5;
			half_z = bounds.size.z * 0.5;
			hull.clear();
			balls.clear();
			reach = 1.0;
			const PackedVector4Array given = p_shape.get("hull", PackedVector4Array());
			for (int i = 0; i < given.size(); ++i) {
				const Vector4 h = given[i];
				hull.push_back(h);
				Ref<SphereShape3D> ball;
				ball.instantiate();
				ball->set_radius(h.w);
				balls.push_back(ball);
				reach = MAX(reach, Vector3(h.x, h.y, h.z).length() + h.w);
			}
			// {columns: PackedFloat64Array, five numbers each: x, z, foot, head, area; afloat; steady; periods; eases; follows; sea_drag}
			columns.clear();
			const PackedFloat64Array stands = p_shape.get("columns", PackedFloat64Array());
			for (int i = 0; i + 4 < stands.size(); i += 5) {
				const Column c{ stands[i], stands[i + 1], stands[i + 2], stands[i + 3], stands[i + 4] };
				if (c.high > c.low && c.area > 0.0) {
					columns.push_back(c);
				}
			}
			afloat = p_shape.get("afloat", 0.0);
			eases = p_shape.get("eases", eases);
			follows = p_shape.get("follows", follows);
			sea_drag = p_shape.get("sea_drag", sea_drag);
			_trim(p_shape.get("steady", 1.0), p_shape.get("periods", Vector3(4.0, 3.0, 4.0)));
			return space.is_valid() && !hull.is_empty() && half_x > 0.0 && half_z > 0.0;
		}
		return half_x > 0.0 && half_z > 0.0;
	}

	Vector3 circle_centre(int p_i) const {
		return Vector3(0.0, 0.0, circles > 1 ? (double(p_i) / double(circles - 1) * 2.0 - 1.0) * circle_at * half_z : 0.0);
	}

	// The points the water is asked at: its corners and its middle, or a log's ends and its middle.
	int points(Vector3 r_points[5]) const {
		r_points[0] = Vector3();
		if (rolls) {
			r_points[1] = Vector3(0, 0, -half_z * 0.85);
			r_points[2] = Vector3(0, 0, half_z * 0.85);
			return 3;
		}
		r_points[1] = Vector3(-half_x * 0.85, 0, -half_z * 0.85);
		r_points[2] = Vector3(half_x * 0.85, 0, -half_z * 0.85);
		r_points[3] = Vector3(-half_x * 0.85, 0, half_z * 0.85);
		r_points[4] = Vector3(half_x * 0.85, 0, half_z * 0.85);
		return 5;
	}

	// What others meet it as: a ship's hull, or a raft's circles.
	int ball_count() const { return ship ? int(hull.size()) : circles; }
	Vector4 ball(int p_i) const {
		if (ship) {
			return hull[p_i];
		}
		const Vector3 c = circle_centre(p_i);
		return Vector4(c.x, c.y, c.z, circle);
	}
	double around() const { return ship ? reach : half_z + circle; }

	Transform3D deck_xf(const Vector3 &p_position, const Quaternion &p_rotation) const {
		const Basis b(p_rotation);
		return Transform3D(b, p_position + b.get_column(1) * top);
	}
};

struct FloatBody {
	Vector3 position;
	Vector3 velocity;
	Quaternion rotation;
	double spin = 0.0; // rad/s about up
	double level = NAN; // how high it was borne last tick, from the planet's middle; NAN, not known
	uint8_t still = 0; // ticks it has lain aground, unmoving: asleep past FLOAT_ASLEEP

	static constexpr uint8_t ASLEEP = 45;

	// A tick. `p_stick` its oar's (right, forward); `p_shove` a change of its velocity, m/s, already added up.
	void step(const FloatShape &p_shape, const Walker &p_walker, double p_rough, const Vector2 &p_stick, double p_dt) {
		const double seconds = p_walker.water.now();
		const Vector3 up = p_walker.up_at(position);
		Basis b(rotation);
		Vector3 ahead = -b.get_column(2);
		ahead -= up * ahead.dot(up);
		ahead = ahead.length_squared() > 1e-8 ? ahead.normalized() : Walker::local_north(up);
		const Vector3 right = ahead.cross(up);
		Vector3 pts[5];
		const int n = p_shape.points(pts);
		double heights[5];
		double solid[5]; // how high the ground is there, or the ice
		double shallow = 1.0e6; // m of water over it, at the least
		double mean = 0.0;
		int wet_points = 0;
		int aground = 0;
		for (int i = 0; i < n; ++i) {
			const Vector3 p = position + right * pts[i].x - ahead * pts[i].z;
			solid[i] = p_walker.field_radius(p.normalized());
			const double bed = solid[i] + p_shape.draft;
			const Walker::Wet wet = p_walker.wet_at(p, p_rough, seconds);
			shallow = MIN(shallow, wet.on ? wet.surface - bed : 0.0);
			heights[i] = bed;
			if (wet.on && wet.surface > bed) {
				heights[i] = wet.surface;
				++wet_points;
			} else {
				++aground;
			}
			mean += heights[i];
		}
		mean /= double(n);
		const double afloat = double(wet_points) / double(n);
		// How it lies: the plane through them.
		double sx = 0.0;
		double sz = 0.0;
		double xx = 0.0;
		double zz = 0.0;
		for (int i = 0; i < n; ++i) {
			sx += (heights[i] - mean) * pts[i].x;
			sz += (heights[i] - mean) * pts[i].z;
			xx += pts[i].x * pts[i].x;
			zz += pts[i].z * pts[i].z;
		}
		const double steep_x = xx > 0.0 ? CLAMP(sx / xx, -1.2, 1.2) : 0.0;
		const double steep_z = zz > 0.0 ? CLAMP(sz / zz, -1.2, 1.2) : 0.0;
		Vector3 lie = (up - right * steep_x + ahead * steep_z).normalized();
		// It is stiff: what is solid anywhere under it lifts it whole. By the mean alone the edge of a floe, or a cake of ice between
		// two of the points, stood up through its deck.
		double lift = 0.0;
		if (!p_shape.rolls && (shallow < 1.0 || (p_walker.field.is_valid() && p_walker.field->sea_ice(up) > 0.0))) {
			for (int i = 0; i < n; ++i) {
				lift = MAX(lift, solid[i] - (mean + steep_x * pts[i].x + steep_z * pts[i].z));
			}
			static constexpr double BETWEEN[8][2] = { { 0.0, -0.57 }, { 0.0, -0.28 }, { 0.0, 0.28 }, { 0.0, 0.57 }, { -0.85, -0.28 }, { 0.85, -0.28 }, { -0.85, 0.28 }, { 0.85, 0.28 } };
			for (const double *at : BETWEEN) {
				const double x = at[0] * p_shape.half_x;
				const double z = at[1] * p_shape.half_z;
				lift = MAX(lift, p_walker.field_radius((position + right * x - ahead * z).normalized()) - (mean + steep_x * x + steep_z * z));
			}
		}
		if (p_shape.rolls && afloat < 0.5) {
			// A log on a slope is tipped only along its length; the slope across it is what it rolls down.
			const double e = 0.4;
			const double l = p_walker.field_radius((position - right * e).normalized());
			const double r = p_walker.field_radius((position + right * e).normalized());
			lie = (lie - right * CLAMP((r - l) / (2.0 * e), -1.2, 1.2)).normalized();
		}

		// Up and down.
		const double r = position.length();
		double vr = velocity.dot(up);
		const double carried = Math::is_nan(level) || afloat < 0.5 ? 0.0 : CLAMP((mean - level) / p_dt, -8.0, 8.0);
		level = mean;
		const double low = mean + lift - r;
		vr += CLAMP(24.0 * low + 8.0 * (carried - vr), -p_walker.gravity, 40.0) * p_dt;
		if (low < -0.6) {
			vr = velocity.dot(up) - p_walker.gravity * p_dt; // in the air: off a bank, off a crest
		}

		// Along the water.
		Vector3 vh = velocity - up * velocity.dot(up);
		const Vector3 down_slope = lie - up * lie.dot(up);
		double along = vh.dot(ahead);
		double side = vh.dot(right);
		if (afloat > 0.0) {
			// With the water: taken along as it gathers way, and what is left of the difference rubbed off.
			const Vector3 flow = p_walker.flow_at(position, p_rough, seconds);
			const Vector3 gathered = (flow - p_walker.flow_at(position, p_rough, p_walker.water.seconds_at(double(p_walker.water.tick) - 1.0))) * (0.6 * afloat);
			along += gathered.dot(ahead);
			side += gathered.dot(right);
			const double by = along - flow.dot(ahead);
			along -= by * MIN((0.45 + 0.06 * Math::abs(by)) * p_dt, 1.0) * afloat;
			side -= (side - flow.dot(right)) * MIN((p_shape.rolls ? 0.8 : 1.9) * p_dt, 1.0) * afloat;
			const double pull = p_stick.y >= 0.0 ? p_stick.y : p_stick.y * 0.5;
			along += pull * p_shape.thrust * p_dt * (aground > 0 ? 0.6 : 1.0);
			const Vector3 surf = down_slope * (p_walker.gravity * 0.12 * afloat * p_dt);
			along += surf.dot(ahead);
			side += surf.dot(right);
		}
		if (aground > 0) {
			const double weight = double(aground) / double(n);
			const Vector3 pull = down_slope * (p_walker.gravity * weight * p_dt);
			along = _rubbed(along + pull.dot(ahead), 0.55 * p_walker.gravity * weight * p_dt);
			side -= side * MIN(0.7 * weight * p_dt, 1.0); // a log rolling down a hill gets no faster for ever
			side = _rubbed(side + pull.dot(right), (p_shape.rolls ? 0.1 : 0.55) * p_walker.gravity * weight * p_dt);
		}
		vh = ahead * along + right * side;
		const double wanted = -double(p_stick.x) * p_shape.turn * afloat * (0.45 + 0.55 * MIN(Math::abs(along) / 2.0, 1.0));
		spin += (wanted - spin) * MIN((p_stick.x != 0.f ? 1.6 : 0.9 + 3.0 * (1.0 - afloat)) * p_dt, 1.0);

		// A bank too steep to ride up, or something built: stopped at it.
		const double speed = vh.length();
		if (speed > 1e-4) {
			const Vector3 way = vh / speed;
			const double reach = Math::abs(way.dot(ahead)) * p_shape.half_z + Math::abs(way.dot(right)) * p_shape.half_x;
			const Vector3 lip = position + way * (reach + speed * p_dt);
			const double bank = p_walker.field_radius(lip.normalized()) + p_shape.draft - (r + (lip - position).dot(lie - up));
			Vector3 hit;
			Vector3 face;
			const Vector3 eye = position + up * (p_shape.top * 0.5);
			if (bank > 0.8) {
				const double e = 0.5;
				const double gx = p_walker.field_radius((lip + right * e).normalized()) - p_walker.field_radius((lip - right * e).normalized());
				const double gz = p_walker.field_radius((lip + ahead * e).normalized()) - p_walker.field_radius((lip - ahead * e).normalized());
				const Vector3 out = -(right * gx + ahead * gz);
				if (out.length_squared() > 1e-8) {
					const Vector3 o = out.normalized();
					vh -= o * (MIN(vh.dot(o), 0.0) * 1.2);
				} else {
					vh = Vector3();
				}
			} else if (p_walker.physics_cast(eye, eye + way * (reach + speed * p_dt + 0.1), hit, &face)) {
				face -= up * face.dot(up);
				if (face.length_squared() > 1e-6) {
					const Vector3 o = face.normalized();
					vh -= o * (MIN(vh.dot(o), 0.0) * 1.2);
				}
			}
		}

		if (aground == n && speed < 0.05 && Math::abs(low) < 0.05 && Math::abs(spin) < 0.02) {
			still = uint8_t(MIN(255, still + 1));
		} else {
			still = 0;
		}
		velocity = vh + up * vr;
		position += velocity * p_dt;
		if (still >= ASLEEP) {
			velocity = Vector3();
			spin = 0.0;
		}

		// Turned, and leant toward how the water lies.
		const Vector3 new_up = p_walker.up_at(position);
		Vector3 heading = ahead.rotated(up, spin * p_dt);
		Vector3 top = b.get_column(1);
		top = (top + (lie - top) * MIN(7.0 * p_dt, 1.0)).normalized();
		if (top.dot(new_up) < 0.3) {
			top = new_up;
		}
		heading = (heading - top * heading.dot(top)).normalized();
		rotation = Basis(heading.cross(top), top, -heading).get_rotation_quaternion();
	}

	static double _rubbed(double p_v, double p_most) {
		return Math::abs(p_v) <= p_most ? 0.0 : p_v - (p_v > 0.0 ? p_most : -p_most);
	}
};

} // namespace PlanetNet
