/**************************************************************************/
/*  planet_water.h                                                        */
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

// The sea as the servers and every client's prediction have it (planet-demo docs/SWIMMING.md, docs/OCEAN.md): how high
// the water stands over a place at a tick. The same waves the GPU draws -- planet-demo's ocean/ocean_waves.gd, whose
// table is handed over once (SeaWaves::take) -- summed here with IEEE arithmetic and PlanetDetMath alone, so that a
// swimmer rides the same water, to the bit, on the server and in its own prediction. No libm.
//
// Cheap enough to ask several times a tick: a wave's number of crests along each side of its tile is whole, so its
// phase at a place is a product of small powers of two numbers, and nothing is a sine but those.

#include "core/math/math_funcs.h"
#include "core/math/planet_det_math.h"
#include "core/math/vector2.h"
#include "core/math/vector3.h"
#include "core/typedefs.h"
#include "core/variant/dictionary.h"
#include "core/variant/variant.h"

namespace PlanetNet {

struct SeaWaves {
	static constexpr int MOVING = 3; // the sets that move the water (ocean_waves.gd MOVING); the last only roughens it
	static constexpr int MOST = 64; // waves in a set
	static constexpr int POWERS = 16; // crests along a side of a tile, at most
	static constexpr double ROUND_S = 1024.0; // every wave's period divides it

	struct Wave {
		int nx = 0; // whole waves along each side of the tile
		int ny = 0;
		double ux = 0.0; // the way it goes, one long
		double uy = 0.0;
		double a = 0.0; // m
		double turns = 0.0; // whole turns in ROUND_S
		double phase = 0.0;
		double pace = 0.0; // rad/s
	};
	bool ready = false;
	int per_set = 0;
	double tile[MOVING] = {};
	double calm[MOVING] = {};
	double storm[MOVING] = {};
	double rises[MOVING] = {};
	double feels[MOVING] = {};
	double laps[MOVING] = {};
	double chop = 1.25;
	double deal = 1.3;
	Wave waves[MOVING * MOST];

	// {tile, calm, storm, rises, feels, laps: arrays, a number a set; chop, deal; per_set;
	//  waves: PackedFloat64Array, six numbers a wave: nx, ny, height, turns in ROUND_S, phase, 0}.
	bool take(const Dictionary &p_table) {
		ready = false;
		per_set = int(p_table.get("per_set", 0));
		const PackedFloat64Array w = p_table.get("waves", PackedFloat64Array());
		ERR_FAIL_COND_V(per_set < 1 || per_set > MOST || w.size() < MOVING * per_set * 6, false);
		const char *names[6] = { "tile", "calm", "storm", "rises", "feels", "laps" };
		double *into[6] = { tile, calm, storm, rises, feels, laps };
		for (int k = 0; k < 6; ++k) {
			const Array a = p_table.get(names[k], Array());
			ERR_FAIL_COND_V(a.size() < MOVING, false);
			for (int s = 0; s < MOVING; ++s) {
				into[k][s] = double(a[s]);
			}
		}
		chop = p_table.get("chop", 1.25);
		deal = p_table.get("deal", 1.3);
		for (int i = 0; i < MOVING * per_set; ++i) {
			Wave v;
			v.nx = int(w[i * 6]);
			v.ny = int(w[i * 6 + 1]);
			ERR_FAIL_COND_V(Math::abs(v.nx) >= POWERS || Math::abs(v.ny) >= POWERS || (v.nx == 0 && v.ny == 0), false);
			const double n = std::sqrt(double(v.nx * v.nx + v.ny * v.ny));
			v.ux = double(v.nx) / n;
			v.uy = double(v.ny) / n;
			v.a = w[i * 6 + 2];
			v.turns = w[i * 6 + 3];
			v.phase = w[i * 6 + 4];
			v.pace = v.turns * (2.0 * PlanetDetMath::PI) / ROUND_S;
			waves[i] = v;
		}
		ready = true;
		return true;
	}
};

// One table for the process: every planet has the same waves, as they are drawn (OceanWaves.shared).
inline SeaWaves &sea_waves() {
	static SeaWaves table;
	return table;
}

struct PlanetWater {
	// Whether there is any: the server's to say (its welcome tells its clients), off until the game does.
	bool on = false;

