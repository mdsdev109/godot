/**************************************************************************/
/*  planet_ice.h                                                          */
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
#include "core/math/planet_cliffs.h"
#include "core/math/planet_det_math.h"
#include "core/math/vector3.h"

#include <cstdint>

// Ice on a cold sea. planet-demo's docs/SEA_ICE.md.
//
// Bergs stand on the bed and are the ground's own height (`surface`). All the rest -- floes, cakes, bits, blocks -- floats:
// slabs with a top and an underside and water below (`Slab`), which stand still. Whatever asks only how high the ground is has a
// slab's top, going down to the bed at its sides (PlanetFieldData::eval_radius); whoever can be under one asks what is solid at
// a height (PlanetFieldData::solid_at).
//
// The GLSL twin, planet-demo's shaders/planet_ice.gdshaderinc, has the bergs, how much ice there is and how still the sea is for
// it, and the slabs' outlines for far off: CHANGE ONE AND CHANGE THE OTHER. Near by the slabs are drawn from these very ones
// (PlanetField3D::ice_mesh).
//
// Where they lie over each other the highest is the surface. How much ice there is, 0 to 1, moves their sides in and out.
namespace PlanetIce {

inline constexpr double UNDER = 0.7; // How steep a berg's side is under water, of what it is over it.
inline constexpr double CORNER = 0.20; // How far a berg's corners are worn, m of height for each m of its half width,
inline constexpr double RIM = 0.10; // and the edge of its top, of its height.
inline constexpr double WORN_MOST = 20.0; // m: no wear moves its sides farther.
inline constexpr double SHORE_FROM = 0.6; // m over the sea the shore's ice starts on the land,
inline constexpr double SHORE_WHOLE = 0.8; // and under it, where it is whole.
inline constexpr double HIGHEST = 75.0; // m over the sea: none is higher.
inline constexpr double SLAB_HIGHEST = 10.0; // Nor any slab: a block, its lean and all.
inline constexpr double SLAB_DEEPEST = 12.0; // m under it none reaches.
inline constexpr double STEEPEST = 48.0; // m a metre its sides add to the ground's slope, at most. Checked by measurement (35).

// One size of them.
struct Pieces {
	double size; // m: one in a cell this wide,
	uint32_t salt;
	double have; // in this share of the cells.
	double wide; // Half its width, of its size: the least,
	double wide_more; // and how much wider some are.
	double top; // m over the sea: the lowest,
	double top_more; // and how much higher some are.
	double tilt; // Rise over run its top may lean,
	double side; // and its sides have.
	double tower; // How much higher a second block on it stands, of its height.
};

inline double smooth(const double p_from, const double p_to, const double p_x) {
	const double t = CLAMP((p_x - p_from) / (p_to - p_from), 0.0, 1.0);
	return t * t * (3.0 - 2.0 * t);
}

// A slow noise, 0 to 1, its cells `p_size` m wide.
inline double drift(const Vector3 &p_q, const double p_size, const uint32_t p_salt) {
	const Vector3 p = p_q / p_size;
	const double b[3] = { Math::floor(double(p.x)), Math::floor(double(p.y)), Math::floor(double(p.z)) };
	double f[3] = { p.x - b[0], p.y - b[1], p.z - b[2] };
	for (double &v : f) {
		v = v * v * (3.0 - 2.0 * v);
	}
	double sum = 0.0;
	for (int k = 0; k < 8; ++k) {
		double r[4];
		PlanetCliff::hash4(int64_t(b[0]) + (k & 1), int64_t(b[1]) + ((k >> 1) & 1), int64_t(b[2]) + (k >> 2), p_salt, r);
		sum += r[0] * ((k & 1) ? f[0] : 1.0 - f[0]) * ((k & 2) ? f[1] : 1.0 - f[1]) * ((k & 4) ? f[2] : 1.0 - f[2]);
	}
	return sum;
}

// How much ice a sea has by its biomes' numbers alone (PlanetBiomeProfileData::sea_ice), 0 to 1.
inline double cold_at(const PlanetBiomeTable &p_biomes, const PlanetMacroSample &p_map) {
	const double reach = double(p_biomes.kernel_radius) * double(p_biomes.kernel_radius);
	double sum = 0.0;
	double all = 0.0;
	double near = 1e30;
	double nearest = 0.0;
	for (int i = 0; i < p_biomes.count; ++i) {
		const double dt = double(p_map.temperature) - double(p_biomes.entries[i].anchor_temperature);
		const double dm = double(p_map.moisture) - double(p_biomes.entries[i].anchor_moisture);
		const double far = dt * dt + dm * dm;
		const double t = MAX(1.0 - far / reach, 0.0);
		sum += t * t * double(p_biomes.entries[i].sea_ice);
		all += t * t;
		if (far < near) {
			near = far;
			nearest = double(p_biomes.entries[i].sea_ice);
		}
	}
	return all > 0.0 ? sum / all : nearest;
}

// And how much there is at a place: more in some waters than in others, and along a shore, where it holds. `p_depth` the sea's by the map alone:
// by the ground itself every floe's outline was the bed's.
inline double amount(const double p_cold, const Vector3 &p_q, const double p_depth) {
	const double n = 0.7 * drift(p_q, 520.0, 811u) + 0.3 * drift(p_q, 150.0, 812u);
	return CLAMP(p_cold + (n - 0.5) * 0.9 * smooth(0.0, 0.25, p_cold) * (1.0 - 0.75 * smooth(0.7, 1.0, p_cold)) +
					0.45 * (1.0 - smooth(1.0, 16.0, p_depth)) * smooth(0.05, 0.3, p_cold),
			0.0, 1.0);
}

// Ice keeps to the land it came off: what is left of it over a sea `p_depth` m deep by the map, less from the first of two depths and none from the
// second. On the game's planets 45 m is some 100 to 150 m off a shore, 70 m some 150 to 200 (the user, 2026-12-28).
inline constexpr double FLOES_TO[2] = { 25.0, 45.0 };
inline constexpr double BERGS_TO[2] = { 45.0, 70.0 };
inline double inshore(const double p_to[2], const double p_depth) {
	return 1.0 - smooth(p_to[0], p_to[1], p_depth);
}

// How a berg is worn at a place: how far its shape is moved aside there, m, how far out its sides stand, m, and how much of its height is
// on or off. Bays in it, and three sizes of scoop with sharp edges between them.
struct Worn {
	double aside[3] = {};
	double out = 0.0;
	double lift = 0.0;
};

struct Wear {
	double size; // m across
	double aside; // m, at most: to either side the first, in and out the others
	double lift; // of its height, at most
};
inline constexpr Wear WEARS[] = { { 46.0, 9.0, 0.40 }, { 15.0, 6.0, 0.24 }, { 5.0, 2.4, 0.08 }, { 1.9, 0.8, 0.025 } };
inline constexpr uint32_t WEAR_SALT = 821u; // and the three after it

inline Worn worn(const Vector3 &p_q) {
	Worn w;
	uint32_t salt = WEAR_SALT;
	for (const Wear &wear : WEARS) {
		const Vector3 p = p_q / wear.size;
		const double b[3] = { Math::floor(double(p.x)), Math::floor(double(p.y)), Math::floor(double(p.z)) };
		double f[3] = { p.x - b[0], p.y - b[1], p.z - b[2] };
		for (double &v : f) {
			v = v * v * (3.0 - 2.0 * v);
		}
		double n[4] = {};
		for (int k = 0; k < 8; ++k) {
			double r[4];
			PlanetCliff::hash4(int64_t(b[0]) + (k & 1), int64_t(b[1]) + ((k >> 1) & 1), int64_t(b[2]) + (k >> 2), salt, r);
			const double much = ((k & 1) ? f[0] : 1.0 - f[0]) * ((k & 2) ? f[1] : 1.0 - f[1]) * ((k & 4) ? f[2] : 1.0 - f[2]);
			for (int c = 0; c < 4; ++c) {
				n[c] += r[c] * much;
			}
		}
		if (salt == WEAR_SALT) {
			for (int c = 0; c < 3; ++c) {
				w.aside[c] = (n[c] * 2.0 - 1.0) * wear.aside;
			}
			w.lift = (n[3] * 2.0 - 1.0) * wear.lift;
		} else {
			w.out += (0.35 - Math::abs(n[0] * 2.0 - 1.0)) * wear.aside;
			w.lift += (0.35 - Math::abs(n[3] * 2.0 - 1.0)) * wear.lift;
		}
		++salt;
	}
	return w;
}

// The lower of two, their edge worn over `p_k` m of height.
inline double lower(const double p_a, const double p_b, const double p_k) {
	const double h = CLAMP(0.5 + 0.5 * (p_b - p_a) / p_k, 0.0, 1.0);
	return p_b + (p_a - p_b) * h - p_k * h * (1.0 - h);
}

// The higher of `p_best` and the bergs `p` at `p_q`, m over the sea. `p_in` how far their sides are moved, of their size; `p_tall` times
// their height; `p_low` what lies between them. A block of six sides, a second on it off its middle, their corners rounded and the whole
// of it worn: of planes alone they were a toy's (the user, 2026-12-28).
// `p_bed_at` the map's bed at a place, m over the sea: a berg stands whole, or not at all, by how deep it is at its middle.
template <typename Bed>
inline double stack(const Pieces &p, const double p_radius, const Vector3 &p_q, const double p_in, const double p_tall, const double p_low, double p_best, const Bed &p_bed_at) {
	static constexpr double SIX[6][2] = { { 1.0, 0.0 }, { 0.5, 0.866 }, { -0.5, 0.866 }, { -1.0, 0.0 }, { -0.5, -0.866 }, { 0.5, -0.866 } };
	if (p.wide + p.wide_more + p_in <= 0.0) {
		return p_best;
	}
	const double whole = smooth(0.0, 0.06, p_tall);
	bool wear_known = false;
	Worn wear;
	const int64_t bx = int64_t(Math::floor(double(p_q.x) / p.size));
	const int64_t by = int64_t(Math::floor(double(p_q.y) / p.size));
	const int64_t bz = int64_t(Math::floor(double(p_q.z) / p.size));
	for (int k = 0; k < 27; ++k) {
		const int64_t cx = bx + k % 3 - 1;
		const int64_t cy = by + (k / 3) % 3 - 1;
		const int64_t cz = bz + k / 9 - 1;
		double r[4];
		PlanetCliff::hash4(cx, cy, cz, p.salt, r);
		if (r[3] > p.have) {
			continue;
		}
		const Vector3 at = Vector3(cx + 0.5 + (r[0] - 0.5) * 0.6, cy + 0.5 + (r[1] - 0.5) * 0.6, cz + 0.5 + (r[2] - 0.5) * 0.6) * p.size;
		const double r_at = at.length();
		if (Math::abs(r_at - p_radius) > 0.65 * p.size) {
			continue; // Not of this ground: the lattice is of space.
		}
		const Vector3 off = p_q - at * (p_radius / r_at);
		const double out = double(off.length()) / p.size;
		if (out >= 1.0) {
			continue;
		}
		double r2[4];
		PlanetCliff::hash4(cx, cy, cz, p.salt + 1u, r2);
		const double wide = (p.wide + p.wide_more * r2[2] + p_in) * p.size;
		if (wide <= 0.0) {
			continue;
		}
		const Vector3 t1 = at.cross(Vector3(r2[2] - 0.5, r2[3] - 0.5, r2[0] - 0.5)).normalized();
		const Vector3 t2 = at.cross(t1).normalized();
		double p1 = off.dot(t1);
		double p2 = off.dot(t2);
		// It comes up from what lies round it as it grows from nothing, and goes down to it where the sea shoals, its lean and all.
		const double from = p_low < 0.0 ? p_low / UNDER : p_low;
		const double top = from + ((p.top + p.top_more * r2[3]) * p_tall - from) * smooth(0.0, 0.08 * p.size, wide) * whole;
		const double higher = top + MAX(top, 0.0) * p.tower * r2[1];
		// The second stands off its middle, and leans the other way.
		const double s1 = (r2[2] - 0.5) * 1.1 * wide;
		const double s2 = (r2[3] - 0.5) * 1.1 * wide;
		const double broad = 0.35 + 0.5 * r[2];
		double way1[6];
		double way2[6];
		double slope[6];
		double reach[6];
		double reach2[6];
		double nearest = 1e30;
		double nearest2 = 1e30;
		for (int j = 0; j < 6; ++j) {
			const double m0 = PlanetCliff::fract(r[0] * 7.0 + r2[1] * 5.0 + j * 0.618);
			const double m1 = PlanetCliff::fract(r[1] * 11.0 + r2[2] * 5.0 + j * 0.755);
			const double m2 = PlanetCliff::fract(r[2] * 13.0 + r2[3] * 5.0 + j * 0.570);
			way1[j] = SIX[j][0] + (m0 - 0.5) * 0.9;
			way2[j] = SIX[j][1] + (m1 - 0.5) * 0.9;
			const double way = Math::sqrt(way1[j] * way1[j] + way2[j] * way2[j]);
			way1[j] /= way;
			way2[j] /= way;
			slope[j] = p.side * (0.7 + 0.6 * m2);
			reach[j] = wide * (0.65 + 0.45 * m1);
			reach2[j] = s1 * way1[j] + s2 * way2[j] + wide * broad * (0.7 + 0.5 * m0);
			const double far = p1 * way1[j] + p2 * way2[j] - WORN_MOST;
			nearest = MIN(nearest, top - slope[j] * (far - reach[j]));
			nearest2 = MIN(nearest2, higher - slope[j] * (far - reach2[j]));
		}
		const double rim = 0.01 + 1.5 * whole + RIM * MAX(top, 0.0);
		if (MAX(nearest, nearest2) + rim < from) {
			continue; // However it is worn it does not come this far.
		}
		if (-p_bed_at(at / r_at) > BERGS_TO[0] + (BERGS_TO[1] - BERGS_TO[0]) * r2[0]) {
			continue; // Too far out, each by a depth of its own.
		}
		if (!wear_known) {
			wear = worn(p_q);
			wear_known = true;
		}
		p1 += wear.aside[0] * t1.x + wear.aside[1] * t1.y + wear.aside[2] * t1.z;
		p2 += wear.aside[0] * t2.x + wear.aside[1] * t2.y + wear.aside[2] * t2.z;
		double is = top - slope[0] * (p1 * way1[0] + p2 * way2[0] - wear.out - reach[0]);
		double second = higher - slope[0] * (p1 * way1[0] + p2 * way2[0] - wear.out - reach2[0]);
		for (int j = 1; j < 6; ++j) {
			const double far = p1 * way1[j] + p2 * way2[j] - wear.out;
			is = lower(is, top - slope[j] * (far - reach[j]), CORNER * wide);
			second = lower(second, higher - slope[j] * (far - reach2[j]), CORNER * broad * wide);
		}
		const double lean = ((r2[0] - 0.5) * p1 + (r2[1] - 0.5) * p2) * 2.0 * p.tilt * whole;
		is = lower(is, top + lean + MAX(top, 0.0) * wear.lift, rim);
		second = lower(second, higher - 2.0 * lean + MAX(higher, 0.0) * wear.lift, rim);
		is = -lower(-is, -second, rim);
		is = is < 0.0 ? is * UNDER : is;
		if (is > p_low) {
			// None reaches out of the cells looked through.
			p_best = MAX(p_best, p_low + (is - p_low) * (1.0 - smooth(0.8, 1.0, out)));
		}
	}
	return p_best;
}

inline constexpr Pieces BERGS = { 260.0, 807u, 0.5, 0.05, 0.18, 7.0, 24.0, 0.12, 2.6, 0.7 };

// The ground at `p_d`, m over the sea, bergs and all, where without them it is `p_bed` m over it (less than 0 under it), by the map
// alone `p_map_bed`, and its ice `p_cold` (cold_at).
template <typename Bed>
inline double surface(const double p_cold, const double p_radius, const Vector3 &p_d, const double p_bed, const double p_map_bed, const Bed &p_bed_at) {
	const double deep = smooth(2.0, 30.0, -p_bed);
	if (p_cold <= 0.01 || deep <= 0.0) {
		return p_bed;
	}
	const Vector3 q = p_d * p_radius;
	const double much = amount(p_cold, q, -p_map_bed);
	return stack(BERGS, p_radius, q, -0.25 + 0.25 * smooth(0.06, 0.25, much), deep, p_bed, p_bed, p_bed_at);
}

// How high the sea's three moving sets of waves (OceanWaves), `r_high`, m, are left where there is this much ice: as they are in a calm, all but,
// and in a storm no higher than the floes it goes between, so that now and then one is washed over.
inline constexpr double AMONG[3] = { 0.16, 0.17, 0.11 }; // the most each set comes to there
inline void calm(const double p_much, double r_high[3]) {
	const double t = smooth(0.08, 0.36, p_much);
	for (int s = 0; s < 3; ++s) {
		r_high[s] *= 1.0 - t * r_high[s] / (r_high[s] + AMONG[s]);
	}
}

// ---------------------------------------------------------------- what floats

// Large floes, cakes of a few metres, the bits between them, and thick blocks. The larger the higher it lies, so that where two sizes meet the
// smaller goes under. Of one size none lies on another: where two would, each ends short of the other, whatever is left between them filled by the
// next size down.
enum Kind { FLOE, CAKE, BIT, BLOCK, KINDS };

struct SlabKind {
	Pieces p; // Its `side` and `tower` not used.
	int corners; // round its edge
	double most; // None reaches further from its middle, of its size.
	double draft; // How deep it lies: this,
	double draft_more; // and this much for each metre over the water.
};

inline constexpr SlabKind SLABS[KINDS] = {
	{ { 68.0, 801u, 1.0, 0.0, 0.16, 0.50, 0.70, 0.0, 0.0, 0.0 }, 28, 0.76, 1.2, 1.6 },
	{ { 27.0, 803u, 0.9, 0.0, 0.16, 0.28, 0.30, 0.012, 0.0, 0.0 }, 18, 0.70, 0.8, 1.6 },
	{ { 8.5, 809u, 0.7, 0.0, 0.20, 0.14, 0.22, 0.05, 0.0, 0.0 }, 10, 0.95, 0.35, 1.6 },
	{ { 58.0, 805u, 0.24, 0.05, 0.17, 0.80, 2.60, 0.10, 0.0, 0.0 }, 14, 0.40, 2.0, 1.4 },
};
inline constexpr int MOST_CORNERS = 28;
inline constexpr double LIP = 0.88; // How high its edge stands, of its top.
inline constexpr double SKIRT = 16.0; // m a metre its sides go on down past its edge, for who asks only how high the ground is.
inline constexpr double JITTER = 0.6; // How far from its cell's middle one's is, at most, of its size, both ways together.

// How far out a kind's sides are where there is `p_much` ice, of its size.
inline double slab_in(const int p_kind, const double p_much) {
	switch (p_kind) {
		case FLOE:
			return -0.14 + 0.60 * smooth(0.3, 1.0, p_much);
		case CAKE:
			return -0.15 + 0.50 * smooth(0.25, 0.75, p_much);
		case BIT:
			return -0.18 + 0.48 * smooth(0.2, 0.55, p_much);
		default:
			return -0.22 + 0.22 * smooth(0.15, 0.4, p_much);
	}
}

// One of them: its middle on the sea, two ways along it, and a ring of corners round it. `o1`, `o2` m from its middle along those; heights m over
// the sea. How far out a point is goes from 0 in the middle to 1 on the line between two corners, and how high the slab is there goes by that
// alone, and its lean: so it is made of flat faces, and a mesh of them (PlanetField3D::ice_mesh) is it, not near it.
struct Slab {
	Vector3 at; // From the planet's middle, a unit.
	Vector3 t1;
	Vector3 t2;
	int kind = 0;
	double own = 0.0; // A number of its own, 0 to 1.
	double top = 0.0;
	double lean[2] = {};
	double deep = 0.0; // How far under the sea its underside is,
	double brink = 0.0; // and over it (less than 0: under it) its edge, where it is widest.
	int corners = 0;
	int walls = 0; // What its edge is held in by: the way each faces, by how far off it is.
	double wall[6 + 26][2] = {};
	double widest = 0.0;
	double lump[8] = {}; // How far its edge is in, round it,
	double nick[MOST_CORNERS] = {}; // and at each corner.
	double mid = 0.0; // How wide it is about, from its middle.
	double brow = 0.0; // How far out its top ends,
	double lip = 0.0; // the worn edge of that,
	double foot = 0.0; // and its underside.

