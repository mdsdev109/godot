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
// In tiers: a face, a ledge, the next face, each along the hill's own contour for as long as the hill is steep. Plates of rock in
// three sizes stand out of the wall or back, upright edges between them, the same from a face's foot to its top. f stays one
// height a direction, continuous: nothing leans out.
//
// The plates' lattice is of the planet's own metres (direction * radius), which the shader has in float32: 0.5 mm at 8 km of
// radius, a quarter of a metre at Earth's. For small planets.
namespace PlanetCliff {

struct Size {
	double wide; // m, how far apart
	double out; // m, how far out or back
	double turn; // how far one is turned, m a metre
	double round; // m, how round its edges are
};

inline constexpr double SLOPE_FROM = 0.60; // Rise over run of the ground where they start,
inline constexpr double SLOPE_WHOLE = 1.10; // and where they are whole.
inline constexpr double ARM = 40.0; // m: the ground's height and slope are of nine points this far round, four,
inline constexpr double ARM_BETWEEN = 22.0; // and four between them.
inline constexpr double TIER = 72.0; // m from a ledge to the next, on the whole:
inline constexpr double UNEVEN = 16.0; // m the ledges are off even steps,
inline constexpr double UNEVEN_RATE = 0.0323; // that wave's rate up the wall,
inline constexpr double UNEVEN_X = 0.0061; // and along it.
inline constexpr double UNEVEN_Y = 0.0083;
inline constexpr double UNEVEN_Z = -0.0072;
inline constexpr double TREAD = 0.12; // A ledge's slope, of the ground's.
inline constexpr double FACE = 6.0; // Rise over run of a face;
inline constexpr double STEEPER_MIN = 1.9; // the least and the most it is steeper than the ground.
inline constexpr double STEEPER_MAX = 5.0;
inline constexpr double ROUND_LIP = 0.20; // How much of a face its lip is rounded over,
inline constexpr double ROUND_FOOT = 0.26; // and its foot.
inline constexpr double OUT_SLOPE = 2.2; // Ground steeper than this has its plates stand out as on this.
inline constexpr Size PIER = { 120.0, 13.0, 0.25, 4.0 };
inline constexpr Size PLATE = { 46.0, 5.0, 0.22, 1.6 };
inline constexpr Size CHIP = { 17.0, 0.9, 0.12, 0.4 };
inline constexpr double SIDE = 1.2; // m out for a metre along, at a plate's edge.
inline constexpr double BEND_LONG = 20.0; // m the ledges rise and dip along the wall, in long waves
inline constexpr double BEND_SHORT = 5.0; // and in shorter.

// The most a plate stands out: its own, its turn as far along as it goes (its edge falls away faster), the two rounded together.
inline constexpr double most_out(const Size &p_size) {
	return p_size.out + (0.56 * p_size.wide + p_size.round) * p_size.turn * 1.733 + 0.25 * p_size.round;
}
// The most they raise the ground over the highest of the map round it, and the most they lower it under the lowest, m: a face's
// height, the unevenness of the tiers over it, and the plates.
inline constexpr double STEP = (1.0 - TREAD) * TIER * (1.0 + UNEVEN * UNEVEN_RATE);
inline constexpr double MAX_RISE = STEP + OUT_SLOPE * (most_out(PIER) + most_out(PLATE) + most_out(CHIP));
inline constexpr double MAX_FALL = STEP + OUT_SLOPE * 1.5 * (PIER.out + PLATE.out + CHIP.out);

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

// How far, m, plates of one size stand out of the wall where the direction times the radius is `p_q`. The one that stands out
// most is the wall, rounded into the next. None goes by which way the wall faces: turning with it they were sheared where the
// hill curves, into slivers and spikes.
inline double plates(const Vector3 &p_q, const Size &p_size, const uint32_t p_salt) {
	const Vector3 p = p_q / p_size.wide;
	const double bx = Math::floor(double(p.x));
	const double by = Math::floor(double(p.y));
	const double bz = Math::floor(double(p.z));
	double best = -1.5 * p_size.out; // Where none reaches.
	double second = best;
	for (int k = 0; k < 27; ++k) {
		const int cx = k % 3 - 1;
		const int cy = (k / 3) % 3 - 1;
		const int cz = k / 9 - 1;
		double r[4];
		hash4(int64_t(bx) + cx, int64_t(by) + cy, int64_t(bz) + cz, p_salt, r);
		const double x = (p.x - (bx + cx + 0.5 + (r[0] - 0.5) * 0.6)) * p_size.wide;
		const double y = (p.y - (by + cy + 0.5 + (r[1] - 0.5) * 0.6)) * p_size.wide;
		const double z = (p.z - (bz + cz + 0.5 + (r[2] - 0.5) * 0.6)) * p_size.wide;
		// Flat to its edge, then falling away, the corner rounded.
		const double over = Math::sqrt(x * x + y * y + z * z) - p_size.wide * (0.36 + 0.20 * r[0]);
		const double bend = CLAMP(over + p_size.round, 0.0, 2.0 * p_size.round);
		const double is = p_size.out * (r[3] * 2.0 - 1.0) + (x * (r[1] - 0.5) + y * (r[2] - 0.5) + z * (r[0] - 0.5)) * 2.0 * p_size.turn
				- SIDE * (bend * bend / (4.0 * p_size.round) + MAX(over - p_size.round, 0.0));
		if (is > best) {
			second = best;
			best = is;
		} else if (is > second) {
			second = is;
		}
	}
	const double near = MAX(p_size.round - (best - second), 0.0) / p_size.round;
	return best + 0.25 * near * near * p_size.round;
}

// What the cliffs add to the ground's height at `p_d`, m. `p_strength` the planet's and the plan's freedom there, together.
inline double offset(const PlanetMacroMapData &p_map, const double p_height_scale, const double p_radius, const Vector3 &p_d,
		const double p_strength) {
	if (p_strength <= 0.0) {
		return 0.0;
	}
	// The ground, its height and its slope, over 80 m, from the map alone.
	const Vector3 e1 = p_d.cross(Math::abs(p_d.y) < 0.9 ? Vector3(0, 1, 0) : Vector3(1, 0, 0)).normalized();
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
	const double s = Math::sqrt(rise1 * rise1 + rise2 * rise2) / (2.0 * ARM * ARM + 4.0 * ARM_BETWEEN * ARM_BETWEEN);
	if (s <= SLOPE_FROM) {
		return 0.0;
	}
	const double x = CLAMP((s - SLOPE_FROM) / (SLOPE_WHOLE - SLOPE_FROM), 0.0, 1.0);
	const double share = x * x * (3.0 - 2.0 * x) * MIN(p_strength, 1.0);

	const Vector3 q = p_d * p_radius;
	const double out = MIN(s, OUT_SLOPE) * (plates(q, PIER, 51u) + plates(q, PLATE, 101u) + plates(q, CHIP, 301u));
	const double bent = BEND_LONG * PlanetDetMath::sin(q.x * 0.0104 - q.y * 0.0065 + q.z * 0.0091) +
			BEND_SHORT * PlanetDetMath::sin(-q.x * 0.0212 + q.y * 0.0245 + q.z * 0.0198);
	const double level = sum / 9.0 + bent + out;

	// Where that is on tiers all as high as each other: u, with u + uneven(u) the level.
	const double wave = q.x * UNEVEN_X + q.y * UNEVEN_Y + q.z * UNEVEN_Z;
	double u = level;
	for (int k = 0; k < 5; ++k) {
		u -= (u + UNEVEN * PlanetDetMath::sin(u * UNEVEN_RATE + wave) - level) / (1.0 + UNEVEN * UNEVEN_RATE * PlanetDetMath::cos(u * UNEVEN_RATE + wave));
	}
	const double i = Math::floor(u / TIER);
	const double steeper = CLAMP(FACE / s, STEEPER_MIN, STEEPER_MAX);
	const double climb = (1.0 - TREAD) * TIER;
	const double tall = 1.0 + UNEVEN * (PlanetDetMath::sin((i + 1.0) * TIER * UNEVEN_RATE + wave) - PlanetDetMath::sin(i * TIER * UNEVEN_RATE + wave)) / TIER;
	const double run = MIN(climb * tall / ((steeper - TREAD) * (1.0 + UNEVEN * UNEVEN_RATE * PlanetDetMath::cos((i + 0.5) * TIER * UNEVEN_RATE + wave))),
			TIER / (1.0 + 2.0 * ROUND_FOOT));
	// Where along the wall a ledge is wide and where narrow.
	const double room = MAX(0.5 * TIER - run * (0.5 + ROUND_FOOT), 0.0);
	const double at = (i + 0.5) * TIER + room * PlanetDetMath::sin(q.x * 0.0137 + q.y * 0.0161 - q.z * 0.0098 + i * 2.4);
	// Up the face from its foot, 0, to its lip, 1: straight, the two ends rounded.
	const double t = (u - at) / run + 0.5;
	double up = t;
	if (t < ROUND_FOOT) {
		const double from = MAX(t + ROUND_FOOT, 0.0);
		up = from * from / (4.0 * ROUND_FOOT);
	} else if (t > 1.0 - ROUND_LIP) {
		const double to = MAX(1.0 + ROUND_LIP - t, 0.0);
		up = 1.0 - to * to / (4.0 * ROUND_LIP);
	}
	// A ledge goes by the hill alone: a plate's edge across it is no step.
	const double is = i * climb + TREAD * (u - out) + climb * up;
	return (is + UNEVEN * PlanetDetMath::sin(is * UNEVEN_RATE + wave) - bent - h) * share;
}

} // namespace PlanetCliff
