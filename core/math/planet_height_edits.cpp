/**************************************************************************/
/*  planet_height_edits.cpp                                               */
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

#include "planet_height_edits.h"

#include "core/math/planet_field.h"

#include <mutex>
#include <unordered_map>

static constexpr int TILE_CELLS = PlanetHeightTile::CELLS;
static constexpr int TILE_SIDE = PlanetHeightTile::SIDE;

void PlanetHeightEditsData::configure(const double p_planet_radius) {
	planet_radius = p_planet_radius;
	// A face's u runs over a quarter turn: 2R metres of arc a unit of u at its middle, so level 0's spacing there is
	// 2R / (tiles0 * CELLS).
	const double wanted = MAX(2.0 * p_planet_radius / (double(TILE_CELLS) * FINEST_M), 1.0);
	uint32_t t = 1;
	while (t < MAX_TILES0 && double(t) * 1.4142135623730951 < wanted) {
		t <<= 1;
	}
	tiles0 = t;
	levels = 1;
	while ((tiles0 >> uint32_t(levels - 1)) > 1u && levels < MAX_LEVELS) {
		++levels;
	}
}

static inline int64_t clamp64(const int64_t p_v, const int64_t p_lo, const int64_t p_hi) {
	return p_v < p_lo ? p_lo : (p_v > p_hi ? p_hi : p_v);
}

double PlanetHeightEditsData::paint_at(const int p_level, const int p_face, const double p_fx, const double p_fy) const {
	const int64_t cells = int64_t(cells_at(p_level));
	const double fx = CLAMP(p_fx, 0.0, double(cells));
	const double fy = CLAMP(p_fy, 0.0, double(cells));
	const int64_t x0 = clamp64(int64_t(Math::floor(fx)), 0, cells - 1);
	const int64_t y0 = clamp64(int64_t(Math::floor(fy)), 0, cells - 1);
	const uint32_t ti = uint32_t(x0 / TILE_CELLS);
	const uint32_t tj = uint32_t(y0 / TILE_CELLS);
	const PlanetHeightTileRef *t = tiles.getptr(key(p_level, p_face, ti, tj));
	if (t == nullptr || !(*t)->has_paint) {
		return 0.0;
	}
	const int lx = int(x0 - int64_t(ti) * TILE_CELLS);
	const int ly = int(y0 - int64_t(tj) * TILE_CELLS);
	const int32_t *p = (*t)->paint;
	const double a = double(p[ly * TILE_SIDE + lx]);
	const double b = double(p[ly * TILE_SIDE + lx + 1]);
	const double c = double(p[(ly + 1) * TILE_SIDE + lx]);
	const double d = double(p[(ly + 1) * TILE_SIDE + lx + 1]);
	const double tx = fx - double(x0);
	const double ty = fy - double(y0);
	const double top = a + (b - a) * tx;
	const double bottom = c + (d - c) * tx;
	return (top + (bottom - top) * ty) * (p_face < CLEAR ? UNIT : CLEAR_UNIT);
}

double PlanetHeightEditsData::sample(const Vector3 &p_dir) const {
	if (paint_levels == 0u) {
		return 0.0;
	}
	int face = 0;
	double u = 0.0;
	double v = 0.0;
	PlanetMacroMapData::direction_to_face_uv(p_dir, face, u, v);
	double h = 0.0;
	for (int level = 0; level < levels; ++level) {
		if ((paint_levels & (1u << uint32_t(level))) == 0u) {
			continue;
		}
		const double cells = double(cells_at(level));
		h += paint_at(level, face, u * cells, v * cells);
	}
	return h;
}