	// The sky's time, which the sea keeps (planet-demo system/sky_shift.gd): ticks and an offset from them, `before`
	// until `from_tick`.
	double sky_offset = 0.0;
	double sky_from = -1.0;
	double sky_before = 0.0;
	uint32_t tick = 0; // the tick being stepped: set before each step

	double seconds_at(double p_tick) const {
		// Whole ticks first, so that nothing is lost however long the universe has run.
		const double whole = Math::floor(p_tick);
		const uint64_t round = uint64_t(SeaWaves::ROUND_S) * 30u;
		const double in_round = double(uint64_t(MAX(whole, 0.0)) % round) + (p_tick - whole);
		double t = in_round / 30.0 + std::fmod(p_tick >= sky_from ? sky_offset : sky_before, SeaWaves::ROUND_S); // fmod is exact
		t = std::fmod(t, SeaWaves::ROUND_S);
		return t < 0.0 ? t + SeaWaves::ROUND_S : t;
	}
	double now() const { return seconds_at(double(tick)); }

	// How high each set is, m, in a sea `rough` (0..1) and `depth` m deep (OceanWaves.heights).
	void heights(double p_rough, double p_depth, double r_high[SeaWaves::MOVING]) const {
		const SeaWaves &w = sea_waves();
		const double rough = CLAMP(p_rough, 0.0, 1.0);
		const double depth = MAX(p_depth, 0.0);
		for (int s = 0; s < SeaWaves::MOVING; ++s) {
			const double raised = w.calm[s] + (w.storm[s] - w.calm[s]) * (rough > 0.0 ? PlanetDetMath::pow(rough, w.rises[s]) : 0.0);
			r_high[s] = raised * (w.laps[s] + (1.0 - w.laps[s]) * (1.0 - PlanetDetMath::exp(-depth / w.feels[s])));
		}
	}

	// How far the waves move the water whose place at rest is `rest`, m from the planet's middle (OceanWaves.moved).
	Vector3 moved(const Vector3 &p_rest, const double p_high[SeaWaves::MOVING], double p_seconds) const {
		return _summed<false>(p_rest, p_high, p_seconds);
	}

	// How fast the water at the top goes at a place, along the ground, m/s: forward under a crest, back in a trough.
	// Asked for where a thing is, not where its water rests, it carries that on a little further each wave than back,
	// as a sea does.
	Vector3 flow(const Vector3 &p_at, const double p_high[SeaWaves::MOVING], double p_seconds) const {
		const Vector3 up = p_at.normalized();
		const Vector3 v = _summed<true>(p_at, p_high, p_seconds);
		return v - up * v.dot(up);
	}