	// How far its edge is from its middle at a corner, whose way is given back.
	double corner(const int p_i, double &r_1, double &r_2) const {
		const int i = (p_i % corners + corners) % corners;
		const double turn = PlanetDetMath::PI * 2.0 * i / corners;
		r_1 = PlanetDetMath::cos(turn);
		r_2 = PlanetDetMath::sin(turn);
		// The nearest wall that way, all but, the corner between two only a little worn.
		double sum = 1.0 / widest;
		sum *= sum;
		sum *= sum;
		sum *= sum;
		sum *= sum;
		for (int j = 0; j < walls; ++j) {
			double c = r_1 * wall[j][0] + r_2 * wall[j][1];
			if (c > 0.0) {
				c *= c;
				c *= c;
				c *= c;
				sum += c * c;
			}
		}
		const double round = double(i) * 8.0 / corners;
		const int k = int(round);
		const double f = smooth(0.0, 1.0, round - k);
		const double in = 0.13 * (lump[k & 7] * (1.0 - f) + lump[(k + 1) & 7] * f) + 0.08 * nick[i];
		return (1.0 - in) / Math::sqrt(Math::sqrt(Math::sqrt(Math::sqrt(sum))));
	}

	// How far out a point is.
	double out_at(const double p_o1, const double p_o2) const {
		const double turn = PlanetDetMath::atan2(p_o2, p_o1) / (PlanetDetMath::PI * 2.0) * corners;
		const int i = int(Math::floor(turn));
		double a1, a2, b1, b2;
		const double a = corner(i, a1, a2);
		const double b = corner(i + 1, b1, b2);
		const double turned = a1 * b2 - a2 * b1;
		return ((p_o1 * b2 - p_o2 * b1) / a + (a1 * p_o2 - a2 * p_o1) / b) / turned;
	}