double PlanetHeightEditsData::sample_cleared(const Vector3 &p_dir) const {
	if (clear_levels == 0u) {
		return 0.0;
	}
	int face = 0;
	double u = 0.0;
	double v = 0.0;
	PlanetMacroMapData::direction_to_face_uv(p_dir, face, u, v);
	double c = 0.0;
	for (int level = 0; level < levels; ++level) {
		if ((clear_levels & (1u << uint32_t(level))) != 0u) {
			const double cells = double(cells_at(level));
			c += paint_at(level, face + CLEAR, u * cells, v * cells);
		}
	}
	return CLAMP(c, 0.0, 1.0);
}

double PlanetHeightEditsData::h_at_grid(const int p_level, const int p_face, const int64_t p_x, const int64_t p_y) const {
	const double u = double(p_x) / double(cells_at(p_level));
	const double v = double(p_y) / double(cells_at(p_level));
	double h = 0.0;
	for (int level = 0; level < levels; ++level) {
		if ((paint_levels & (1u << uint32_t(level))) == 0u) {
			continue;
		}
		const double cells = double(cells_at(level));
		h += paint_at(level, p_face, u * cells, v * cells);
	}
	return h;
}

bool PlanetHeightEditsData::view_at_grid(const int p_level, const int p_face, const int64_t p_x, const int64_t p_y, float &r_value) const {
	const uint32_t count = tiles_at(p_level);
	// The tile a sample is first in, and -- on a tile's border, shared with its neighbour -- the neighbour too.
	const uint32_t ti = uint32_t(MIN(p_x / TILE_CELLS, int64_t(count) - 1));
	const uint32_t tj = uint32_t(MIN(p_y / TILE_CELLS, int64_t(count) - 1));
	for (int k = 0; k < 4; ++k) {
		int64_t ci = int64_t(ti) - ((k & 1) ? 1 : 0);
		int64_t cj = int64_t(tj) - ((k & 2) ? 1 : 0);
		if (ci < 0 || cj < 0) {
			continue;
		}
		const int64_t lx = p_x - ci * TILE_CELLS;
		const int64_t ly = p_y - cj * TILE_CELLS;
		if (lx < 0 || lx > TILE_CELLS || ly < 0 || ly > TILE_CELLS) {
			continue;
		}
		const PlanetHeightTileRef *t = tiles.getptr(key(p_level, p_face, uint32_t(ci), uint32_t(cj)));
		if (t != nullptr && (*t)->has_view) {
			r_value = (*t)->view[ly * TILE_SIDE + lx];
			return true;
		}
	}
	return false;
}

int PlanetHeightEditsData::level_for_radius(const double p_radius_m) const {
	for (int level = 0; level < levels; ++level) {
		const double spacing = 2.0 * planet_radius / double(cells_at(level));
		if (p_radius_m / spacing <= 32.0) {
			return level;
		}
	}
	return MAX(levels - 1, 0);
}

uint64_t PlanetHeightEditsData::stamp_over(const int p_face, const double p_u0, const double p_v0, const double p_u1, const double p_v1) const {
	uint64_t h = 1469598103934665603ull;
	if (tiles.is_empty()) {
		return h;
	}
	for (int level = 0; level < levels; ++level) {
		const double tiles_f = double(tiles_at(level));
		const int64_t last = int64_t(tiles_at(level)) - 1;
		const int64_t i0 = clamp64(int64_t(Math::floor(MIN(p_u0, p_u1) * tiles_f)) - 1, 0, last);
		const int64_t i1 = clamp64(int64_t(Math::floor(MAX(p_u0, p_u1) * tiles_f)) + 1, 0, last);
		const int64_t j0 = clamp64(int64_t(Math::floor(MIN(p_v0, p_v1) * tiles_f)) - 1, 0, last);
		const int64_t j1 = clamp64(int64_t(Math::floor(MAX(p_v0, p_v1) * tiles_f)) + 1, 0, last);
		for (int64_t j = j0; j <= j1; ++j) {
			for (int64_t i = i0; i <= i1; ++i) {
				for (int face = p_face; face < FACES; face += CLEAR) {
					const uint64_t k = key(level, face, uint32_t(i), uint32_t(j));
					const PlanetHeightTileRef *t = tiles.getptr(k);
					if (t != nullptr && (*t)->has_paint) {
						h = (h ^ k) * 1099511628211ull;
						h = (h ^ (*t)->version) * 1099511628211ull;
					}
				}
			}
		}
	}
	return h;
}

