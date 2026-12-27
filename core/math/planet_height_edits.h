/**************************************************************************/
/*  planet_height_edits.h                                                 */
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
#include "core/math/vector3.h"
#include "core/templates/hash_map.h"
#include "core/templates/local_vector.h"
#include "core/templates/vector.h"

#include <memory>

// Height edits: terraforming, painted onto the planet as a height added to its field (planet-demo's docs/TERRAIN.md).
// r = f(u) + h(u). Not voxels: the ground stays a height field, read by the collider, the walker and the shader alike.
//
// A PYRAMID of levels, each a grid on each of the six cube faces in the macro map's face/uv convention (edge-inclusive:
// sample 0 on u = 0, sample `cells` on u = 1), level 0 finest (about half a metre), each next half as fine, the top a
// tile a face. A brush writes the level whose spacing suits its size, so a small brush shapes a step and a big one a
// continent, and h is the sum of every level's paint, bilinear in each. The grids nest exactly (a coarse sample is
// every other fine one), so a coarse level's bilinear restricted to a fine cell is bilinear there: the levels add.
//
// CLEARED ground: how much of the field's cliffs (planet_cliffs.h) a brush has taken away, 0 to 1, painted and added up as the
// height is, on six more faces, 6 to 11 -- so it goes everywhere the height goes, stored, sent, hashed and drawn, with nothing
// of its own. A cliff is steeper than any grid of paint can follow: flattened by height alone it left steps of metres between
// the grid's points. Flatten, Set and Smooth clear it as far as they go; Raise and Lower carry it along.
//
// Paint is kept as whole numbers of UNIT metres (of a clearing, CLEAR_UNIT). A stroke arrives as additions to grid points -- worked out once, by
// the server, from the ground as it was (flatten and smooth depend on it) -- and integer additions give the same bits
// in any order: every machine that has received the same strokes has the same ground, whatever order they came in.
//
// The VIEW pyramid is for drawing at a distance: view level K is h filtered down to level K's grid (a tent of the
// level below where that level has a tile, h itself where it has none -- so the finest view anywhere is h exactly). A tile has a
// view where some paint at its level or finer lies in it; anywhere else the next coarser view is exact already.
//
// Snapshots are immutable and shared: the physics threads resolve one and keep it while they build, and an edit makes
// a new one, sharing every tile it did not touch.

struct PlanetFieldData;

struct PlanetHeightTile {
	static constexpr int CELLS = 64;
	static constexpr int SIDE = CELLS + 1;
	static constexpr int COUNT = SIDE * SIDE;

	int32_t paint[COUNT] = {};
	float view[COUNT] = {};
	bool has_paint = false;
	bool has_view = false;
	// Bounds for the field's: the largest |paint|, and the largest step between neighbouring samples.
	int32_t max_abs = 0;
	int32_t max_step = 0;
	// The snapshot version it was last changed in (what a collider patch compares).
	uint64_t version = 0;
};

using PlanetHeightTileRef = std::shared_ptr<const PlanetHeightTile>;

struct PlanetHeightEditsData {
	static constexpr double UNIT = 1.0 / 1024.0; // metres a paint step
	static constexpr double CLEAR_UNIT = 1.0 / 1048576.0; // of the cliffs, a step of a clearing
	static constexpr int CLEAR = 6; // the first of the six faces it is painted on
	static constexpr int FACES = 12;
	static constexpr int MAX_LEVELS = 16;
	// The finest spacing aimed for, and the most tiles a face axis may have at level 0 (the renderer's index grows
	// with it: on a 150 km planet level 0 is then about 4.6 m).
	static constexpr double FINEST_M = 0.5;
	static constexpr uint32_t MAX_TILES0 = 1024;

	double planet_radius = 0.0;
	int levels = 0;
	uint32_t tiles0 = 1; // tiles a face axis at level 0, a power of two
	HashMap<uint64_t, PlanetHeightTileRef> tiles;
	uint32_t paint_levels = 0; // bit L set: level L has paint somewhere
	uint32_t clear_levels = 0; // and of the cliffs' clearing
	double max_abs = 0.0; // |h| is never more
	double max_gradient = 0.0; // |grad h| per metre of surface is never more
	double max_clear_gradient = 0.0; // nor the clearing's
	uint64_t version = 0;

	static uint64_t key(const int p_level, const int p_face, const uint32_t p_ti, const uint32_t p_tj) {
		return (uint64_t(p_level) << 56) | (uint64_t(p_face) << 48) | (uint64_t(p_ti) << 24) | uint64_t(p_tj);
	}
	static void unkey(const uint64_t p_key, int &r_level, int &r_face, uint32_t &r_ti, uint32_t &r_tj) {
		r_level = int(p_key >> 56);
		r_face = int((p_key >> 48) & 0xff);
		r_ti = uint32_t((p_key >> 24) & 0xffffff);
		r_tj = uint32_t(p_key & 0xffffff);
	}
	uint32_t tiles_at(const int p_level) const { return MAX(tiles0 >> uint32_t(p_level), 1u); }
	uint32_t cells_at(const int p_level) const { return tiles_at(p_level) * PlanetHeightTile::CELLS; }

