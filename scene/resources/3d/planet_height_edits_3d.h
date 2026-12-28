/**************************************************************************/
/*  planet_height_edits_3d.h                                              */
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

#include "core/io/resource.h"
#include "core/math/planet_height_edits.h"
#include "core/templates/hash_set.h"

class PlanetField3D;

// Terraforming a planet (core/math/planet_height_edits.h): the scripts' handle on its height edits. A PlanetField3D
// carries one (`height_edits`); everything that reads the field -- the walker, the collider, eval_radius -- reads the
// edits with it. A stroke is made once (make_stamp, by whoever decides: a server) and applied everywhere by its id
// (apply), once a process however many times it arrives: a server and its own client share the field.
//
// `edited(rects)` after each change: [face, u0, v0, u1, v1] for each face it touched. The renderer takes the view
// tiles that changed (take_changed_view_tiles) and uploads them.
class PlanetHeightEdits3D : public Resource {
	GDCLASS(PlanetHeightEdits3D, Resource);

	PlanetHeightEditsRef current;
	uint64_t registry_id = 0;
	HashSet<String> applied;
	LocalVector<uint64_t> changed_view_tiles;

protected:
	static void _bind_methods();

public:
	enum BrushMode {
		BRUSH_RAISE = PLANET_BRUSH_RAISE,
		BRUSH_LOWER = PLANET_BRUSH_LOWER,
		BRUSH_FLATTEN = PLANET_BRUSH_FLATTEN,
		BRUSH_SMOOTH = PLANET_BRUSH_SMOOTH,
		BRUSH_SET = PLANET_BRUSH_SET,
	};

	PlanetHeightEditsRef get_snapshot() const { return current; }
	uint64_t get_registry_id() const { return registry_id; }

	// The pyramid for a planet of `radius`; forgets every edit.
	void configure(double p_planet_radius);
	int get_levels() const;
	int get_tiles_at(int p_level) const;
	int get_cells_at(int p_level) const;
	int level_for_radius(double p_radius_m) const;
	double get_planet_radius() const;
	int64_t get_version() const;
	double get_max_abs() const;
	bool is_empty() const;

	// The additions a brush stamp makes, worked out from `field` as it stands: [format, level, count, (face, x, y,
	// delta)...]. Deterministic; send it, and apply it everywhere with the same id.
	PackedInt32Array make_stamp(const Ref<PlanetField3D> &p_field, int p_mode, const Vector3 &p_centre, double p_radius_m, double p_strength,
			double p_target_radius, int p_level = -1) const;
	// Adds a stroke's change, once for `p_id`: whether it was new.
	bool apply(const String &p_id, const PackedInt32Array &p_change);
	bool has_applied(const String &p_id) const;
	// The edits as they stand, as changes in apply's format: one a painted level, each grid point's whole paint. Applied
	// to empty edits (configure, then apply each), they give these edits to the bit -- what is saved and sent instead of
	// every stroke that made them.
	Array get_state() const;
	// h at a direction, metres: what the edits add to the field there.
	double sample(const Vector3 &p_dir) const;
	// How much of the field's cliffs is taken away there, 0 to 1.
	double sample_cleared(const Vector3 &p_dir) const;
	// The view tiles changed since this was last asked, as keys (get_view_tile), and forgets them.
	PackedInt64Array take_changed_view_tiles();
	// A view tile's samples, SIDE x SIDE floats, row by row -- or empty if it has none.
	PackedFloat32Array get_view_tile(int64_t p_key) const;
	// Every tile key with a view, at `level` (-1 every level).
	PackedInt64Array get_view_tile_keys(int p_level = -1) const;
	// A tile key's [level, face, ti, tj].
	static PackedInt32Array unpack_key(int64_t p_key);
	static int64_t pack_key(int p_level, int p_face, int p_ti, int p_tj);
	// The hash a collider patch over that uv rectangle compares (stamp_over).
	int64_t stamp_over(int p_face, double p_u0, double p_v0, double p_u1, double p_v1) const;
	static Vector3 face_uv_to_direction(int p_face, double p_u, double p_v);
	static Vector3 direction_to_face_uv(const Vector3 &p_dir);

	PlanetHeightEdits3D();
	~PlanetHeightEdits3D();
};

VARIANT_ENUM_CAST(PlanetHeightEdits3D::BrushMode);