bool PlanetHeightEdits::face_uv_on(const int p_face, const Vector3 &p_dir, double &r_u, double &r_v) {
	double ma = 0.0;
	double sc = 0.0;
	double tc = 0.0;
	switch (p_face) {
		case 0:
			ma = p_dir.x;
			sc = -p_dir.z;
			tc = -p_dir.y;
			break;
		case 1:
			ma = -p_dir.x;
			sc = p_dir.z;
			tc = -p_dir.y;
			break;
		case 2:
			ma = p_dir.y;
			sc = p_dir.x;
			tc = p_dir.z;
			break;
		case 3:
			ma = -p_dir.y;
			sc = p_dir.x;
			tc = -p_dir.z;
			break;
		case 4:
			ma = p_dir.z;
			sc = p_dir.x;
			tc = -p_dir.y;
			break;
		default:
			ma = -p_dir.z;
			sc = -p_dir.x;
			tc = -p_dir.y;
			break;
	}
	if (ma <= 1e-6) {
		return false;
	}
	r_u = 0.5 * (sc / ma + 1.0);
	r_v = 0.5 * (tc / ma + 1.0);
	return true;
}

Vector<int32_t> PlanetHeightEdits::make_stamp(const PlanetFieldData &p_field, const PlanetHeightEditsData &p_edits, const PlanetBrushStamp &p_stamp) {
	Vector<int32_t> out;
	if (p_edits.levels <= 0 || p_edits.planet_radius <= 0.0 || !(p_stamp.radius_m > 0.0)) {
		return out;
	}
	const int level = p_stamp.level >= 0 ? MIN(p_stamp.level, p_edits.levels - 1) : p_edits.level_for_radius(p_stamp.radius_m);
	out.push_back(1);
	out.push_back(level);
	out.push_back(0);
	const double radius = p_edits.planet_radius;
	const int64_t cells = int64_t(p_edits.cells_at(level));
	const double theta = p_stamp.radius_m / radius;
	const double reach = theta * 1.2 + 2.0 / double(cells);
	const Vector3 c = p_stamp.centre.normalized();
	const double share = CLAMP(p_stamp.strength, 0.0, 1.0);
	int32_t count = 0;

	// Flatten, Set and Smooth bring the ground g = s + (1 - m)c + h (s the field without its cliffs, c the cliffs, m how much of
	// them is cleared) a share k of the way to some target: (1 - k)g + k t. That is m + (1 - m)k cleared and h + k(t - s - h) --
	// exactly, with no c in what is painted, so nothing is left of a face between the grid's points.
	PlanetFieldData smooth = p_field;
	smooth.cliff_strength = 0.0;
	bool cliffs = false;
	if (p_field.cliff_strength > 0.0 && p_stamp.mode != PLANET_BRUSH_RAISE && p_stamp.mode != PLANET_BRUSH_LOWER) {
		const Vector3 e1 = c.cross(Math::abs(c.y) < 0.9 ? Vector3(0, 1, 0) : Vector3(1, 0, 0)).normalized();
		const Vector3 e2 = c.cross(e1);
		for (int i = 0; i < 81 && !cliffs; ++i) {
			const double a = (double(i % 9) / 4.0 - 1.0) * theta;
			const double b = (double(i / 9) / 4.0 - 1.0) * theta;
			cliffs = a * a + b * b <= theta * theta && p_field.cliff_offset((c + e1 * a + e2 * b).normalized()) != 0.0;
		}
	}
	// Smooth on cliffs takes the mean of the ground as it is over a quarter of the brush each way: of the grid's next points
	// alone, as elsewhere, blocks tens of metres high hardly moved. The ground is asked for once, at every other grid point --
	// a mean that wide is smooth between them, and at each of them a stroke held the server up 46 ms.
	const bool wide = cliffs && p_stamp.mode == PLANET_BRUSH_SMOOTH;
	const int64_t arm = wide ? MAX(int64_t(Math::round(0.0625 * p_stamp.radius_m * double(cells) / (2.0 * radius))), int64_t(1)) : 0;
	LocalVector<double> round;
	LocalVector<double> mean;

	for (int face = 0; face < 6; ++face) {
		double cu = 0.0;
		double cv = 0.0;
		if (!face_uv_on(face, c, cu, cv) || cu < -reach || cu > 1.0 + reach || cv < -reach || cv > 1.0 + reach) {
			continue;
		}
		const int64_t x0 = clamp64(int64_t(Math::floor((cu - reach) * double(cells))), 0, cells);
		const int64_t x1 = clamp64(int64_t(Math::ceil((cu + reach) * double(cells))), 0, cells);
		const int64_t y0 = clamp64(int64_t(Math::floor((cv - reach) * double(cells))), 0, cells);
		const int64_t y1 = clamp64(int64_t(Math::ceil((cv + reach) * double(cells))), 0, cells);
		// Points of the coarse grid, two cells apart, from (cx0, cy0); `mean` over five by five of them, `arm` apart.
		const int64_t cx0 = x0 / 2;
		const int64_t cy0 = y0 / 2;
		const int64_t across = x1 / 2 + 2 - cx0;
		const int64_t down = y1 / 2 + 2 - cy0;
		if (wide) {
			const int64_t ra = across + 4 * arm;
			const int64_t rd = down + 4 * arm;
			round.resize(uint32_t(ra * rd));
			// No mean under the brush reaches past this: two coarse points and the arm, to a corner.
			const double far = p_stamp.radius_m + double(4 * arm + 2) * 1.5 * 2.0 * radius / double(cells);
			for (int64_t b = 0; b < rd; ++b) {
				for (int64_t a = 0; a < ra; ++a) {
					// Past the face's edge too, its plane carried on: clamped, the two faces' means did not agree on their edge.
					const Vector3 d = PlanetMacroMapData::face_uv_to_direction(face, 2.0 * double(cx0 - 2 * arm + a) / double(cells),
							2.0 * double(cy0 - 2 * arm + b) / double(cells));
					round[uint32_t(b * ra + a)] = (d - c).length() * radius > far ? 0.0 : p_field.eval_radius(d);
				}
			}
			mean.resize(uint32_t(across * down));
			for (int64_t b = 0; b < down; ++b) {
				for (int64_t a = 0; a < across; ++a) {
					double sum = 0.0;
					for (int k = 0; k < 25; ++k) {
						sum += round[uint32_t((b + (k / 5) * arm) * ra + a + (k % 5) * arm)];
					}
					mean[uint32_t(b * across + a)] = sum / 25.0;
				}
			}
		}
		for (int64_t y = y0; y <= y1; ++y) {
			for (int64_t x = x0; x <= x1; ++x) {
				const Vector3 d = PlanetMacroMapData::face_uv_to_direction(face, double(x) / double(cells), double(y) / double(cells));
				const double chord = (d - c).length();
				const double arc = 2.0 * Math::asin(MIN(chord * 0.5, 1.0)) * radius;
				if (arc >= p_stamp.radius_m) {
					continue;
				}
				// A soft round brush: full in the middle, nothing at its rim.
				const double w = 0.5 * (1.0 + Math::cos(Math::PI * arc / p_stamp.radius_m));
				double delta = 0.0;
				double cleared = 0.0;
				switch (p_stamp.mode) {
					case PLANET_BRUSH_RAISE:
						delta = p_stamp.strength * w;
						break;
					case PLANET_BRUSH_LOWER:
						delta = -p_stamp.strength * w;
						break;
					case PLANET_BRUSH_FLATTEN:
						cleared = share * w;
						delta = (p_stamp.target_radius - smooth.eval_radius(d)) * cleared;
						break;
					case PLANET_BRUSH_SET:
						cleared = w;
						delta = (p_stamp.target_radius - smooth.eval_radius(d)) * cleared;
						break;
					case PLANET_BRUSH_SMOOTH: {
						cleared = share * w;
						double sum = 0.0;
						if (wide) {
							const uint32_t m = uint32_t((y / 2 - cy0) * across + x / 2 - cx0);
							const uint32_t n = m + ((y & 1) ? uint32_t(across) : 0u);
							const uint32_t right = (x & 1) ? 1u : 0u;
							sum = 0.25 * (mean[m] + mean[m + right] + mean[n] + mean[n + right]);
							delta = (sum - smooth.eval_radius(d)) * cleared;
							break;
						}
						for (int k = 0; k < 4; ++k) {
							const int64_t nx = clamp64(x + (k == 0 ? 1 : (k == 1 ? -1 : 0)), 0, cells);
							const int64_t ny = clamp64(y + (k == 2 ? 1 : (k == 3 ? -1 : 0)), 0, cells);
							sum += p_field.eval_radius(PlanetMacroMapData::face_uv_to_direction(face, double(nx) / double(cells), double(ny) / double(cells)));
						}
						delta = (sum * 0.25 - p_field.eval_radius(d)) * cleared;
					} break;
					default:
						break;
				}
				if (cliffs && cleared > 0.0) {
					const double left = 1.0 - p_edits.sample_cleared(d);
					const int32_t take = int32_t(Math::ceil(left * cleared / PlanetHeightEditsData::CLEAR_UNIT));
					if (take > 0) {
						out.push_back(face + PlanetHeightEditsData::CLEAR);
						out.push_back(int32_t(x));
						out.push_back(int32_t(y));
						out.push_back(take);
						++count;
					}
				}
				const double q = Math::round(delta / PlanetHeightEditsData::UNIT);
				if (q == 0.0 || !Math::is_finite(q)) {
					continue;
				}
				out.push_back(face);
				out.push_back(int32_t(x));
				out.push_back(int32_t(y));
				out.push_back(int32_t(CLAMP(q, -1073741824.0, 1073741824.0)));
				++count;
			}
		}
	}
	out.write[2] = count;
	return out;
}

