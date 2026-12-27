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

// Cliffs: blocks of rock where the planet's map is steep, added to the ground's height -- so they are the ground, to
// everything that asks where it is: the collider, the walker, shots, digging, the servers. planet-demo's docs/CLIFFS.md.
//
// The GLSL twin is planet-demo's shaders/planet_cliffs.gdshaderinc: CHANGE ONE AND CHANGE THE OTHER. The shader leaves out
// blocks finer than what it draws with; here every one is whole.
//
// Upright faces and nearly level tops in three sizes, each size standing on the one before. Where blocks overlap the highest
// is the ground, and a floor lies a little under it all, so f stays one height a direction, continuous, with no pits.
//
// The lattice is of the planet's own metres (direction * radius), which the shader has in float32: 0.5 mm at 8 km of radius,
// a quarter of a metre at Earth's. For small planets.
namespace PlanetCliff {

struct Size {
	double wide; // m, along the wall and into it
	double tall; // m
	double out; // m, how far one stands out or back
	double turn; // how far one is turned along the wall, m a metre
};

inline constexpr double SLOPE_FROM = 0.75; // Rise over run of the ground where they start,
inline constexpr double SLOPE_WHOLE = 1.5; // and where they are whole.
inline constexpr double STEEPEST = 6.0; // Ground steeper than this has the blocks of this.
inline constexpr Size MASS = { 130.0, 200.0, 16.0, 0.10 };
inline constexpr Size SLAB = { 34.0, 54.0, 8.0, 0.50 };
inline constexpr Size CHIP = { 15.0, 24.0, 1.0, 0.25 };
inline constexpr double MASS_STEEP = 1.25; // How many times steeper than the ground a mass's face is;
inline constexpr double SLAB_STEEP = 6.0; // rise over run of a slab's,
inline constexpr double SLAB_STEEPER_MIN = 1.5; // which is at least and at most this many times what it stands on;
inline constexpr double SLAB_STEEPER_MAX = 5.0;
inline constexpr double CHIP_STEEP = 1.2; // and as the first, a chip's.
inline constexpr double MASS_UNDER = 20.0; // m, how far under the ground they are on the creases between them may go.
inline constexpr double SLAB_UNDER = 11.88;
inline constexpr double CHIP_UNDER = 1.2;
inline constexpr double LIFT = 12.0; // m, all of it raised: as much over the smooth ground as under it.

// The most they add to the ground's height, and the most they take from it, m. A block's top is at most 0.62 of its height
// over its middle, and its face crosses the top no further under the middle than half of (0.55 of the height and what it
// stands out by).
inline constexpr double most_rise(const Size &p_size, const double p_slope) {
	return 0.88 * (0.62 * p_size.tall + (0.55 * p_size.tall + p_slope * (p_size.out + p_size.wide * p_size.turn)) / 1.9);
}
inline constexpr double MAX_RISE = most_rise(MASS, STEEPEST) + most_rise(SLAB, STEEPEST) + most_rise(CHIP, STEEPEST) + LIFT;
inline constexpr double MAX_FALL = MASS_UNDER + SLAB_UNDER + CHIP_UNDER;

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

// One size of blocks on ground `p_h` m high, where the direction `p_d` times the radius is `p_q`: how high the ground is with
// them. `p_a` down the wall, `p_b` along it, `p_s` its rise over run, `p_on` that of what they stand on, `p_steep` how many
// times steeper than it a face is, `p_under` how far under `p_h` it may go, m.
//
// All 27 that can reach are asked. With the nearest 8 the ground tore, metres high, where one was left out.
inline double blocks(const Vector3 &p_q, const double p_h, const Vector3 &p_d, const Vector3 &p_a, const Vector3 &p_b,
		const double p_s, const double p_on, const Size &p_size, const double p_steep, const double p_under, const uint32_t p_salt) {
	// They rise and dip along the wall: level, they lay in rows like masonry wherever the lattice is level with the ground.
	const double bent = 20.4 * PlanetDetMath::sin(p_q.x * 0.0151 - p_q.y * 0.0094 + p_q.z * 0.0132) +
			9.6 * PlanetDetMath::sin(-p_q.x * 0.0290 + p_q.y * 0.0335 + p_q.z * 0.0271);
	const double high = p_h + bent;
	const Vector3 p = p_q / p_size.wide + p_d * (high / p_size.tall);
	const double bx = Math::floor(double(p.x));
	const double by = Math::floor(double(p.y));
	const double bz = Math::floor(double(p.z));
	const double side = MAX(8.0, 2.2 * p_on);
	double best = high - p_under;
	for (int k = 0; k < 27; ++k) {
		const int cx = k % 3 - 1;
		const int cy = (k / 3) % 3 - 1;
		const int cz = k / 9 - 1;
		const Vector3 mid(p.x - (bx + cx + 0.5), p.y - (by + cy + 0.5), p.z - (bz + cz + 0.5));
		if (mid.dot(p_d) > 1.4) {
			continue; // Wholly under the ground here.
		}
		double r[4];
		hash4(int64_t(bx) + cx, int64_t(by) + cy, int64_t(bz) + cz, p_salt, r);
		const Vector3 off(mid.x - (r[0] - 0.5) * 0.5, mid.y - (r[1] - 0.5) * 0.5, mid.z - (r[2] - 0.5) * 0.5);
		const double up = off.dot(p_d);
		const Vector3 level = off - p_d * up;
		const double y = up * p_size.tall; // How far the ground here is over the block's middle, m,
		const double v = level.dot(p_b) * p_size.wide; // how far along the wall from it, and down it.
		const double u = level.dot(p_a) * p_size.wide;
		const double top = p_size.tall * (0.40 + 0.22 * r[1]);
		const double turn = (r[2] - 0.5) * 2.0 * p_size.turn;
		const double low = -y - 0.55 * p_size.tall; // Under its foot, m.
		const double face = p_steep * (y - 0.15 * top + p_s * ((r[3] - 0.5) * 2.0 * p_size.out + v * turn) - MAX(low, 0.0));
		const double flat_top = top + 0.12 * (y - top);
		const double by_v = Math::abs(v) - p_size.wide * (0.42 + 0.20 * r[0]);
		const double by_u = Math::abs(u) - p_size.wide * 0.6;
		best = MAX(best, high - y + MIN(face, flat_top) - side * MAX(MAX(by_v, by_u), 0.0));
	}
	return best - bent;
}

// What the cliffs add to the ground's height at `p_d`, m. `p_strength` the planet's and the plan's freedom there, together.
inline double offset(const PlanetMacroMapData &p_map, const double p_height_scale, const double p_radius, const Vector3 &p_d,
		const double p_strength) {
	if (p_strength <= 0.0) {
		return 0.0;
	}
	// The ground's slope over 40 m, from the map alone.
	const Vector3 e1 = p_d.cross(Math::abs(p_d.y) < 0.9 ? Vector3(0, 1, 0) : Vector3(1, 0, 0)).normalized();
	const Vector3 e2 = p_d.cross(e1);
	const double arm = 20.0 / p_radius;
	const double s1 = double(p_map.sample((p_d + e1 * arm).normalized()).height) - double(p_map.sample((p_d - e1 * arm).normalized()).height);
	const double s2 = double(p_map.sample((p_d + e2 * arm).normalized()).height) - double(p_map.sample((p_d - e2 * arm).normalized()).height);
	const Vector3 slope = (e1 * s1 + e2 * s2) * (p_height_scale / 40.0);
	const double steep = slope.length();
	if (steep <= SLOPE_FROM) {
		return 0.0;
	}
	const double t = CLAMP((steep - SLOPE_FROM) / (SLOPE_WHOLE - SLOPE_FROM), 0.0, 1.0);
	const double share = t * t * (3.0 - 2.0 * t) * MIN(p_strength, 1.0);

	const double s = MIN(steep, STEEPEST);
	const Vector3 a = -slope / steep;
	const Vector3 b = p_d.cross(a);
	const Vector3 q = p_d * p_radius;
	const double h = p_height_scale * (double(p_map.sample(p_d).height) - 0.5);
	const double on = s * MASS_STEEP;
	double at = blocks(q, h, p_d, a, b, s, s, MASS, MASS_STEEP, MASS_UNDER, 51u) + LIFT;
	at = blocks(q, at, p_d, a, b, s, on, SLAB, CLAMP(SLAB_STEEP / on, SLAB_STEEPER_MIN, SLAB_STEEPER_MAX), SLAB_UNDER, 101u);
	at = blocks(q, at, p_d, a, b, s, on, CHIP, CHIP_STEEP, CHIP_UNDER, 301u);
	return (at - h) * share;
}

} // namespace PlanetCliff
