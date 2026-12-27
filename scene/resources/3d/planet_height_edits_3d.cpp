/**************************************************************************/
/*  planet_height_edits_3d.cpp                                            */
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

#include "planet_height_edits_3d.h"

#include "core/object/class_db.h"
#include "scene/resources/3d/planet_field_3d.h"

PlanetHeightEdits3D::PlanetHeightEdits3D() {
	std::shared_ptr<PlanetHeightEditsData> empty = std::make_shared<PlanetHeightEditsData>();
	current = empty;
	registry_id = PlanetHeightEditsRegistry::register_edits(current);
}

PlanetHeightEdits3D::~PlanetHeightEdits3D() {
	PlanetHeightEditsRegistry::unregister_edits(registry_id);
}

void PlanetHeightEdits3D::configure(const double p_planet_radius) {
	std::shared_ptr<PlanetHeightEditsData> fresh = std::make_shared<PlanetHeightEditsData>();
	fresh->configure(p_planet_radius);
	fresh->version = current ? current->version + 1 : 1;
	current = fresh;
	applied.clear();
	changed_view_tiles.clear();
	PlanetHeightEditsRegistry::update(registry_id, current);
	emit_changed();
}

int PlanetHeightEdits3D::get_levels() const {
	return current ? current->levels : 0;
}

int PlanetHeightEdits3D::get_tiles_at(const int p_level) const {
	return current ? int(current->tiles_at(p_level)) : 0;
}

int PlanetHeightEdits3D::get_cells_at(const int p_level) const {
	return current ? int(current->cells_at(p_level)) : 0;
}

int PlanetHeightEdits3D::level_for_radius(const double p_radius_m) const {
	return current ? current->level_for_radius(p_radius_m) : 0;
}

double PlanetHeightEdits3D::get_planet_radius() const {
	return current ? current->planet_radius : 0.0;
}

int64_t PlanetHeightEdits3D::get_version() const {
	return current ? int64_t(current->version) : 0;
}

double PlanetHeightEdits3D::get_max_abs() const {
	return current ? current->max_abs : 0.0;
}

bool PlanetHeightEdits3D::is_empty() const {
	return !current || current->is_empty();
}

PackedInt32Array PlanetHeightEdits3D::make_stamp(const Ref<PlanetField3D> &p_field, const int p_mode, const Vector3 &p_centre, const double p_radius_m,
		const double p_strength, const double p_target_radius, const int p_level) const {
	ERR_FAIL_COND_V(p_field.is_null() || !current, PackedInt32Array());
	PlanetBrushStamp stamp;
	stamp.mode = p_mode;
	stamp.centre = p_centre;
	stamp.radius_m = p_radius_m;
	stamp.strength = p_strength;
	stamp.target_radius = p_target_radius;
	stamp.level = p_level;
	return PlanetHeightEdits::make_stamp(p_field->get_data(), *current, stamp);
}

bool PlanetHeightEdits3D::apply(const String &p_id, const PackedInt32Array &p_change) {
	if (!current || applied.has(p_id)) {
		return false;
	}
	LocalVector<uint64_t> keys;
	LocalVector<double> rects;
	PlanetHeightEditsRef next = PlanetHeightEdits::apply(*current, p_change, keys, rects);
	if (!next) {
		return false;
	}
	applied.insert(p_id);
	current = next;
	PlanetHeightEditsRegistry::update(registry_id, current);
	for (const uint64_t k : keys) {
		changed_view_tiles.push_back(k);
	}
	Array out;
	for (uint32_t i = 0; i + 4 < rects.size(); i += 5) {
		Array r;
		r.push_back(int(rects[i]));
		r.push_back(rects[i + 1]);
		r.push_back(rects[i + 2]);
		r.push_back(rects[i + 3]);
		r.push_back(rects[i + 4]);
		out.push_back(r);
	}
	emit_signal(SNAME("edited"), out);
	return true;
}

bool PlanetHeightEdits3D::has_applied(const String &p_id) const {
	return applied.has(p_id);
}