namespace {
struct Writable {
	PlanetHeightEditsData *data = nullptr;
	HashMap<uint64_t, std::shared_ptr<PlanetHeightTile>> made;

	PlanetHeightTile *get(const uint64_t p_key) {
		std::shared_ptr<PlanetHeightTile> *have = made.getptr(p_key);
		if (have != nullptr) {
			return have->get();
		}
		const PlanetHeightTileRef *old = data->tiles.getptr(p_key);
		std::shared_ptr<PlanetHeightTile> t = old != nullptr ? std::make_shared<PlanetHeightTile>(**old) : std::make_shared<PlanetHeightTile>();
		made.insert(p_key, t);
		data->tiles[p_key] = t;
		return t.get();
	}
};
} //namespace

PlanetHeightEditsRef PlanetHeightEdits::apply(const PlanetHeightEditsData &p_from, const Vector<int32_t> &p_change, LocalVector<uint64_t> &r_view_keys,
		LocalVector<double> &r_rects) {
	if (p_change.size() < 3 || p_change[0] != 1) {
		return PlanetHeightEditsRef();
	}
	const int level = p_change[1];
	const int count = p_change[2];
	if (level < 0 || level >= p_from.levels || count < 0 || p_change.size() < 3 + count * 4) {
		return PlanetHeightEditsRef();
	}
	std::shared_ptr<PlanetHeightEditsData> data = std::make_shared<PlanetHeightEditsData>();
	data->planet_radius = p_from.planet_radius;
	data->levels = p_from.levels;
	data->tiles0 = p_from.tiles0;
	data->tiles = p_from.tiles;
	data->version = p_from.version + 1;
	data->clear_levels = p_from.clear_levels;
	Writable w;
	w.data = data.get();

	const int64_t cells = int64_t(data->cells_at(level));
	const int64_t tiles = int64_t(data->tiles_at(level));
	int64_t rect[PlanetHeightEditsData::FACES][4];
	for (int f = 0; f < PlanetHeightEditsData::FACES; ++f) {
		rect[f][0] = cells + 1;
		rect[f][1] = cells + 1;
		rect[f][2] = -1;
		rect[f][3] = -1;
	}
	const int32_t *c = p_change.ptr() + 3;
	for (int i = 0; i < count; ++i) {
		const int face = c[i * 4];
		const int64_t x = c[i * 4 + 1];
		const int64_t y = c[i * 4 + 2];
		const int32_t q = c[i * 4 + 3];
		if (face < 0 || face >= PlanetHeightEditsData::FACES || x < 0 || x > cells || y < 0 || y > cells) {
			continue;
		}
		// Every tile the sample is in: one, or on a border two (or at a corner four), each keeping its own copy.
		const int64_t ti = MIN(x / TILE_CELLS, tiles - 1);
		const int64_t tj = MIN(y / TILE_CELLS, tiles - 1);
		for (int k = 0; k < 4; ++k) {
			const int64_t ci = ti - ((k & 1) ? 1 : 0);
			const int64_t cj = tj - ((k & 2) ? 1 : 0);
			if (ci < 0 || cj < 0) {
				continue;
			}
			const int64_t lx = x - ci * TILE_CELLS;
			const int64_t ly = y - cj * TILE_CELLS;
			if (lx < 0 || lx > TILE_CELLS || ly < 0 || ly > TILE_CELLS) {
				continue;
			}
			PlanetHeightTile *t = w.get(PlanetHeightEditsData::key(level, face, uint32_t(ci), uint32_t(cj)));
			const int64_t sum = int64_t(t->paint[ly * TILE_SIDE + lx]) + int64_t(q);
			t->paint[ly * TILE_SIDE + lx] = int32_t(clamp64(sum, -2147483647ll, 2147483647ll));
			t->has_paint = true;
			t->version = data->version;
		}
		if (face >= PlanetHeightEditsData::CLEAR) {
			data->clear_levels |= 1u << uint32_t(level);
		}
		rect[face][0] = MIN(rect[face][0], x);
		rect[face][1] = MIN(rect[face][1], y);
		rect[face][2] = MAX(rect[face][2], x);
		rect[face][3] = MAX(rect[face][3], y);
	}
	// The bounds the changed tiles keep for the field's.
	for (KeyValue<uint64_t, std::shared_ptr<PlanetHeightTile>> &kv : w.made) {
		PlanetHeightTile *t = kv.value.get();
		int32_t most = 0;
		int32_t step = 0;
		for (int j = 0; j < TILE_SIDE; ++j) {
			for (int i = 0; i < TILE_SIDE; ++i) {
				const int32_t v = t->paint[j * TILE_SIDE + i];
				most = MAX(most, v < 0 ? -v : v);
				if (i + 1 < TILE_SIDE) {
					const int64_t s = int64_t(t->paint[j * TILE_SIDE + i + 1]) - v;
					step = int32_t(MAX(int64_t(step), s < 0 ? -s : s));
				}
				if (j + 1 < TILE_SIDE) {
					const int64_t s = int64_t(t->paint[(j + 1) * TILE_SIDE + i]) - v;
					step = int32_t(MAX(int64_t(step), s < 0 ? -s : s));
				}
			}
		}
		t->max_abs = most;
		t->max_step = step;
	}
	data->paint_levels = p_from.paint_levels | (count > 0 ? (1u << uint32_t(level)) : 0u);

	// The views over what changed, finest first: each level's from the one below it (a tent), or from h where the level
	// below has no view there. A level as fine as the paint or coarser gets a view tile; a finer one only updates the
	// views it has (made by finer paint before).
	for (int face = 0; face < PlanetHeightEditsData::FACES; ++face) {
		if (rect[face][2] < 0) {
			continue;
		}
		const double u0 = double(rect[face][0]) / double(cells);
		const double v0 = double(rect[face][1]) / double(cells);
		const double u1 = double(rect[face][2]) / double(cells);
		const double v1 = double(rect[face][3]) / double(cells);
		r_rects.push_back(face % PlanetHeightEditsData::CLEAR);
		r_rects.push_back(u0);
		r_rects.push_back(v0);
		r_rects.push_back(u1);
		r_rects.push_back(v1);
		for (int k = 0; k < data->levels; ++k) {
			const int64_t kc = int64_t(data->cells_at(k));
			const int64_t kt = int64_t(data->tiles_at(k));
			// Two samples of margin: a tent reaches one sample past the rectangle, and the bilinear above one more.
			const int64_t gx0 = clamp64(int64_t(Math::floor(u0 * double(kc))) - 2, 0, kc);
			const int64_t gx1 = clamp64(int64_t(Math::ceil(u1 * double(kc))) + 2, 0, kc);
			const int64_t gy0 = clamp64(int64_t(Math::floor(v0 * double(kc))) - 2, 0, kc);
			const int64_t gy1 = clamp64(int64_t(Math::ceil(v1 * double(kc))) + 2, 0, kc);
			const int64_t ti0 = clamp64((gx0 - 1) / TILE_CELLS, 0, kt - 1);
			const int64_t ti1 = clamp64(gx1 / TILE_CELLS, 0, kt - 1);
			const int64_t tj0 = clamp64((gy0 - 1) / TILE_CELLS, 0, kt - 1);
			const int64_t tj1 = clamp64(gy1 / TILE_CELLS, 0, kt - 1);
			for (int64_t tj = tj0; tj <= tj1; ++tj) {
				for (int64_t ti = ti0; ti <= ti1; ++ti) {
					const uint64_t tk = PlanetHeightEditsData::key(k, face, uint32_t(ti), uint32_t(tj));
					const PlanetHeightTileRef *have = data->tiles.getptr(tk);
					if (k < level && (have == nullptr || !(*have)->has_view)) {
						continue;
					}
					PlanetHeightTile *t = w.get(tk);
					const bool fresh = !t->has_view;
					t->has_view = true;
					t->version = data->version;
					// A fresh tile gets every sample; one that had a view only those the change can reach.
					const int64_t sx0 = fresh ? ti * TILE_CELLS : MAX(gx0, ti * TILE_CELLS);
					const int64_t sx1 = fresh ? ti * TILE_CELLS + TILE_CELLS : MIN(gx1, ti * TILE_CELLS + TILE_CELLS);
					const int64_t sy0 = fresh ? tj * TILE_CELLS : MAX(gy0, tj * TILE_CELLS);
					const int64_t sy1 = fresh ? tj * TILE_CELLS + TILE_CELLS : MIN(gy1, tj * TILE_CELLS + TILE_CELLS);
					for (int64_t sy = sy0; sy <= sy1; ++sy) {
						for (int64_t sx = sx0; sx <= sx1; ++sx) {
							float value = 0.f;
							if (k == 0) {
								value = float(data->h_at_grid(0, face, sx, sy));
							} else {
								const int64_t below = int64_t(data->cells_at(k - 1));
								float acc = 0.f;
								bool finer = false;
								for (int dy = -1; dy <= 1; ++dy) {
									for (int dx = -1; dx <= 1; ++dx) {
										const int64_t cx = clamp64(2 * sx + dx, 0, below);
										const int64_t cy = clamp64(2 * sy + dy, 0, below);
										float child = 0.f;
										if (data->view_at_grid(k - 1, face, cx, cy, child)) {
											finer = true;
										} else {
											child = float(data->h_at_grid(k - 1, face, cx, cy));
										}
										acc += child * float((dx == 0 ? 2 : 1) * (dy == 0 ? 2 : 1));
									}
								}
								// Where nothing finer is drawn this level is what is seen from close by: h, not a blur of it -- on the
								// slope of a brush taken to a cliff the blur was metres off the ground stood on.
								value = finer ? acc / 16.f : float(data->h_at_grid(k, face, sx, sy));
							}
							t->view[(sy - tj * TILE_CELLS) * TILE_SIDE + (sx - ti * TILE_CELLS)] = value;
						}
					}
					r_view_keys.push_back(tk);
				}
			}
		}
	}

	// The whole's bounds: a level's paint is never more than its largest tile's, and its slope never steeper than its
	// largest step over its narrowest spacing (a face's corner: under half its middle's), bilinear (x sqrt 2).
	double most = 0.0;
	double slope = 0.0;
	double clear_slope = 0.0;
	for (int k = 0; k < data->levels; ++k) {
		if ((data->paint_levels & (1u << uint32_t(k))) == 0u) {
			continue;
		}
		int32_t level_most = 0;
		int32_t level_step = 0;
		int32_t clear_step = 0;
		for (const KeyValue<uint64_t, PlanetHeightTileRef> &kv : data->tiles) {
			if (int(kv.key >> 56) == k && kv.value->has_paint) {
				if (int((kv.key >> 48) & 0xff) >= PlanetHeightEditsData::CLEAR) {
					clear_step = MAX(clear_step, kv.value->max_step);
					continue;
				}
				level_most = MAX(level_most, kv.value->max_abs);
				level_step = MAX(level_step, kv.value->max_step);
			}
		}
		const double narrowest = 0.45 * 2.0 * data->planet_radius / double(data->cells_at(k));
		most += double(level_most) * PlanetHeightEditsData::UNIT;
		slope += double(level_step) * PlanetHeightEditsData::UNIT / narrowest * 1.4142135623730951;
		clear_slope += double(clear_step) * PlanetHeightEditsData::CLEAR_UNIT / narrowest * 1.4142135623730951;
	}
	data->max_abs = most;
	data->max_gradient = slope;
	data->max_clear_gradient = clear_slope;
	return data;
}