	// The pyramid's shape for a planet: level 0 as near FINEST_M as a power of two of tiles allows (and no more than
	// MAX_TILES0), up to a tile a face.
	void configure(double p_planet_radius);
	bool is_empty() const { return tiles.is_empty(); }

	// h at a direction: the sum of every level's paint, bilinear in each.
	double sample(const Vector3 &p_dir) const;
	// How much of the cliffs is taken away there, 0 to 1.
	double sample_cleared(const Vector3 &p_dir) const;
	// One level's paint, in metres (from face CLEAR on, of the cliffs), at the level's grid coordinates (fractional) on `p_face`.
	double paint_at(int p_level, int p_face, double p_fx, double p_fy) const;
	// h at a grid point of `p_level` (exact: every level's bilinear is exact at it).
	double h_at_grid(int p_level, int p_face, int64_t p_x, int64_t p_y) const;
	// The view at a grid point of `p_level`, if a tile there has one.
	bool view_at_grid(int p_level, int p_face, int64_t p_x, int64_t p_y, float &r_value) const;

	// Which level a brush of `p_radius_m` paints: the finest whose spacing keeps it within about 32 samples across.
	int level_for_radius(double p_radius_m) const;
	// A hash of the versions of every tile in the uv rectangle on `p_face`, every level: a collider patch there
	// rebuilds when it changes, and only then.
	uint64_t stamp_over(int p_face, double p_u0, double p_v0, double p_u1, double p_v1) const;
	// The uv rectangle a grid rectangle of `p_level` covers.
	double uv_of(int p_level, int64_t p_x) const { return double(p_x) / double(cells_at(p_level)); }
};

using PlanetHeightEditsRef = std::shared_ptr<const PlanetHeightEditsData>;

// What a brush does to the ground under it.
enum PlanetBrushMode {
	PLANET_BRUSH_RAISE = 0,
	PLANET_BRUSH_LOWER = 1,
	PLANET_BRUSH_FLATTEN = 2, // towards a radius, by `strength` of the way
	PLANET_BRUSH_SMOOTH = 3, // towards the mean of its neighbours -- on cliffs, of a quarter of the brush round it -- by `strength` of the way
	PLANET_BRUSH_SET = 4, // to a radius, all the way
};

struct PlanetBrushStamp {
	int mode = PLANET_BRUSH_RAISE;
	Vector3 centre; // a unit direction
	double radius_m = 4.0;
	// RAISE/LOWER: metres at the middle. FLATTEN/SMOOTH: the share of the way, 0..1.
	double strength = 0.25;
	double target_radius = 0.0; // FLATTEN/SET: the radius from the planet's centre to bring the ground to
	int level = -1; // the level painted; -1 by the radius
};

// A stroke's change, as sent and kept: [format 1, level, count, then count x (face, x, y, delta in UNIT or CLEAR_UNIT)].
namespace PlanetHeightEdits {
// The additions a stamp makes, worked out from `p_field` (its edits included) as it stands. Deterministic.
Vector<int32_t> make_stamp(const PlanetFieldData &p_field, const PlanetHeightEditsData &p_edits, const PlanetBrushStamp &p_stamp);
// A new snapshot: `p_from` with `p_change` added and its views brought up to date. `r_view_keys` gets every view tile
// that changed (for a renderer to upload); `r_rects` every (face, u0, v0, u1, v1) the change covers.
PlanetHeightEditsRef apply(const PlanetHeightEditsData &p_from, const Vector<int32_t> &p_change, LocalVector<uint64_t> &r_view_keys,
		LocalVector<double> &r_rects);
// Which face a direction's uv lies on (the macro map's), and its uv there -- or false where the direction is not on
// that face's side at all. For a brush that reaches over a face's edge.
bool face_uv_on(int p_face, const Vector3 &p_dir, double &r_u, double &r_v);
} //namespace PlanetHeightEdits

// Edits are shared with the physics threads by id, as the macro map is (planet_biome.h): a Variant cannot carry a
// shared_ptr. The id's entry is the CURRENT snapshot, replaced on every edit.
class PlanetHeightEditsRegistry {
public:
	static uint64_t register_edits(const PlanetHeightEditsRef &p_edits);
	static void update(uint64_t p_id, const PlanetHeightEditsRef &p_edits);
	static void unregister_edits(uint64_t p_id);
	static PlanetHeightEditsRef get(uint64_t p_id);
};