	// Its top and its underside there: past its edge the one falls away under the other.
	void at_point(const double p_o1, const double p_o2, double &r_top, double &r_under) const {
		const double out = out_at(p_o1, p_o2);
		const double leans = lean[0] * p_o1 + lean[1] * p_o2;
		const double past = out > 1.0 ? Math::sqrt(p_o1 * p_o1 + p_o2 * p_o2) * (1.0 - 1.0 / out) * SKIRT : 0.0;
		if (out <= brow) {
			r_top = top;
		} else if (out <= lip) {
			r_top = top - (1.0 - LIP) * top * (out - brow) / (lip - brow);
		} else {
			r_top = LIP * top + (brink - LIP * top) * MIN((out - lip) / (1.0 - lip), 1.0) - past;
		}
		r_under = out <= foot ? -deep : -deep + (brink + deep) * MIN((out - foot) / (1.0 - foot), 1.0) + past;
		r_top += leans;
		r_under += leans;
	}
};

// The slab of a cell of its kind's lattice, before how much ice there is where it lies is known: that is asked for its middle, and
// `finish` makes it. False for none.
struct SlabSeed {
	int64_t c[3];
	double r[4];
	Vector3 at;
};

inline bool slab_seed(const int p_kind, const double p_radius, const int64_t p_x, const int64_t p_y, const int64_t p_z, SlabSeed &r_seed) {
	const Pieces &p = SLABS[p_kind].p;
	PlanetCliff::hash4(p_x, p_y, p_z, p.salt, r_seed.r);
	if (r_seed.r[3] > p.have) {
		return false;
	}
	const Vector3 at = Vector3(p_x + 0.5 + (r_seed.r[0] - 0.5) * JITTER, p_y + 0.5 + (r_seed.r[1] - 0.5) * JITTER, p_z + 0.5 + (r_seed.r[2] - 0.5) * JITTER) * p.size;
	const double r_at = at.length();
	if (Math::abs(r_at - p_radius) > 0.6 * p.size) {
		return false; // Not of this sea: the lattice is of space.
	}
	r_seed.at = at / r_at;
	r_seed.c[0] = p_x;
	r_seed.c[1] = p_y;
	r_seed.c[2] = p_z;
	return true;
}

// `p_much` ice there is at its middle, the sea `p_depth` m deep there by the map.
inline bool slab_finish(const int p_kind, const double p_radius, const SlabSeed &p_seed, const double p_much, const double p_depth, Slab &r_slab) {
	static constexpr double SIX[6][2] = { { 1.0, 0.0 }, { 0.5, 0.866 }, { -0.5, 0.866 }, { -1.0, 0.0 }, { -0.5, -0.866 }, { 0.5, -0.866 } };
	const SlabKind &kind = SLABS[p_kind];
	const Pieces &p = kind.p;
	const double *r = p_seed.r;
	if (p_depth < 0.5) {
		return false; // Its middle is on the land.
	}
	const double large = r[3] / p.have; // of its kind, 0 to 1
	const double wide = (p.wide + p.wide_more * large + slab_in(p_kind, p_much)) * p.size;
	if (wide <= 0.03 * p.size) {
		return false;
	}
	double r2[4];
	PlanetCliff::hash4(p_seed.c[0], p_seed.c[1], p_seed.c[2], p.salt + 1u, r2);
	Slab &s = r_slab;
	s.kind = p_kind;
	s.own = r2[3];
	s.at = p_seed.at;
	s.t1 = s.at.cross(Vector3(r2[2] - 0.5, r2[3] - 0.5, r2[0] - 0.5)).normalized();
	s.t2 = s.at.cross(s.t1).normalized();
	s.corners = kind.corners;
	s.widest = 1.12 * wide;
	s.walls = 0;
	// The others of its kind about it: each is held off by how large the two are. Of two in one place the larger is there alone.
	const double share = 0.45 + 0.55 * large;
	const double gap = p.size * (0.018 - 0.012 * smooth(0.6, 1.0, p_much));
	for (int k = 0; k < 27; ++k) {
		SlabSeed other;
		if (k == 13 || !slab_seed(p_kind, p_radius, p_seed.c[0] + k % 3 - 1, p_seed.c[1] + (k / 3) % 3 - 1, p_seed.c[2] + k / 9 - 1, other)) {
			continue;
		}
		const Vector3 to = (other.at - s.at) * p_radius;
		const double d1 = to.dot(s.t1);
		const double d2 = to.dot(s.t2);
		const double dd = d1 * d1 + d2 * d2;
		const double far = Math::sqrt(dd);
		const double others = other.r[3] / p.have;
		if (far < 0.3 * p.size) {
			if (others > large) {
				return false;
			}
			continue;
		}
		const double reach = MAX(far * share / (share + 0.45 + 0.55 * others) - gap, 0.02 * p.size);
		s.wall[s.walls][0] = d1 / (far * reach);
		s.wall[s.walls][1] = d2 / (far * reach);
		++s.walls;
	}
	for (int j = 0; j < 6; ++j) {
		const double m0 = PlanetCliff::fract(r[0] * 7.0 + r2[1] * 5.0 + j * 0.618);
		const double m1 = PlanetCliff::fract(r[1] * 11.0 + r2[2] * 5.0 + j * 0.755);
		const double m2 = PlanetCliff::fract(r[2] * 13.0 + r2[3] * 5.0 + j * 0.570);
		const double way1 = SIX[j][0] + (m0 - 0.5) * 0.9;
		const double way2 = SIX[j][1] + (m1 - 0.5) * 0.9;
		const double reach = Math::sqrt(way1 * way1 + way2 * way2) * wide * (0.65 + 0.45 * m2);
		s.wall[s.walls][0] = way1 / reach;
		s.wall[s.walls][1] = way2 / reach;
		++s.walls;
	}
	PlanetCliff::hash4(p_seed.c[0], p_seed.c[1], p_seed.c[2], p.salt + 20u, s.lump);
	PlanetCliff::hash4(p_seed.c[0], p_seed.c[1], p_seed.c[2], p.salt + 40u, s.lump + 4);
	for (int i = 0; i < s.corners; ++i) {
		s.nick[i] = PlanetCliff::fract(s.lump[i & 3] * 31.0 + s.lump[4 + ((i >> 2) & 3)] * 17.0 + i * 0.618);
	}
	double a, b;
	s.mid = 0.25 * (s.corner(0, a, b) + s.corner(s.corners / 4, a, b) + s.corner(s.corners / 2, a, b) + s.corner(s.corners * 3 / 4, a, b));
	const double tall = p_kind == BLOCK ? 0.35 + 0.65 * smooth(2.0, 30.0, p_depth) : 1.0;
	s.top = MAX((p.top + p.top_more * r2[3]) * tall * smooth(0.0, 0.12 * p.size, s.mid), 0.1);
	s.lean[0] = (r2[0] - 0.5) * 2.0 * p.tilt;
	s.lean[1] = (r2[1] - 0.5) * 2.0 * p.tilt;
	s.deep = kind.draft + kind.draft_more * s.top;
	s.brink = -0.25 * s.deep;
	s.lip = 1.0 - MIN((0.35 * s.top + 0.08) / s.mid, 0.2);
	s.brow = s.lip - MIN((0.3 * s.top + 0.06) / s.mid, 0.25);
	s.foot = 1.0 - MIN(0.6 * s.deep / s.mid, 0.4);
	return true;
}

// Every slab that may lie over `p_q` (on the sea's sphere, `p_radius`): `p_much(at, r_depth)` how much ice there is there,
// `p_do(slab, o1, o2)`.
template <typename Much, typename Do>
inline void slabs_over(const double p_radius, const Vector3 &p_q, const Much &p_much, const Do &p_do) {
	for (int kind = 0; kind < KINDS; ++kind) {
		const double size = SLABS[kind].p.size;
		const double most = SLABS[kind].most * size;
		const int64_t bx = int64_t(Math::floor(double(p_q.x) / size));
		const int64_t by = int64_t(Math::floor(double(p_q.y) / size));
		const int64_t bz = int64_t(Math::floor(double(p_q.z) / size));
		for (int k = 0; k < 27; ++k) {
			SlabSeed seed;
			if (!slab_seed(kind, p_radius, bx + k % 3 - 1, by + (k / 3) % 3 - 1, bz + k / 9 - 1, seed)) {
				continue;
			}
			const Vector3 off = p_q - seed.at * p_radius;
			if (double(off.length_squared()) > most * most) {
				continue;
			}
			double depth = 0.0;
			const double much = p_much(seed.at, depth);
			Slab slab;
			if (slab_finish(kind, p_radius, seed, much, depth, slab)) {
				p_do(slab, double(off.dot(slab.t1)), double(off.dot(slab.t2)));
			}
		}
	}
}

} // namespace PlanetIce