	// How fast the water there goes up, m/s.
	double rise(const Vector3 &p_rest, const double p_high[SeaWaves::MOVING], double p_seconds) const {
		return _summed<true>(p_rest, p_high, p_seconds).dot(p_rest.normalized());
	}

private:
	template <bool FLOW>
	Vector3 _summed(const Vector3 &p_rest, const double p_high[SeaWaves::MOVING], double p_seconds) const {
		_turn_to(p_seconds);
		const Vector3 up = p_rest.normalized();
		double share[3] = { _twelfth(up.x), _twelfth(up.y), _twelfth(up.z) };
		const double sum = share[0] + share[1] + share[2];
		for (double &v : share) {
			v /= sum;
		}
		double lift = 0.0;
		Vector3 across;
		for (int side = 0; side < 3; ++side) {
			if (share[side] < 0.004) {
				continue;
			}
			const double x = side == 0 ? p_rest.y : (side == 1 ? p_rest.z : p_rest.x);
			const double y = side == 0 ? p_rest.z : (side == 1 ? p_rest.x : p_rest.y);
			for (int s = 0; s < SeaWaves::MOVING; ++s) {
				const Vector3 d = _dealt<FLOW>(s, x, y) * (p_high[s] * share[side]);
				lift += d.z;
				across += side == 0 ? Vector3(0.0, d.x, d.y) : (side == 1 ? Vector3(d.y, 0.0, d.x) : Vector3(d.x, d.y, 0.0));
			}
		}
		const double join = 1.0 / std::sqrt(share[0] * share[0] + share[1] * share[1] + share[2] * share[2]);
		return up * (lift * join) + (across - up * across.dot(up)) * (join * sea_waves().chop);
	}

public:
	// How high the water stands over its rest straight over `rest`, m: what is there was carried in from beside it
	// (OceanWaves.height_at).
	double height_at(const Vector3 &p_rest, const double p_high[SeaWaves::MOVING], double p_seconds) const {
		const Vector3 up = p_rest.normalized();
		Vector3 from = p_rest;
		for (int i = 0; i < 3; ++i) {
			const Vector3 m = moved(from, p_high, p_seconds);
			from = p_rest - (m - up * m.dot(up));
		}
		return moved(from, p_high, p_seconds).dot(up);
	}

private:
	// Every wave's phase at the time last asked about: the same for every place.
	// Three times kept: a tick, the one before it, and the moment drawn.
	struct Turned {
		double to = -1.0;
		double cos_at[SeaWaves::MOVING * SeaWaves::MOST] = {};
		double sin_at[SeaWaves::MOVING * SeaWaves::MOST] = {};
	};
	mutable Turned turned[3];
	mutable int turned_last = 0;
	mutable int turned_next = 0;

	static double _twelfth(double p_x) {
		const double s = p_x * p_x;
		const double q = s * s;
		return q * q * q;
	}

	void _turn_to(double p_seconds) const {
		if (p_seconds == turned[turned_last].to) {
			return;
		}
		for (int k = 0; k < 3; ++k) {
			if (p_seconds == turned[k].to) {
				turned_last = k;
				return;
			}
		}
		turned_last = turned_next;
		turned_next = (turned_next + 1) % 3;
		Turned &t = turned[turned_last];
		t.to = p_seconds;
		const SeaWaves &w = sea_waves();
		for (int i = 0; i < SeaWaves::MOVING * w.per_set; ++i) {
			const double turns = w.waves[i].turns * p_seconds / SeaWaves::ROUND_S;
			const double p = w.waves[i].phase - (turns - Math::floor(turns)) * (2.0 * PlanetDetMath::PI);
			t.cos_at[i] = PlanetDetMath::cos(p);
			t.sin_at[i] = PlanetDetMath::sin(p);
		}
	}

	static void _hash(int64_t p_x, int64_t p_y, int p_s, double &r_x, double &r_y) {
		uint32_t h = (uint32_t(p_x) * 73856093u) ^ (uint32_t(p_y) * 19349663u) ^ (uint32_t(p_s + 1) * 83492791u);
		h ^= h >> 16;
		h *= 0x7feb352du;
		h ^= h >> 15;
		h *= 0x846ca68bu;
		h ^= h >> 16;
		r_x = double(h & 0xffffu) / 65536.0;
		r_y = double(h >> 16) / 65536.0;
	}

	// e^(i k angle), k from 0 up.
	static void _powers(double p_turns, double r_c[SeaWaves::POWERS], double r_s[SeaWaves::POWERS]) {
		const double angle = (p_turns - Math::floor(p_turns)) * (2.0 * PlanetDetMath::PI);
		const double c = PlanetDetMath::cos(angle);
		const double s = PlanetDetMath::sin(angle);
		r_c[0] = 1.0;
		r_s[0] = 0.0;
		for (int k = 1; k < SeaWaves::POWERS; ++k) {
			r_c[k] = r_c[k - 1] * c - r_s[k - 1] * s;
			r_s[k] = r_c[k - 1] * s + r_s[k - 1] * c;
		}
	}