namespace {
std::mutex &edits_mutex() {
	static std::mutex m;
	return m;
}
std::unordered_map<uint64_t, PlanetHeightEditsRef> &edits_map() {
	static std::unordered_map<uint64_t, PlanetHeightEditsRef> m;
	return m;
}
uint64_t &edits_next_id() {
	static uint64_t id = 1;
	return id;
}
} //namespace

uint64_t PlanetHeightEditsRegistry::register_edits(const PlanetHeightEditsRef &p_edits) {
	std::lock_guard<std::mutex> guard(edits_mutex());
	const uint64_t id = edits_next_id()++;
	edits_map()[id] = p_edits;
	return id;
}

void PlanetHeightEditsRegistry::update(const uint64_t p_id, const PlanetHeightEditsRef &p_edits) {
	if (p_id == 0) {
		return;
	}
	std::lock_guard<std::mutex> guard(edits_mutex());
	edits_map()[p_id] = p_edits;
}

void PlanetHeightEditsRegistry::unregister_edits(const uint64_t p_id) {
	if (p_id == 0) {
		return;
	}
	std::lock_guard<std::mutex> guard(edits_mutex());
	edits_map().erase(p_id);
}

PlanetHeightEditsRef PlanetHeightEditsRegistry::get(const uint64_t p_id) {
	if (p_id == 0) {
		return PlanetHeightEditsRef();
	}
	std::lock_guard<std::mutex> guard(edits_mutex());
	const auto it = edits_map().find(p_id);
	return it == edits_map().end() ? PlanetHeightEditsRef() : it->second;
}
