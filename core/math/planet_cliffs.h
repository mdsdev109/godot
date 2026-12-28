/**************************************************************************/
/*  planet_cliffs.h                                                       */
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

#include "core/math/planet_biome.h"
#include "core/math/planet_det_math.h"
#include "core/math/vector3.h"

#include <cstdint>

// Cliffs: walls of rock where the planet's map is steep, added to the ground's height -- so they are the ground, to
// everything that asks where it is: the collider, the walker, shots, digging, the servers. planet-demo's docs/CLIFFS.md.
//
// The GLSL twin is planet-demo's shaders/planet_cliffs.gdshaderinc: CHANGE ONE AND CHANGE THE OTHER. The shader leaves out
// what is finer than what it draws with and rounds the edges as wide; here all of it is whole.
//
// Blocks of rock, many-sided, large ones and smaller ones among them, each standing on the hill with a top of its own: whichever is
// highest is the ground, so they lie stacked up the hill, and a crack is where two meet. f stays one height a direction, continuous:
// nothing leans out.
//
// The blocks' lattice is of the planet's own metres (direction * radius), which the shader has in float32: 0.5 mm at 8 km of
// radius, a quarter of a metre at Earth's. For small planets.
namespace PlanetCliff {

// The numbers, a set for each biome (PlanetBiomeProfileData::cliff_set), in the order planet-demo's cliff_shape.gd has them
// (PlanetField3D::set_cliff_shape), where a DM's sliders change them. Set while nothing evaluates a field, or a few points come out of the old and the new.
struct Shape {
	double large = 85.0; // m across: the large blocks,
	double middle = 42.0; // the middle ones
	double small_ones = 17.0; // and the small.
	double face = 5.0; // Rise over run of their sides.
	double stagger = 22.0; // m a large block's top is over or under the hill.
	double bevel = 0.7; // How much of their corners is cut, 0 to 1.
	double edge = 0.35; // m their edges are rounded, as they are lit;
	double gap = 0.1; // How much smaller than their places they are.
	double tilt = 0.2; // How far a top is tilted;
	double tread = 0.3; // its slope, of the hill's.
	double stand = 0.4; // How far the smaller stand out of the large.
	double sunk = 0.1; // How far all are sunk.
	double cuts = 4.0; // m their sides are chiselled,
	double cut_wide = 30.0; // and how wide each cut is, m.
	double lean = 0.6; // How much their sides' slopes differ.
	double irregular = 0.6; // How far from even they are.
	double drawn[4] = { 4.0, 0.35, 0.65, 0.2 }; // The picture's alone.
	double slope_from = 0.65; // Rise over run of the ground where they start,
	double slope_whole = 0.85; // and where they are whole.
	double spare[2] = { 0.0, 0.0 };
};
static_assert(sizeof(Shape) == 24 * sizeof(double));

inline constexpr int MAX_SETS = 16;
inline Shape shapes[MAX_SETS];
inline uint64_t stamp = 0; // Counts the times they were set: a collider keeps bounds made from them (JoltPlanetShape3D::set_data).
inline bool varied = false; // Whether any two of them differ: where none do, no biome is asked for.

inline constexpr double ARM = 40.0; // m: the ground's height and slope are of nine points this far round, four,
inline constexpr double ARM_BETWEEN = 22.0; // and four between them.
inline constexpr double DEEP = 1.0; // The cuts change up a side as if the rock went on into the hill: by its height, times this. More, and on a steep hill
// they went out and in faster than the side does, in blades.
inline constexpr double EDGE_SOLID = 0.3; // of that as they stand. All of it sank an edge a metre under the line it is drawn along: teeth.
inline constexpr double TREAD_SLOPE = 0.5; // A top slopes as on a hill this steep at most: on steeper they were too steep to be anything but rock.
inline constexpr double STAND_SLOPE = 1.2; // The small blocks stand out as on a hill this steep at most: on steeper they were pillars.
inline constexpr double BACK = 0.45; // Of its size: how much farther a block goes on up the hill. A crack behind it left slivers of it standing as spikes.
inline constexpr double BORDER_SLOPE = 0.05; // The most, a metre, that one biome's cliffs go over into the next's.
inline constexpr double STEEPEST_MAP = 4.0; // Rise over run of the steepest hill reckoned with below.

// The most they raise the ground over the highest of the map round it, and the most they lower it under the lowest, m: a block stands on
// the map at its own middle, up to its size away.
inline double max_rise_of(const Shape &c) {
	return c.large * (c.tread * TREAD_SLOPE + 1.42 * c.tilt + STEEPEST_MAP * (MAX(c.stand, 0.0) + MAX(-c.sunk, 0.0))) + c.stagger + 2.2 * c.cuts;
}
inline double max_rise() {
	double most = max_rise_of(shapes[0]);
	for (int i = 1; varied && i < MAX_SETS; ++i) {
		most = MAX(most, max_rise_of(shapes[i]));
	}
	return most;
}
inline double max_fall() {
	double most = shapes[0].middle;
	for (int i = 1; varied && i < MAX_SETS; ++i) {
		most = MAX(most, shapes[i].middle);
	}
	return 0.35 * STEEPEST_MAP * most;
}
// How steep they are at most, m a metre, over ground of `p_ground`: a side, or the cone none reaches out of.
inline double max_slope_of(const Shape &c, const double p_ground) {
	return MAX(20.0, MAX(c.face, 2.0 * p_ground) * (1.0 + 0.6 * c.lean) * (1.0 + 0.85 * c.irregular + 7.4 * c.cuts / c.cut_wide * (1.0 + DEEP * p_ground))) + p_ground;
}

inline double max_slope(const double p_ground) {
	double most = max_slope_of(shapes[0], p_ground);
	for (int i = 1; varied && i < MAX_SETS; ++i) {
		most = MAX(most, max_slope_of(shapes[i], p_ground));
	}
	return varied ? most + BORDER_SLOPE * (max_rise() + max_fall()) : most;
}

inline void hash4(const int64_t p_x, const int64_t p_y, const int64_t p_z, const uint32_t p_salt, double r_out[4]) {
	uint32_t x = (uint32_t(p_x + 32768) * 73856093u) ^ (uint32_t(p_y + 32768) * 19349663u) ^
			(uint32_t(p_z + 32768) * 83492791u) ^ (p_salt * 2654435761u);
	x ^= x >> 15;
	x *= 2246822519u;
	x ^= x >> 13;
	x *= 3266489917u;
	x ^= x >> 16;
	uint32_t y = x * 2246822519u;
	y ^= y >> 15;
	y *= 3266489917u;
	y ^= y >> 14;
	r_out[0] = double(x >> 22) / 1023.0;
	r_out[1] = double((x >> 12) & 1023u) / 1023.0;
	r_out[2] = double((x >> 2) & 1023u) / 1023.0;
	r_out[3] = double(y >> 22) / 1023.0;
}

// The sides' chiselling, m out or in at `p_at`: flat cuts at angles of their own, each cell of the lattice one, the outermost of them.
// Each has gone under all of them (`p_amount` in) before its cell is out of those looked through. Tilted enough, one was still the outermost there:
// the side jumped metres, a break no grid can follow, and every one was a row of teeth (the user, 2026-12-27).
inline double cuts_at(const Vector3 &p_at, const double p_amount, const double p_size) {
	const Vector3 p = p_at / p_size;
	const double bx = Math::floor(double(p.x));
	const double by = Math::floor(double(p.y));
	const double bz = Math::floor(double(p.z));
	const double c = 1.6 * p_amount / p_size;
	double best = -p_amount;
	for (int k = 0; k < 27; ++k) {
		const int cx = k % 3 - 1;
		const int cy = (k / 3) % 3 - 1;
		const int cz = k / 9 - 1;
		double r[4];
		hash4(int64_t(bx) + cx, int64_t(by) + cy, int64_t(bz) + cz, 301u, r);
		const double x = (p.x - (bx + cx + 0.5 + (r[0] - 0.5) * 0.6)) * p_size;
		const double y = (p.y - (by + cy + 0.5 + (r[1] - 0.5) * 0.6)) * p_size;
		const double z = (p.z - (bz + cz + 0.5 + (r[2] - 0.5) * 0.6)) * p_size;
		const double far = MAX(Math::abs(x), MAX(Math::abs(y), Math::abs(z)));
		const double sum = 1.6 * (Math::abs(r[0] - 0.5) + Math::abs(r[1] - 0.5) + Math::abs(r[2] - 0.5));
		const double turn = 1.6 * c * MIN(1.0, 1.2 / MAX(sum, 1e-6));
		const double at = (r[3] - 0.5) * 0.7 * p_amount;
		const double gone = MAX(at + p_amount + 1.2 * p_size * c * (MIN(sum, 1.2) - 1.0), 0.0) / (0.4 * p_size);
		best = MAX(best, at + (x * (r[1] - 0.5) + y * (r[2] - 0.5) + z * (r[0] - 0.5)) * turn - c * far - gone * MAX(far - 0.8 * p_size, 0.0));
	}
	return best + 0.95 * p_amount;
}

inline double fract(const double p_x) {
	return p_x - Math::floor(p_x);
}

// The level way at `p_d` the ground's slope and a block's tilt are reckoned along. The same rule everywhere but at the very poles: with
// another past 64 degrees north and south, every block on that circle was cut in two there, metres apart.
inline Vector3 level_at(const Vector3 &p_d) {
	return (Math::abs(p_d.x) + Math::abs(p_d.z) > 1e-6 * p_d.length() ? Vector3(-p_d.z, 0.0, p_d.x) : Vector3(1, 0, 0)).normalized();
}

// The higher of `p_best` and the blocks `p_size` m across at `p_q`. `p_rise` the hill's slope there, along the ground; `p_up` m higher
// than on the hill.
inline double stack(const Shape &s, const PlanetMacroMapData &p_map, const double p_height_scale, const double p_radius, const Vector3 &p_q, const Vector3 &p_d,
		const Vector3 &p_rise, const double p_slope, const double p_cut, const double p_size, const double p_up, const uint32_t p_salt, double p_best) {
	static constexpr double SIX[6][2] = { { 1.0, 0.0 }, { 0.5, 0.866 }, { -0.5, 0.866 }, { -1.0, 0.0 }, { -0.5, -0.866 }, { 0.5, -0.866 } };
	static constexpr double CORNER[6][2] = { { 0.866, 0.5 }, { 0.0, 1.0 }, { -0.866, 0.5 }, { -0.866, -0.5 }, { 0.0, -1.0 }, { 0.866, -0.5 } };
	const int64_t bx = int64_t(Math::floor(double(p_q.x) / p_size));
	const int64_t by = int64_t(Math::floor(double(p_q.y) / p_size));
	const int64_t bz = int64_t(Math::floor(double(p_q.z) / p_size));
	const double steep = MAX(s.face, 2.0 * p_slope);
	const double edge = MAX(s.edge * EDGE_SOLID, 1e-3);
	const Vector3 e1 = level_at(p_d);
	const Vector3 e2 = p_d.cross(e1);
	// One that is under another by more than this shows nowhere: not where the two meet either.
	constexpr double UNDER = 0.05;
	for (int k = 0; k < 27; ++k) {
		const int64_t cx = bx + k % 3 - 1;
		const int64_t cy = by + (k / 3) % 3 - 1;
		const int64_t cz = bz + k / 9 - 1;
		double r[4];
		hash4(cx, cy, cz, p_salt, r);
		const Vector3 at = Vector3(cx + 0.5 + (r[0] - 0.5) * 0.6, cy + 0.5 + (r[1] - 0.5) * 0.6, cz + 0.5 + (r[2] - 0.5) * 0.6) * p_size;
		const double r_at = at.length();
		if (Math::abs(r_at - p_radius) > 0.65 * p_size) {
			continue; // Not of this ground: the lattice is of space.
		}
		const Vector3 off = p_q - at * (p_radius / r_at);
		const double o1 = off.dot(e1);
		const double o2 = off.dot(e2);
		if (o1 * o1 + o2 * o2 > p_size * p_size) {
			continue;
		}
		double r2[4];
		hash4(cx, cy, cz, p_salt + 1u, r2);
		// Tilted along its own middle's level ways.
		const Vector3 b1 = level_at(at);
		const Vector3 b2 = (at / r_at).cross(b1);
		// It stands on the hill at its own middle, the same wherever it is asked from.
		const double top = p_height_scale * (double(p_map.sample(at / r_at).height) - 0.5) + p_up + (r[3] * 2.0 - 1.0) * s.stagger * p_size / s.large;
		double is = top + s.tread * MIN(1.0, TREAD_SLOPE / MAX(p_slope, 1e-6)) * p_rise.dot(off) +
				double(((r2[0] - 0.5) * b1 + (r2[1] - 0.5) * b2).dot(off)) * 2.0 * s.tilt;
		if (is < p_best - UNDER) {
			continue;
		}
		// Its sides, six, by a bearing of its own; and as many cuts at its top's edge, the farther out the less there is of one.
		const Vector3 t1 = at.cross(Vector3(r2[2] - 0.5, r2[3] - 0.5, r2[0] - 0.5)).normalized();
		const Vector3 t2 = at.cross(t1).normalized();
		const double p1 = off.dot(t1);
		const double p2 = off.dot(t2);
		const double up1 = double(p_rise.dot(t1)) / MAX(p_slope, 1e-6);
		const double up2 = double(p_rise.dot(t2)) / MAX(p_slope, 1e-6);
		const auto lower = [&is](const double p_z, const double p_round) {
			const double near = MAX(p_round - Math::abs(is - p_z), 0.0) / p_round;
			is = MIN(is, p_z) - 0.25 * near * near * p_round;
		};
		for (int j = 0; j < 6 && is >= p_best - UNDER; ++j) { // Each only takes from it.
			const double m0 = fract(r[0] * 7.0 + r2[1] * 5.0 + j * 0.618);
			const double m1 = fract(r[1] * 11.0 + r2[2] * 5.0 + j * 0.755);
			const double m2 = fract(r[2] * 13.0 + r2[3] * 5.0 + j * 0.570);
			const double m3 = fract(r[3] * 17.0 + r2[0] * 5.0 + j * 0.382);
			const double way1 = SIX[j][0] + (m0 - 0.5) * 0.9 * s.irregular;
			const double way2 = SIX[j][1] + (m1 - 0.5) * 0.9 * s.irregular;
			const double far = p1 * way1 + p2 * way2 - BACK * p_size * MAX(way1 * up1 + way2 * up2, 0.0);
			const double wide = p_size * (0.34 + 0.22 * m2) * (1.0 - 0.5 * s.gap);
			double slope = 0.8 + 1.4 * m1 + s.tread * p_slope;
			lower(top - slope * (far - wide * (0.3 + m3 + 1.2 * (1.0 - s.bevel)) - p_cut), slope * edge);
			slope = steep * (1.0 + (m0 - 0.4) * s.lean);
			lower(top - slope * (far - wide - p_cut), slope * edge);
			// No corner far out: where two sides met at a sharp angle it stood up as a fin.
			const double at_corner = p1 * CORNER[j][0] + p2 * CORNER[j][1] - BACK * p_size * MAX(CORNER[j][0] * up1 + CORNER[j][1] * up2, 0.0);
			lower(top - steep * (at_corner - (0.46 + 0.08 * m3) * p_size * (1.0 - 0.5 * s.gap) - p_cut), steep * edge);
		}
		// Nor does one reach out of the cells looked through.
		const double far = double(off.length());
		is = MIN(is, top - 20.0 * (far - 0.8 * p_size));
		const double near = MAX(UNDER - Math::abs(is - p_best), 0.0) / UNDER;
		p_best = MAX(p_best, is) + 0.25 * near * near * UNDER;
	}
	return p_best;
}

// How the ground lies at `p_d`, of the map alone: the map's height there (`r_h`), and its height and slope over 80 m.
inline void lie(const PlanetMacroMapData &p_map, const double p_height_scale, const double p_radius, const Vector3 &p_d,
		double &r_h, double &r_ground, double &r_slope, Vector3 &r_rise) {
	const Vector3 e1 = level_at(p_d);
	const Vector3 e2 = p_d.cross(e1);
	const double h = p_height_scale * (double(p_map.sample(p_d).height) - 0.5);
	double sum = h;
	double rise1 = 0.0;
	double rise2 = 0.0;
	for (int i = 0; i < 8; ++i) {
		const double way = (i & 1) == 0 ? 1.0 : -1.0;
		const double o1 = i < 2 ? ARM * way : (i < 4 ? 0.0 : ARM_BETWEEN * way);
		const double o2 = i < 2 ? 0.0 : (i < 4 ? ARM * way : (i < 6 ? ARM_BETWEEN : -ARM_BETWEEN));
		const double is = p_height_scale * (double(p_map.sample((p_d + (e1 * o1 + e2 * o2) / p_radius).normalized()).height) - 0.5);
		sum += is;
		rise1 += o1 * is;
		rise2 += o2 * is;
	}
	constexpr double OVER = 2.0 * ARM * ARM + 4.0 * ARM_BETWEEN * ARM_BETWEEN;
	r_h = h;
	r_ground = sum / 9.0;
	r_slope = Math::sqrt(rise1 * rise1 + rise2 * rise2) / OVER;
	r_rise = (e1 * rise1 + e2 * rise2) / OVER;
}

// How much ground of slope `p_slope` is cliff by `c`, 0 to 1.
inline double share_of(const Shape &c, const double p_slope) {
	const double x = CLAMP((p_slope - c.slope_from) / (MAX(c.slope_whole - c.slope_from, 1e-3)), 0.0, 1.0);
	return x * x * (3.0 - 2.0 * x);
}

// Whose cliffs stand at `p_d`: for each set how much of it, summing to 1. One biome's but near a border, where they go over from
// one's to the next's -- each made whole by its own numbers and the heights mixed, as blocks of two sizes cannot be.
inline void sets_at(const PlanetMacroMapData &p_map, const PlanetBiomeTable &p_biomes, const Vector3 &p_d, double r_much[MAX_SETS]) {
	for (int i = 0; i < MAX_SETS; ++i) {
		r_much[i] = 0.0;
	}
	if (!varied || p_biomes.count <= 0) {
		r_much[0] = 1.0;
		return;
	}
	const PlanetMacroSample is = p_map.sample(p_d);
	double weight[PlanetBiomeTable::MAX_BIOMES];
	double most = 0.0;
	int nearest = 0;
	double near = 1e30;
	for (int i = 0; i < p_biomes.count; ++i) {
		const double dt = double(is.temperature) - double(p_biomes.entries[i].anchor_temperature);
		const double dm = double(is.moisture) - double(p_biomes.entries[i].anchor_moisture);
		const double far = dt * dt + dm * dm;
		const double t = MAX(1.0 - far / (double(p_biomes.kernel_radius) * double(p_biomes.kernel_radius)), 0.0);
		weight[i] = t * t;
		most = MAX(most, weight[i]);
		if (far < near) {
			near = far;
			nearest = i;
		}
	}
	if (most <= 0.0) {
		weight[nearest] = most = 1.0;
	}
	double sum = 0.0;
	for (int i = 0; i < p_biomes.count; ++i) {
		const double much = MAX(weight[i] / most - 0.25, 0.0);
		weight[i] = much * much;
		sum += weight[i];
	}
	for (int i = 0; i < p_biomes.count; ++i) {
		r_much[CLAMP(p_biomes.entries[i].cliff_set, 0, MAX_SETS - 1)] += weight[i] / sum;
	}
}

// How much the ground is cliff at `p_d`, 0 to 1. `p_strength` the planet's and the plan's freedom there, together.
inline double share_at(const PlanetMacroMapData &p_map, const PlanetBiomeTable &p_biomes, const double p_height_scale,
		const double p_radius, const Vector3 &p_d, const double p_strength) {
	double h = 0.0;
	double ground = 0.0;
	double slope = 0.0;
	Vector3 rise;
	lie(p_map, p_height_scale, p_radius, p_d, h, ground, slope, rise);
	double much[MAX_SETS];
	sets_at(p_map, p_biomes, p_d, much);
	double share = 0.0;
	for (int i = 0; i < MAX_SETS; ++i) {
		share += much[i] > 0.0 ? much[i] * share_of(shapes[i], slope) : 0.0;
	}
	return share * MIN(p_strength, 1.0);
}

// What the cliffs add to the ground's height at `p_d`, m.
inline double offset(const PlanetMacroMapData &p_map, const PlanetBiomeTable &p_biomes, const double p_height_scale, const double p_radius,
		const Vector3 &p_d, const double p_strength) {
	if (p_strength <= 0.0) {
		return 0.0;
	}
	double h = 0.0;
	double ground = 0.0;
	double s = 0.0;
	Vector3 rise;
	lie(p_map, p_height_scale, p_radius, p_d, h, ground, s, rise);
	double much[MAX_SETS];
	sets_at(p_map, p_biomes, p_d, much);
	const Vector3 q = p_d * p_radius;
	double sum = 0.0;
	for (int i = 0; i < MAX_SETS; ++i) {
		const Shape &c = shapes[i];
		const double share = much[i] > 0.0 ? much[i] * share_of(c, s) : 0.0;
		if (share <= 0.0) {
			continue;
		}
		const double cut = c.cuts > 0.0 ? cuts_at(q + p_d * (DEEP * ground), c.cuts, c.cut_wide) : 0.0;
		// Between them all, the hill, sunk.
		double is = ground - 0.35 * s * c.middle;
		is = stack(c, p_map, p_height_scale, p_radius, q, p_d, rise, s, cut, c.large, -s * c.sunk * c.large, 51u, is);
		is = stack(c, p_map, p_height_scale, p_radius, q, p_d, rise, s, cut, c.middle, (s * (c.stand - c.sunk)) * c.middle, 101u, is);
		is = stack(c, p_map, p_height_scale, p_radius, q, p_d, rise, s, 0.5 * cut, c.small_ones, MIN(s, STAND_SLOPE) * (c.stand - c.sunk) * c.small_ones, 151u, is);
		sum += (is - h) * share;
	}
	return sum * MIN(p_strength, 1.0);
}

} // namespace PlanetCliff