	// Set `s` one metre high at a place on its tile (OceanWaves.displacement).
	// Or how fast it moves (FLOW): each wave's own by its pace, a quarter turn on.
	template <bool FLOW>
	Vector3 _laid(int p_s, double p_x, double p_y) const {
		const SeaWaves &w = sea_waves();
		double cx[SeaWaves::POWERS], sx[SeaWaves::POWERS], cy[SeaWaves::POWERS], sy[SeaWaves::POWERS];
		_powers(p_x / w.tile[p_s], cx, sx);
		_powers(p_y / w.tile[p_s], cy, sy);
		const double *cos_at = turned[turned_last].cos_at;
		const double *sin_at = turned[turned_last].sin_at;
		double dx = 0.0;
		double dy = 0.0;
		double dz = 0.0;
		for (int i = p_s * w.per_set; i < (p_s + 1) * w.per_set; ++i) {
			const SeaWaves::Wave &v = w.waves[i];
			const double c0 = cx[Math::abs(v.nx)];
			const double s0 = v.nx < 0 ? -sx[-v.nx] : sx[v.nx];
			const double c1 = cy[Math::abs(v.ny)];
			const double s1 = v.ny < 0 ? -sy[-v.ny] : sy[v.ny];
			const double c2 = c0 * c1 - s0 * s1;
			const double s2 = c0 * s1 + s0 * c1;
			const double c = c2 * cos_at[i] - s2 * sin_at[i];
			const double s = c2 * sin_at[i] + s2 * cos_at[i];
			if constexpr (FLOW) {
				const double a = v.a * v.pace;
				dx += v.ux * c * a;
				dy += v.uy * c * a;
				dz += s * a;
			} else {
				dx -= v.ux * s * v.a;
				dy -= v.uy * s * v.a;
				dz += c * v.a;
			}
		}
		return Vector3(dx, dy, dz);
	}

	// Set `s` at a place on a side of the ball, m, as it is dealt out there (OceanWaves.dealt).
	template <bool FLOW>
	Vector3 _dealt(int p_s, double p_x, double p_y) const {
		const SeaWaves &t = sea_waves();
		const double tile = t.tile[p_s];
		const double qx0 = p_x / (tile * t.deal);
		const double qy0 = p_y / (tile * t.deal);
		const double qx = qx0 - 0.57735027 * qy0;
		const double qy = 1.15470054 * qy0;
		const double ix = Math::floor(qx);
		const double iy = Math::floor(qy);
		const double fx = qx - ix;
		const double fy = qy - iy;
		const double far = 1.0 - fx - fy;
		const bool low = far > 0.0;
		double w[3] = { low ? far : -far, low ? fy : 1.0 - fy, low ? fx : 1.0 - fx };
		const int px[3] = { low ? 0 : 1, low ? 0 : 1, low ? 1 : 0 };
		const int py[3] = { low ? 0 : 1, low ? 1 : 0, low ? 0 : 1 };
		double squares = 0.0;
		for (double &v : w) {
			v = MAX(v - 0.3, 0.0);
			v *= v;
			squares += v * v;
		}
		const double one = std::sqrt(squares);
		Vector3 d;
		for (int k = 0; k < 3; ++k) {
			if (w[k] > 0.0) {
				double hx = 0.0;
				double hy = 0.0;
				_hash(int64_t(ix) + px[k], int64_t(iy) + py[k], p_s, hx, hy);
				d += _laid<FLOW>(p_s, p_x + hx * tile, p_y + hy * tile) * (w[k] / one);
			}
		}
		return d;
	}
};

} // namespace PlanetNet