Array PlanetHeightEdits3D::get_state() const {
	Array out;
	if (!current) {
		return out;
	}
	const int side = PlanetHeightTile::SIDE;
	const int64_t tile_cells = PlanetHeightTile::CELLS;
	for (int level = 0; level < current->levels; ++level) {
		if ((current->paint_levels & (1u << uint32_t(level))) == 0u) {
			continue;
		}
		const int64_t tiles = int64_t(current->tiles_at(level));
		PackedInt32Array change;
		change.push_back(1);
		change.push_back(level);
		change.push_back(0);
		int32_t count = 0;
		// By key: the same edits give the same state however their tiles were made (a hash map's order is how its keys
		// went in), so a state can be compared by its hash.
		LocalVector<uint64_t> keys;
		for (const KeyValue<uint64_t, PlanetHeightTileRef> &kv : current->tiles) {
			int l = 0;
			int face = 0;
			uint32_t ti = 0;
			uint32_t tj = 0;
			PlanetHeightEditsData::unkey(kv.key, l, face, ti, tj);
			if (l == level && kv.value && kv.value->has_paint) {
				keys.push_back(kv.key);
			}
		}
		keys.sort();
		for (const uint64_t key : keys) {
			int l = 0;
			int face = 0;
			uint32_t ti = 0;
			uint32_t tj = 0;
			PlanetHeightEditsData::unkey(key, l, face, ti, tj);
			const PlanetHeightTile &t = **current->tiles.getptr(key);
			for (int ly = 0; ly < side; ++ly) {
				for (int lx = 0; lx < side; ++lx) {
					const int32_t q = t.paint[ly * side + lx];
					if (q == 0) {
						continue;
					}
					// Each grid point once: from the tile apply counts it in, not its neighbour's copy of a border.
					const int64_t x = int64_t(ti) * tile_cells + lx;
					const int64_t y = int64_t(tj) * tile_cells + ly;
					if (MIN(x / tile_cells, tiles - 1) != int64_t(ti) || MIN(y / tile_cells, tiles - 1) != int64_t(tj)) {
						continue;
					}
					change.push_back(face);
					change.push_back(int32_t(x));
					change.push_back(int32_t(y));
					change.push_back(q);
					count++;
				}
			}
		}
		if (count > 0) {
			change.set(2, count);
			out.push_back(change);
		}
	}
	return out;
}

double PlanetHeightEdits3D::sample(const Vector3 &p_dir) const {
	return current ? current->sample(p_dir.normalized()) : 0.0;
}

double PlanetHeightEdits3D::sample_cleared(const Vector3 &p_dir) const {
	return current ? current->sample_cleared(p_dir.normalized()) : 0.0;
}

PackedInt64Array PlanetHeightEdits3D::take_changed_view_tiles() {
	PackedInt64Array out;
	HashSet<uint64_t> seen;
	for (const uint64_t k : changed_view_tiles) {
		if (!seen.has(k)) {
			seen.insert(k);
			out.push_back(int64_t(k));
		}
	}
	changed_view_tiles.clear();
	return out;
}

PackedFloat32Array PlanetHeightEdits3D::get_view_tile(const int64_t p_key) const {
	PackedFloat32Array out;
	if (!current) {
		return out;
	}
	const PlanetHeightTileRef *t = current->tiles.getptr(uint64_t(p_key));
	if (t == nullptr || !(*t)->has_view) {
		return out;
	}
	out.resize(PlanetHeightTile::COUNT);
	memcpy(out.ptrw(), (*t)->view, sizeof(float) * PlanetHeightTile::COUNT);
	return out;
}

PackedInt64Array PlanetHeightEdits3D::get_view_tile_keys(const int p_level) const {
	PackedInt64Array out;
	if (!current) {
		return out;
	}
	for (const KeyValue<uint64_t, PlanetHeightTileRef> &kv : current->tiles) {
		if (kv.value->has_view && (p_level < 0 || int(kv.key >> 56) == p_level)) {
			out.push_back(int64_t(kv.key));
		}
	}
	return out;
}

PackedInt32Array PlanetHeightEdits3D::unpack_key(const int64_t p_key) {
	int level = 0;
	int face = 0;
	uint32_t ti = 0;
	uint32_t tj = 0;
	PlanetHeightEditsData::unkey(uint64_t(p_key), level, face, ti, tj);
	PackedInt32Array out;
	out.push_back(level);
	out.push_back(face);
	out.push_back(int32_t(ti));
	out.push_back(int32_t(tj));
	return out;
}

int64_t PlanetHeightEdits3D::pack_key(const int p_level, const int p_face, const int p_ti, const int p_tj) {
	return int64_t(PlanetHeightEditsData::key(p_level, p_face, uint32_t(p_ti), uint32_t(p_tj)));
}

int64_t PlanetHeightEdits3D::stamp_over(const int p_face, const double p_u0, const double p_v0, const double p_u1, const double p_v1) const {
	return current ? int64_t(current->stamp_over(p_face, p_u0, p_v0, p_u1, p_v1)) : 0;
}

Vector3 PlanetHeightEdits3D::face_uv_to_direction(const int p_face, const double p_u, const double p_v) {
	return PlanetMacroMapData::face_uv_to_direction(p_face, p_u, p_v);
}

Vector3 PlanetHeightEdits3D::direction_to_face_uv(const Vector3 &p_dir) {
	int face = 0;
	double u = 0.0;
	double v = 0.0;
	PlanetMacroMapData::direction_to_face_uv(p_dir, face, u, v);
	return Vector3(u, v, face);
}

void PlanetHeightEdits3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("configure", "planet_radius"), &PlanetHeightEdits3D::configure);
	ClassDB::bind_method(D_METHOD("get_levels"), &PlanetHeightEdits3D::get_levels);
	ClassDB::bind_method(D_METHOD("get_tiles_at", "level"), &PlanetHeightEdits3D::get_tiles_at);
	ClassDB::bind_method(D_METHOD("get_cells_at", "level"), &PlanetHeightEdits3D::get_cells_at);
	ClassDB::bind_method(D_METHOD("level_for_radius", "radius_m"), &PlanetHeightEdits3D::level_for_radius);
	ClassDB::bind_method(D_METHOD("get_planet_radius"), &PlanetHeightEdits3D::get_planet_radius);
	ClassDB::bind_method(D_METHOD("get_version"), &PlanetHeightEdits3D::get_version);
	ClassDB::bind_method(D_METHOD("get_max_abs"), &PlanetHeightEdits3D::get_max_abs);
	ClassDB::bind_method(D_METHOD("is_empty"), &PlanetHeightEdits3D::is_empty);
	ClassDB::bind_method(D_METHOD("make_stamp", "field", "mode", "centre", "radius_m", "strength", "target_radius", "level"),
			&PlanetHeightEdits3D::make_stamp, DEFVAL(-1));
	ClassDB::bind_method(D_METHOD("apply", "id", "change"), &PlanetHeightEdits3D::apply);
	ClassDB::bind_method(D_METHOD("has_applied", "id"), &PlanetHeightEdits3D::has_applied);
	ClassDB::bind_method(D_METHOD("get_state"), &PlanetHeightEdits3D::get_state);
	ClassDB::bind_method(D_METHOD("sample", "dir"), &PlanetHeightEdits3D::sample);
	ClassDB::bind_method(D_METHOD("sample_cleared", "dir"), &PlanetHeightEdits3D::sample_cleared);
	ClassDB::bind_method(D_METHOD("take_changed_view_tiles"), &PlanetHeightEdits3D::take_changed_view_tiles);
	ClassDB::bind_method(D_METHOD("get_view_tile", "key"), &PlanetHeightEdits3D::get_view_tile);
	ClassDB::bind_method(D_METHOD("get_view_tile_keys", "level"), &PlanetHeightEdits3D::get_view_tile_keys, DEFVAL(-1));
	ClassDB::bind_method(D_METHOD("stamp_over", "face", "u0", "v0", "u1", "v1"), &PlanetHeightEdits3D::stamp_over);
	ClassDB::bind_static_method("PlanetHeightEdits3D", D_METHOD("unpack_key", "key"), &PlanetHeightEdits3D::unpack_key);
	ClassDB::bind_static_method("PlanetHeightEdits3D", D_METHOD("pack_key", "level", "face", "ti", "tj"), &PlanetHeightEdits3D::pack_key);
	ClassDB::bind_static_method("PlanetHeightEdits3D", D_METHOD("face_uv_to_direction", "face", "u", "v"), &PlanetHeightEdits3D::face_uv_to_direction);
	ClassDB::bind_static_method("PlanetHeightEdits3D", D_METHOD("direction_to_face_uv", "dir"), &PlanetHeightEdits3D::direction_to_face_uv);

	ADD_SIGNAL(MethodInfo("edited", PropertyInfo(Variant::ARRAY, "rects")));

	ClassDB::bind_integer_constant(get_class_static(), StringName(), "TILE_SIDE", PlanetHeightTile::SIDE);
	BIND_ENUM_CONSTANT(BRUSH_RAISE);
	BIND_ENUM_CONSTANT(BRUSH_LOWER);
	BIND_ENUM_CONSTANT(BRUSH_FLATTEN);
	BIND_ENUM_CONSTANT(BRUSH_SMOOTH);
	BIND_ENUM_CONSTANT(BRUSH_SET);
}
