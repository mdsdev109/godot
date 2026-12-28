/**************************************************************************/
/*  planet_field_3d.cpp                                                   */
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

#include "core/object/callable_mp.h"
#include "planet_field_3d.h"

#include "core/math/planet_hash_noise_shader.h"
#include "core/object/class_db.h"
#include "scene/resources/mesh.h"

void PlanetField3D::set_base_radius(real_t p_radius) {
	ERR_FAIL_COND_MSG(p_radius <= 0, "PlanetField3D base radius must be greater than zero.");
	data.base_radius = p_radius;
	emit_changed();
}

real_t PlanetField3D::get_base_radius() const {
	return data.base_radius;
}

void PlanetField3D::set_amplitude(real_t p_amplitude) {
	ERR_FAIL_COND_MSG(p_amplitude < 0, "PlanetField3D amplitude cannot be negative.");
	ERR_FAIL_COND_MSG(p_amplitude >= data.base_radius, "PlanetField3D amplitude must be less than the base radius, otherwise the surface can reach or pass through the planet centre.");
	data.amplitude = p_amplitude;
	emit_changed();
}

real_t PlanetField3D::get_amplitude() const {
	return data.amplitude;
}

void PlanetField3D::set_seed(int p_seed) {
	data.fbm.seed = uint32_t(p_seed);
	emit_changed();
}

int PlanetField3D::get_seed() const {
	return int(data.fbm.seed);
}

void PlanetField3D::set_period(real_t p_period) {
	ERR_FAIL_COND_MSG(p_period <= 0, "PlanetField3D period must be greater than zero.");
	data.fbm.period = float(p_period);
	emit_changed();
}

real_t PlanetField3D::get_period() const {
	return data.fbm.period;
}

void PlanetField3D::set_octaves(int p_octaves) {
	ERR_FAIL_COND_MSG(p_octaves < 1 || p_octaves > 32, "PlanetField3D octaves must be between 1 and 32.");
	data.fbm.octaves = p_octaves;
	emit_changed();
}

int PlanetField3D::get_octaves() const {
	return data.fbm.octaves;
}

void PlanetField3D::set_lacunarity(real_t p_lacunarity) {
	ERR_FAIL_COND_MSG(p_lacunarity < 1.0, "PlanetField3D lacunarity must be at least 1.");
	data.fbm.lacunarity = float(p_lacunarity);
	emit_changed();
}

real_t PlanetField3D::get_lacunarity() const {
	return data.fbm.lacunarity;
}

void PlanetField3D::set_gain(real_t p_gain) {
	ERR_FAIL_COND_MSG(p_gain < 0.0 || p_gain > 1.0, "PlanetField3D gain must be between 0 and 1.");
	data.fbm.gain = float(p_gain);
	emit_changed();
}

real_t PlanetField3D::get_gain() const {
	return data.fbm.gain;
}

void PlanetField3D::set_cliff_shape(const PackedFloat32Array &p_shape) {
	constexpr int COUNT = sizeof(PlanetCliff::Shape) / sizeof(double);
	const int sets = p_shape.size() / COUNT;
	ERR_FAIL_COND_MSG(p_shape.is_empty() || p_shape.size() % COUNT != 0 || sets > PlanetCliff::MAX_SETS,
			"PlanetField3D::set_cliff_shape takes 24 numbers for each biome's set, 16 sets at most.");
	PlanetCliff::Shape shapes[PlanetCliff::MAX_SETS];
	bool varied = false;
	for (int n = 0; n < PlanetCliff::MAX_SETS; ++n) {
		const int from = n < sets ? n : 0; // One not given is as the first.
		PlanetCliff::Shape &shape = shapes[n];
		double *to = &shape.large;
		for (int i = 0; i < COUNT; ++i) {
			to[i] = p_shape[from * COUNT + i];
			ERR_FAIL_COND_MSG(!Math::is_finite(to[i]), "PlanetField3D::set_cliff_shape: a number is out of range.");
			varied |= p_shape[from * COUNT + i] != p_shape[i];
		}
		ERR_FAIL_COND_MSG(shape.large < 4.0 || shape.middle < 4.0 || shape.small_ones < 2.0 || shape.cut_wide < 1.0 || shape.edge < 0.01 || shape.face < 0.5,
				"PlanetField3D::set_cliff_shape: a number is out of range.");
	}
	for (int n = 0; n < PlanetCliff::MAX_SETS; ++n) {
		PlanetCliff::shapes[n] = shapes[n];
	}
	PlanetCliff::varied = varied;
	++PlanetCliff::stamp;
}

PackedFloat32Array PlanetField3D::get_cliff_shape() {
	PackedFloat32Array out;
	for (int n = 0; n < PlanetCliff::MAX_SETS; ++n) {
		const double *from = &PlanetCliff::shapes[n].large;
		for (size_t i = 0; i < sizeof(PlanetCliff::Shape) / sizeof(double); ++i) {
			out.push_back(from[i]);
		}
	}
	return out;
}

Vector2 PlanetField3D::floe_at(const Vector3 &p_unit_dir) const {
	double under = 0.0;
	double top = 0.0;
	return data.floe_at(p_unit_dir, under, top) ? Vector2(under, top) : Vector2();
}

namespace {

struct IceMesh {
	Vector<Vector3> vertices;
	Vector<Vector3> normals;
	Vector<Color> colors;
	Vector<Vector2> uvs;
	Vector<int> indices;
};

} // namespace

// The floating ice whose middles are in a tile of space, `p_tile_size` m a side, as a mesh about that tile's middle: a surface's
// arrays, or none. Its shapes are those it is stood on by (PlanetIce::Slab). `p_kinds` a bit for each of PlanetIce::Kind.
// COLOR: its own number, its kind (of 4), how far out it is, whether it is its top. UV: m over the sea, and m from its edge.
Array PlanetField3D::ice_mesh(const Vector3i &p_tile, double p_tile_size, int p_kinds) const {
	Array none;
	ERR_FAIL_COND_V(p_tile_size < 1.0, none);
	if (!data.use_ice()) {
		return none;
	}
	const Vector3 low = Vector3(p_tile) * p_tile_size;
	const Vector3 centre = low + Vector3(0.5, 0.5, 0.5) * p_tile_size;
	const double radius = data.base_radius;
	const double sea = data.sea_level_radius;
	IceMesh m;
	for (int kind = 0; kind < PlanetIce::KINDS; ++kind) {
		if (!(p_kinds & (1 << kind))) {
			continue;
		}
		const double size = PlanetIce::SLABS[kind].p.size;
		// A cell's middle is brought to the sea's sphere: from up to 0.6 of a cell over or under it.
		int64_t from[3];
		int64_t to[3];
		for (int i = 0; i < 3; ++i) {
			from[i] = int64_t(Math::floor(double(low[i]) / size)) - 1;
			to[i] = int64_t(Math::floor((double(low[i]) + p_tile_size) / size)) + 1;
		}
		for (int64_t x = from[0]; x <= to[0]; ++x) {
			for (int64_t y = from[1]; y <= to[1]; ++y) {
				for (int64_t z = from[2]; z <= to[2]; ++z) {
					PlanetIce::SlabSeed seed;
					if (!PlanetIce::slab_seed(kind, radius, x, y, z, seed)) {
						continue;
					}
					const Vector3 there = seed.at * radius;
					if (Vector3i((there / p_tile_size).floor()) != p_tile) {
						continue;
					}
					double depth = 0.0;
					const double much = data.ice_much(seed.at, depth);
					PlanetIce::Slab s;
					if (!PlanetIce::slab_finish(kind, radius, seed, much, depth, s)) {
						continue;
					}
					double way[PlanetIce::MOST_CORNERS][3];
					for (int i = 0; i < s.corners; ++i) {
						way[i][2] = s.corner(i, way[i][0], way[i][1]);
					}
					// Rings from its middle out over its top, and then in under it. How each faces: out, and up.
					struct Ring {
						double out;
						double height;
						double sideways;
						double up;
						float top;
					};
					const Ring rings[] = {
						{ 0.0, s.top, 0.0, 1.0, 1.0f },
						{ s.brow * 0.55, s.top, 0.0, 1.0, 1.0f },
						{ s.brow, s.top, 0.05, 1.0, 1.0f },
						{ s.lip, PlanetIce::LIP * s.top, 1.0, 0.55, 0.5f },
						{ 1.0, s.brink, 1.0, 0.0, 0.0f },
						{ s.foot, -s.deep, 0.35, -1.0, 0.0f },
						{ 0.0, -s.deep, 0.0, -1.0, 0.0f },
					};
					int before = -1;
					for (int ring = 0; ring < 7; ++ring) {
						if (ring == 1 && size < 40.0) {
							continue; // The sea curves away under a large one.
						}
						const Ring &at = rings[ring];
						const int count = at.out == 0.0 ? 1 : s.corners;
						const int first = m.vertices.size();
						for (int i = 0; i < count; ++i) {
							const double *w = way[i];
							const double p1 = w[0] * w[2] * at.out;
							const double p2 = w[1] * w[2] * at.out;
							const Vector3 q = s.t1 * p1 + s.t2 * p2 + s.at * Math::sqrt(MAX(radius * radius - p1 * p1 - p2 * p2, 0.0));
							const Vector3 up = q / radius;
							const double height = at.height + s.lean[0] * p1 + s.lean[1] * p2;
							const double *b = way[(i + s.corners - 1) % s.corners];
							const double *a = way[(i + 1) % s.corners];
							const Vector3 sideways = (s.t1 * (a[1] * a[2] - b[1] * b[2]) - s.t2 * (a[0] * a[2] - b[0] * b[2])).normalized();
							m.vertices.push_back(up * (sea + height) - centre);
							m.normals.push_back((sideways * at.sideways + (up - s.t1 * s.lean[0] - s.t2 * s.lean[1]) * at.up).normalized());
							m.colors.push_back(Color(float(s.own), float(kind) / 4.0f, float(at.out), at.top));
							m.uvs.push_back(Vector2(height, w[2] * (1.0 - at.out)));
						}
						if (before >= 0) {
							for (int i = 0; i < s.corners; ++i) {
								const int j = (i + 1) % s.corners;
								if (first - before == 1) {
									for (const int v : { before, first + j, first + i }) {
										m.indices.push_back(v);
									}
								} else if (count == 1) {
									for (const int v : { before + i, before + j, first }) {
										m.indices.push_back(v);
									}
								} else {
									for (const int v : { before + i, before + j, first + j, before + i, first + j, first + i }) {
										m.indices.push_back(v);
									}
								}
							}
						}
						before = first;
					}
				}
			}
		}
	}
	if (m.indices.is_empty()) {
		return none;
	}
	Array out;
	out.resize(Mesh::ARRAY_MAX);
	out[Mesh::ARRAY_VERTEX] = m.vertices;
	out[Mesh::ARRAY_NORMAL] = m.normals;
	out[Mesh::ARRAY_COLOR] = m.colors;
	out[Mesh::ARRAY_TEX_UV] = m.uvs;
	out[Mesh::ARRAY_INDEX] = m.indices;
	return out;
}

PackedFloat32Array PlanetField3D::get_cliff_shares(const PackedVector3Array &p_dirs, double p_reach) const {
	PackedFloat32Array out;
	out.resize(p_dirs.size());
	float *w = out.ptrw();
	for (int64_t n = 0; n < p_dirs.size(); ++n) {
		w[n] = 0.0f;
		if (data.cliff_strength <= 0.0 || !data.use_biomes()) {
			continue;
		}
		const Vector3 d = p_dirs[n].normalized();
		const Vector3 e1 = d.cross(Math::abs(d.y) < 0.9 ? Vector3(0, 1, 0) : Vector3(1, 0, 0)).normalized();
		const Vector3 e2 = d.cross(e1);
		for (int k = 0; k < 9; ++k) {
			const Vector3 at = (d + (e1 * double(k % 3 - 1) + e2 * double(k / 3 - 1)) * (p_reach / data.base_radius)).normalized();
			w[n] = MAX(w[n], float(PlanetCliff::share_at(*data.macro_map, data.biomes, data.macro_height_scale, data.base_radius, at, data.cliff_strength)));
		}
	}
	return out;
}

String PlanetField3D::get_noise_glsl() {
	return String::utf8(g_planet_hash_noise_shader);
}

void PlanetField3D::set_shape_standard(real_t p_value) {
	ERR_FAIL_COND_MSG(p_value < 0, "PlanetField3D shape_standard cannot be negative.");
	data.shape.standard = p_value;
	emit_changed();
}
real_t PlanetField3D::get_shape_standard() const {
	return data.shape.standard;
}

void PlanetField3D::set_shape_billow(real_t p_value) {
	ERR_FAIL_COND_MSG(p_value < 0, "PlanetField3D shape_billow cannot be negative.");
	data.shape.billow = p_value;
	emit_changed();
}
real_t PlanetField3D::get_shape_billow() const {
	return data.shape.billow;
}

void PlanetField3D::set_shape_ridged(real_t p_value) {
	ERR_FAIL_COND_MSG(p_value < 0, "PlanetField3D shape_ridged cannot be negative.");
	data.shape.ridged = p_value;
	emit_changed();
}
real_t PlanetField3D::get_shape_ridged() const {
	return data.shape.ridged;
}

void PlanetField3D::set_warp_amplitude(real_t p_value) {
	ERR_FAIL_COND_MSG(p_value < 0, "PlanetField3D warp_amplitude cannot be negative.");
	data.warp.amplitude = p_value;
	emit_changed();
}
real_t PlanetField3D::get_warp_amplitude() const {
	return data.warp.amplitude;
}

void PlanetField3D::set_warp_period(real_t p_value) {
	ERR_FAIL_COND_MSG(p_value <= 0, "PlanetField3D warp_period must be greater than zero.");
	data.warp.period = p_value;
	emit_changed();
}
real_t PlanetField3D::get_warp_period() const {
	return data.warp.period;
}

void PlanetField3D::set_warp_seed(int p_value) {
	data.warp.seed = uint32_t(p_value);
	emit_changed();
}
int PlanetField3D::get_warp_seed() const {
	return int(data.warp.seed);
}

void PlanetField3D::set_slope_erosion(real_t p_value) {
	ERR_FAIL_COND_MSG(p_value < 0, "PlanetField3D slope_erosion cannot be negative.");
	data.slope_erosion = p_value;
	emit_changed();
}
real_t PlanetField3D::get_slope_erosion() const {
	return data.slope_erosion;
}

void PlanetField3D::set_floor_radius(real_t p_value) {
	ERR_FAIL_COND_MSG(p_value < 0, "PlanetField3D floor_radius cannot be negative.");
	data.floor_radius = p_value;
	emit_changed();
}
real_t PlanetField3D::get_floor_radius() const {
	return data.floor_radius;
}

void PlanetField3D::set_sea_level_radius(real_t p_value) {
	data.sea_level_radius = p_value;
	emit_changed();
}
real_t PlanetField3D::get_sea_level_radius() const {
	return data.sea_level_radius;
}


void PlanetField3D::_rebuild_macro_map() {
	data.macro_map = macro_map.is_valid() ? macro_map->get_data() : PlanetMacroMapRef();
	emit_changed();
}

void PlanetField3D::_rebuild_biomes() {
	data.biomes.count = 0;
	const int n = MIN(biome_profiles.size(), PlanetBiomeTable::MAX_BIOMES);
	for (int i = 0; i < n; ++i) {
		Ref<PlanetBiomeProfile3D> profile = biome_profiles[i];
		if (profile.is_null()) {
			continue;
		}
		data.biomes.entries[data.biomes.count] = profile->get_data();
		++data.biomes.count;
	}
	emit_changed();
}

void PlanetField3D::set_macro_map(const Ref<PlanetMacroMap3D> &p_map) {
	if (macro_map == p_map) {
		return;
	}
	if (macro_map.is_valid() && macro_map->is_connected("changed", callable_mp(this, &PlanetField3D::_rebuild_macro_map))) {
		macro_map->disconnect("changed", callable_mp(this, &PlanetField3D::_rebuild_macro_map));
	}
	macro_map = p_map;
	if (macro_map.is_valid()) {
		macro_map->connect("changed", callable_mp(this, &PlanetField3D::_rebuild_macro_map));
	}
	_rebuild_macro_map();
}
void PlanetField3D::set_height_edits(const Ref<PlanetHeightEdits3D> &p_edits) {
	if (height_edits == p_edits) {
		return;
	}
	if (height_edits.is_valid()) {
		height_edits->disconnect_changed(callable_mp(this, &PlanetField3D::_height_edits_reconfigured));
		height_edits->disconnect(SNAME("edited"), callable_mp(this, &PlanetField3D::_height_edits_edited));
	}
	height_edits = p_edits;
	if (height_edits.is_valid()) {
		height_edits->connect_changed(callable_mp(this, &PlanetField3D::_height_edits_reconfigured));
		height_edits->connect(SNAME("edited"), callable_mp(this, &PlanetField3D::_height_edits_edited));
	}
	_height_edits_reconfigured();
}

Ref<PlanetHeightEdits3D> PlanetField3D::get_height_edits() const {
	return height_edits;
}

void PlanetField3D::_height_edits_reconfigured() {
	data.height_edits = height_edits.is_valid() ? height_edits->get_snapshot() : PlanetHeightEditsRef();
	emit_changed();
}

void PlanetField3D::_height_edits_edited(const Array &p_rects) {
	data.height_edits = height_edits.is_valid() ? height_edits->get_snapshot() : PlanetHeightEditsRef();
	emit_signal(SNAME("height_edits_changed"), p_rects);
}

Ref<PlanetMacroMap3D> PlanetField3D::get_macro_map() const {
	return macro_map;
}

void PlanetField3D::set_biome_profiles(const TypedArray<PlanetBiomeProfile3D> &p_profiles) {
	for (int i = 0; i < biome_profiles.size(); ++i) {
		Ref<PlanetBiomeProfile3D> old_profile = biome_profiles[i];
		if (old_profile.is_valid() && old_profile->is_connected("changed", callable_mp(this, &PlanetField3D::_rebuild_biomes))) {
			old_profile->disconnect("changed", callable_mp(this, &PlanetField3D::_rebuild_biomes));
		}
	}
	biome_profiles = p_profiles;
	for (int i = 0; i < biome_profiles.size(); ++i) {
		Ref<PlanetBiomeProfile3D> profile = biome_profiles[i];
		if (profile.is_valid() && !profile->is_connected("changed", callable_mp(this, &PlanetField3D::_rebuild_biomes))) {
			profile->connect("changed", callable_mp(this, &PlanetField3D::_rebuild_biomes));
		}
	}
	_rebuild_biomes();
}
TypedArray<PlanetBiomeProfile3D> PlanetField3D::get_biome_profiles() const {
	return biome_profiles;
}

void PlanetField3D::set_macro_height_scale(real_t p_v) {
	ERR_FAIL_COND_MSG(p_v < 0, "PlanetField3D macro_height_scale cannot be negative.");
	data.macro_height_scale = p_v;
	emit_changed();
}
real_t PlanetField3D::get_macro_height_scale() const { return data.macro_height_scale; }

void PlanetField3D::set_mountain_amplitude(real_t p_v) {
	ERR_FAIL_COND_MSG(p_v < 0, "PlanetField3D mountain_amplitude cannot be negative.");
	data.mountain_amplitude = p_v;
	emit_changed();
}
real_t PlanetField3D::get_mountain_amplitude() const { return data.mountain_amplitude; }

void PlanetField3D::set_mountain_ridge(real_t p_v) {
	ERR_FAIL_COND_MSG(p_v < 0, "PlanetField3D mountain_ridge cannot be negative.");
	data.mountain_ridge = p_v;
	emit_changed();
}
real_t PlanetField3D::get_mountain_ridge() const { return data.mountain_ridge; }

void PlanetField3D::set_plan_freedom(bool p_v) {
	data.plan_freedom = p_v;
	emit_changed();
}
bool PlanetField3D::get_plan_freedom() const { return data.plan_freedom; }

void PlanetField3D::set_cliff_strength(real_t p_v) {
	ERR_FAIL_COND_MSG(p_v < 0.0 || p_v > 1.0, "PlanetField3D cliff_strength is out of range.");
	data.cliff_strength = p_v;
	emit_changed();
}
real_t PlanetField3D::get_cliff_strength() const { return data.cliff_strength; }

void PlanetField3D::set_ice_strength(real_t p_v) {
	ERR_FAIL_COND_MSG(p_v < 0.0 || p_v > 1.0, "PlanetField3D ice_strength is out of range.");
	data.ice_strength = p_v;
	emit_changed();
}
real_t PlanetField3D::get_ice_strength() const { return data.ice_strength; }

void PlanetField3D::set_terrace_step(real_t p_v) {
	ERR_FAIL_COND_MSG(p_v < 0, "PlanetField3D terrace_step cannot be negative.");
	data.terrace_step = p_v;
	emit_changed();
}
real_t PlanetField3D::get_terrace_step() const { return data.terrace_step; }

void PlanetField3D::set_terrace_riser(real_t p_v) {
	ERR_FAIL_COND_MSG(p_v < 0.02 || p_v > 1.0, "PlanetField3D terrace_riser must be between 0.02 and 1.");
	data.terrace_riser = p_v;
	emit_changed();
}
real_t PlanetField3D::get_terrace_riser() const { return data.terrace_riser; }

#define PLANET_PLATEAU_SETGET(m_name, m_min)                                              \
	void PlanetField3D::set_##m_name(real_t p_v) {                                         \
		ERR_FAIL_COND_MSG(p_v < m_min, "PlanetField3D " #m_name " is below its minimum."); \
		data.m_name = p_v;                                                                 \
		emit_changed();                                                                    \
	}                                                                                      \
	real_t PlanetField3D::get_##m_name() const { return data.m_name; }

PLANET_PLATEAU_SETGET(plateau_height, 0.0)
PLANET_PLATEAU_SETGET(plateau_period, 1.0)
PLANET_PLATEAU_SETGET(plateau_edge, 0.01)
PLANET_PLATEAU_SETGET(plateau_spread, 0.0)

void PlanetField3D::set_plateau_levels(int p_v) {
	ERR_FAIL_COND_MSG(p_v < 1, "PlanetField3D plateau_levels must be at least 1.");
	data.plateau_levels = p_v;
	emit_changed();
}
int PlanetField3D::get_plateau_levels() const { return data.plateau_levels; }

void PlanetField3D::set_plateau_seed(int p_v) {
	data.plateau_seed = uint32_t(p_v);
	emit_changed();
}
int PlanetField3D::get_plateau_seed() const { return int(data.plateau_seed); }

void PlanetField3D::set_landform_period(real_t p_v) {
	ERR_FAIL_COND_MSG(p_v < 100.0 || p_v > 1e7, "PlanetField3D landform_period is out of range.");
	data.landforms.major.period = decltype(data.landforms.major.period)(p_v);
	emit_changed();
}
real_t PlanetField3D::get_landform_period() const { return real_t(data.landforms.major.period); }

void PlanetField3D::set_landform_height(real_t p_v) {
	ERR_FAIL_COND_MSG(p_v < 0.0 || p_v > 1e5, "PlanetField3D landform_height is out of range.");
	data.landforms.major.height = decltype(data.landforms.major.height)(p_v);
	emit_changed();
}
real_t PlanetField3D::get_landform_height() const { return real_t(data.landforms.major.height); }

void PlanetField3D::set_landform_tier_step(real_t p_v) {
	ERR_FAIL_COND_MSG(p_v < 1.0 || p_v > 1e4, "PlanetField3D landform_tier_step is out of range.");
	data.landforms.major.tier_step = decltype(data.landforms.major.tier_step)(p_v);
	emit_changed();
}
real_t PlanetField3D::get_landform_tier_step() const { return real_t(data.landforms.major.tier_step); }

void PlanetField3D::set_landform_density(real_t p_v) {
	ERR_FAIL_COND_MSG(p_v < 0.0 || p_v > 1.0, "PlanetField3D landform_density is out of range.");
	data.landforms.major.density = decltype(data.landforms.major.density)(p_v);
	emit_changed();
}
real_t PlanetField3D::get_landform_density() const { return real_t(data.landforms.major.density); }

void PlanetField3D::set_hill_period(real_t p_v) {
	ERR_FAIL_COND_MSG(p_v < 100.0 || p_v > 1e7, "PlanetField3D hill_period is out of range.");
	data.landforms.minor.period = decltype(data.landforms.minor.period)(p_v);
	emit_changed();
}
real_t PlanetField3D::get_hill_period() const { return real_t(data.landforms.minor.period); }

void PlanetField3D::set_hill_height(real_t p_v) {
	ERR_FAIL_COND_MSG(p_v < 0.0 || p_v > 1e5, "PlanetField3D hill_height is out of range.");
	data.landforms.minor.height = decltype(data.landforms.minor.height)(p_v);
	emit_changed();
}
real_t PlanetField3D::get_hill_height() const { return real_t(data.landforms.minor.height); }

void PlanetField3D::set_hill_tier_step(real_t p_v) {
	ERR_FAIL_COND_MSG(p_v < 1.0 || p_v > 1e4, "PlanetField3D hill_tier_step is out of range.");
	data.landforms.minor.tier_step = decltype(data.landforms.minor.tier_step)(p_v);
	emit_changed();
}
real_t PlanetField3D::get_hill_tier_step() const { return real_t(data.landforms.minor.tier_step); }

void PlanetField3D::set_hill_density(real_t p_v) {
	ERR_FAIL_COND_MSG(p_v < 0.0 || p_v > 1.0, "PlanetField3D hill_density is out of range.");
	data.landforms.minor.density = decltype(data.landforms.minor.density)(p_v);
	emit_changed();
}
real_t PlanetField3D::get_hill_density() const { return real_t(data.landforms.minor.density); }

void PlanetField3D::set_landform_warp(real_t p_v) {
	ERR_FAIL_COND_MSG(p_v < 0.0 || p_v > 0.6, "PlanetField3D landform_warp is out of range.");
	data.landforms.warp = decltype(data.landforms.warp)(p_v);
	emit_changed();
}
real_t PlanetField3D::get_landform_warp() const { return real_t(data.landforms.warp); }

void PlanetField3D::set_landform_riser(real_t p_v) {
	ERR_FAIL_COND_MSG(p_v < 0.02 || p_v > 0.5, "PlanetField3D landform_riser is out of range.");
	data.landforms.riser = decltype(data.landforms.riser)(p_v);
	emit_changed();
}
real_t PlanetField3D::get_landform_riser() const { return real_t(data.landforms.riser); }

void PlanetField3D::set_landform_seed(int p_v) {
	data.landforms.major.seed = uint32_t(p_v);
	emit_changed();
}
int PlanetField3D::get_landform_seed() const { return int(data.landforms.major.seed); }

void PlanetField3D::set_hill_seed(int p_v) {
	data.landforms.minor.seed = uint32_t(p_v);
	emit_changed();
}
int PlanetField3D::get_hill_seed() const { return int(data.landforms.minor.seed); }


Vector2 PlanetField3D::eval_unshelved_offset(const Vector3 &p_unit_dir) const {
	Vector3 d = p_unit_dir;
	if (d.is_zero_approx()) {
		return Vector2();
	}
	d.normalize();
	float strength = 0.f;
	const double offset = data.eval_unshelved_offset(d, strength);
	return Vector2(offset, strength);
}

void PlanetField3D::set_biome_kernel_radius(real_t p_v) {
	ERR_FAIL_COND_MSG(p_v <= 0, "PlanetField3D biome_kernel_radius must be greater than zero.");
	data.biomes.kernel_radius = float(p_v);
	emit_changed();
}
real_t PlanetField3D::get_biome_kernel_radius() const { return data.biomes.kernel_radius; }

void PlanetField3D::use_default_biomes() {
	const PlanetBiomeTable defaults = PlanetBiomeTable::make_default();
	TypedArray<PlanetBiomeProfile3D> list;
	for (int i = 0; i < defaults.count; ++i) {
		Ref<PlanetBiomeProfile3D> profile;
		profile.instantiate();
		const PlanetBiomeProfileData &e = defaults.entries[i];
		profile->set_anchor_temperature(e.anchor_temperature);
		profile->set_anchor_moisture(e.anchor_moisture);
		profile->set_base_elevation(e.base_elevation);
		profile->set_amplitude_scale(e.amplitude_scale);
		profile->set_frequency_scale(e.frequency_scale);
		profile->set_roughness(e.roughness);
		profile->set_terrace_strength(e.terrace_strength);
		profile->set_plateau_strength(e.plateau_strength);
		profile->set_landform_strength(e.landform_strength);
		profile->set_hill_strength(e.hill_strength);
		profile->set_cliff_set(e.cliff_set);
		profile->set_sea_ice(e.sea_ice);
		profile->set_shape_standard(e.shape.standard);
		profile->set_shape_billow(e.shape.billow);
		profile->set_shape_ridged(e.shape.ridged);
		// Field by field, which means every member added to PlanetBiomeProfileData has to be added
		// here too or it silently keeps the resource's own default. Adding the two material indices
		// and forgetting this line made every biome on the planet claim to be bare rock.
		profile->set_ground_material(e.ground_material);
		profile->set_cliff_material(e.cliff_material);
		list.push_back(profile);
	}
	set_biome_profiles(list);
}

// Blended amplitude scale, frequency scale and ridged weight at a direction. Exposed for tuning and
// for the demo's HUD -- being able to see which biome you are standing in is most of what makes the
// table tunable at all.
Vector3 PlanetField3D::get_blended_params(const Vector3 &p_unit_dir) const {
	PlanetHashNoise::FbmParams f;
	PlanetHashNoise::ShapeMix sh;
	double amp = 0.0;
	double off = 0.0;
	Vector3 d = p_unit_dir;
	if (d.length_squared() <= 0) {
		return Vector3();
	}
	d.normalize();
	float terrace_strength = 0.f;
	float plateau_strength = 0.f;
	data.resolve_params(d, f, sh, amp, off, terrace_strength, plateau_strength);
	const double amp_scale = data.amplitude > 0.0 ? amp / data.amplitude : 0.0;
	const double freq_scale = f.period > 0.f ? double(data.fbm.period) / double(f.period) : 0.0;
	return Vector3(amp_scale, freq_scale, sh.ridged);
}

PackedFloat32Array PlanetField3D::resolve_biome_at(real_t p_temperature, real_t p_moisture) const {
	PlanetBlendedParams b;
	PackedFloat32Array out;
	out.resize(9);
	if (!data.use_biomes()) {
		// No table: the master parameters, unscaled, so the caller needs no special case.
		out.set(0, 0.f);
		out.set(1, 1.f);
		out.set(2, 1.f);
		out.set(3, data.fbm.gain);
		out.set(4, data.shape.standard);
		out.set(5, data.shape.billow);
		out.set(6, data.shape.ridged);
		out.set(7, 0.f);
		out.set(8, 0.f);
		return out;
	}
	data.biomes.blend(float(p_temperature), float(p_moisture), b);
	out.set(0, b.base_elevation);
	out.set(1, b.amplitude_scale);
	out.set(2, b.frequency_scale);
	out.set(3, b.roughness);
	out.set(4, b.shape.standard);
	out.set(5, b.shape.billow);
	out.set(6, b.shape.ridged);
	out.set(7, b.terrace_strength);
	out.set(8, b.plateau_strength);
	return out;
}

void PlanetField3D::set_dig_margin(real_t p_v) {
	ERR_FAIL_COND_MSG(p_v < 0, "PlanetField3D dig_margin cannot be negative.");
	data.dig_margin = p_v;
	emit_changed();
}
real_t PlanetField3D::get_dig_margin() const { return data.dig_margin; }

void PlanetField3D::set_coast_enabled(bool p_value) {
	data.coast.enabled = p_value;
	emit_changed();
}
bool PlanetField3D::get_coast_enabled() const { return data.coast.enabled; }

void PlanetField3D::set_coast_noise_period(real_t p_value) {
	ERR_FAIL_COND_MSG(p_value <= 0 || !Math::is_finite(p_value), "Invalid coast noise_period.");
	data.coast.noise_period = p_value;
	emit_changed();
}
real_t PlanetField3D::get_coast_noise_period() const { return data.coast.noise_period; }

void PlanetField3D::set_coast_noise_amplitude(real_t p_value) {
	ERR_FAIL_COND_MSG(p_value < 0 || !Math::is_finite(p_value), "Invalid coast noise_amplitude.");
	data.coast.noise_amplitude = p_value;
	emit_changed();
}
real_t PlanetField3D::get_coast_noise_amplitude() const { return data.coast.noise_amplitude; }

void PlanetField3D::set_coast_character_period(real_t p_value) {
	ERR_FAIL_COND_MSG(p_value <= 0 || !Math::is_finite(p_value), "Invalid coast character_period.");
	data.coast.character_period = p_value;
	emit_changed();
}
real_t PlanetField3D::get_coast_character_period() const { return data.coast.character_period; }

void PlanetField3D::set_coast_cliff_height(real_t p_value) {
	ERR_FAIL_COND_MSG(p_value < 0 || !Math::is_finite(p_value), "Invalid coast cliff_height.");
	data.coast.cliff_height = p_value;
	emit_changed();
}
real_t PlanetField3D::get_coast_cliff_height() const { return data.coast.cliff_height; }

void PlanetField3D::set_coast_cliff_width(real_t p_value) {
	ERR_FAIL_COND_MSG(p_value <= 0 || !Math::is_finite(p_value), "Invalid coast cliff_width.");
	data.coast.cliff_width = p_value;
	emit_changed();
}
real_t PlanetField3D::get_coast_cliff_width() const { return data.coast.cliff_width; }

void PlanetField3D::set_coast_seed(int p_value) {
	data.coast.seed = p_value;
	emit_changed();
}
int PlanetField3D::get_coast_seed() const { return data.coast.seed; }

void PlanetField3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_coast_enabled", "value"), &PlanetField3D::set_coast_enabled);
	ClassDB::bind_method(D_METHOD("get_coast_enabled"), &PlanetField3D::get_coast_enabled);
	ClassDB::bind_method(D_METHOD("set_coast_noise_period", "value"), &PlanetField3D::set_coast_noise_period);
	ClassDB::bind_method(D_METHOD("get_coast_noise_period"), &PlanetField3D::get_coast_noise_period);
	ClassDB::bind_method(D_METHOD("set_coast_noise_amplitude", "value"), &PlanetField3D::set_coast_noise_amplitude);
	ClassDB::bind_method(D_METHOD("get_coast_noise_amplitude"), &PlanetField3D::get_coast_noise_amplitude);
	ClassDB::bind_method(D_METHOD("set_coast_character_period", "value"), &PlanetField3D::set_coast_character_period);
	ClassDB::bind_method(D_METHOD("get_coast_character_period"), &PlanetField3D::get_coast_character_period);
	ClassDB::bind_method(D_METHOD("set_coast_cliff_height", "value"), &PlanetField3D::set_coast_cliff_height);
	ClassDB::bind_method(D_METHOD("get_coast_cliff_height"), &PlanetField3D::get_coast_cliff_height);
	ClassDB::bind_method(D_METHOD("set_coast_cliff_width", "value"), &PlanetField3D::set_coast_cliff_width);
	ClassDB::bind_method(D_METHOD("get_coast_cliff_width"), &PlanetField3D::get_coast_cliff_width);
	ClassDB::bind_method(D_METHOD("set_coast_seed", "value"), &PlanetField3D::set_coast_seed);
	ClassDB::bind_method(D_METHOD("get_coast_seed"), &PlanetField3D::get_coast_seed);
	ClassDB::bind_method(D_METHOD("sample_coast", "unit_dir"), &PlanetField3D::sample_coast);

	ClassDB::bind_method(D_METHOD("set_base_radius", "radius"), &PlanetField3D::set_base_radius);
	ClassDB::bind_method(D_METHOD("get_base_radius"), &PlanetField3D::get_base_radius);
	ClassDB::bind_method(D_METHOD("set_amplitude", "amplitude"), &PlanetField3D::set_amplitude);
	ClassDB::bind_method(D_METHOD("get_amplitude"), &PlanetField3D::get_amplitude);
	ClassDB::bind_method(D_METHOD("set_seed", "seed"), &PlanetField3D::set_seed);
	ClassDB::bind_method(D_METHOD("get_seed"), &PlanetField3D::get_seed);
	ClassDB::bind_method(D_METHOD("set_period", "period"), &PlanetField3D::set_period);
	ClassDB::bind_method(D_METHOD("get_period"), &PlanetField3D::get_period);
	ClassDB::bind_method(D_METHOD("set_octaves", "octaves"), &PlanetField3D::set_octaves);
	ClassDB::bind_method(D_METHOD("get_octaves"), &PlanetField3D::get_octaves);
	ClassDB::bind_method(D_METHOD("set_lacunarity", "lacunarity"), &PlanetField3D::set_lacunarity);
	ClassDB::bind_method(D_METHOD("get_lacunarity"), &PlanetField3D::get_lacunarity);
	ClassDB::bind_method(D_METHOD("set_gain", "gain"), &PlanetField3D::set_gain);
	ClassDB::bind_method(D_METHOD("get_gain"), &PlanetField3D::get_gain);
	ClassDB::bind_method(D_METHOD("set_shape_standard", "value"), &PlanetField3D::set_shape_standard);
	ClassDB::bind_method(D_METHOD("get_shape_standard"), &PlanetField3D::get_shape_standard);
	ClassDB::bind_method(D_METHOD("set_shape_billow", "value"), &PlanetField3D::set_shape_billow);
	ClassDB::bind_method(D_METHOD("get_shape_billow"), &PlanetField3D::get_shape_billow);
	ClassDB::bind_method(D_METHOD("set_shape_ridged", "value"), &PlanetField3D::set_shape_ridged);
	ClassDB::bind_method(D_METHOD("get_shape_ridged"), &PlanetField3D::get_shape_ridged);
	ClassDB::bind_method(D_METHOD("set_warp_amplitude", "value"), &PlanetField3D::set_warp_amplitude);
	ClassDB::bind_method(D_METHOD("get_warp_amplitude"), &PlanetField3D::get_warp_amplitude);
	ClassDB::bind_method(D_METHOD("set_warp_period", "value"), &PlanetField3D::set_warp_period);
	ClassDB::bind_method(D_METHOD("get_warp_period"), &PlanetField3D::get_warp_period);
	ClassDB::bind_method(D_METHOD("set_warp_seed", "value"), &PlanetField3D::set_warp_seed);
	ClassDB::bind_method(D_METHOD("get_warp_seed"), &PlanetField3D::get_warp_seed);
	ClassDB::bind_method(D_METHOD("set_slope_erosion", "value"), &PlanetField3D::set_slope_erosion);
	ClassDB::bind_method(D_METHOD("get_slope_erosion"), &PlanetField3D::get_slope_erosion);
	ClassDB::bind_method(D_METHOD("set_floor_radius", "value"), &PlanetField3D::set_floor_radius);
	ClassDB::bind_method(D_METHOD("get_floor_radius"), &PlanetField3D::get_floor_radius);
	ClassDB::bind_method(D_METHOD("set_sea_level_radius", "value"), &PlanetField3D::set_sea_level_radius);
	ClassDB::bind_method(D_METHOD("get_sea_level_radius"), &PlanetField3D::get_sea_level_radius);

	ClassDB::bind_method(D_METHOD("eval_radius", "unit_dir"), &PlanetField3D::eval_radius);
	ClassDB::bind_method(D_METHOD("eval_noise_at", "position"), &PlanetField3D::eval_noise_at);
	ClassDB::bind_static_method("PlanetField3D", D_METHOD("get_noise_glsl"), &PlanetField3D::get_noise_glsl);
	ClassDB::bind_static_method("PlanetField3D", D_METHOD("set_cliff_shape", "shape"), &PlanetField3D::set_cliff_shape);
	ClassDB::bind_static_method("PlanetField3D", D_METHOD("get_cliff_shape"), &PlanetField3D::get_cliff_shape);
	ClassDB::bind_method(D_METHOD("get_cliff_shares", "directions", "reach"), &PlanetField3D::get_cliff_shares);
	ClassDB::bind_method(D_METHOD("set_macro_map", "map"), &PlanetField3D::set_macro_map);
	ClassDB::bind_method(D_METHOD("set_height_edits", "edits"), &PlanetField3D::set_height_edits);
	ClassDB::bind_method(D_METHOD("get_height_edits"), &PlanetField3D::get_height_edits);
	ADD_SIGNAL(MethodInfo("height_edits_changed", PropertyInfo(Variant::ARRAY, "rects")));
	ClassDB::bind_method(D_METHOD("get_macro_map"), &PlanetField3D::get_macro_map);
	ClassDB::bind_method(D_METHOD("set_biome_profiles", "profiles"), &PlanetField3D::set_biome_profiles);
	ClassDB::bind_method(D_METHOD("get_biome_profiles"), &PlanetField3D::get_biome_profiles);
	ClassDB::bind_method(D_METHOD("set_macro_height_scale", "value"), &PlanetField3D::set_macro_height_scale);
	ClassDB::bind_method(D_METHOD("get_macro_height_scale"), &PlanetField3D::get_macro_height_scale);
	ClassDB::bind_method(D_METHOD("set_mountain_amplitude", "value"), &PlanetField3D::set_mountain_amplitude);
	ClassDB::bind_method(D_METHOD("get_mountain_amplitude"), &PlanetField3D::get_mountain_amplitude);
	ClassDB::bind_method(D_METHOD("set_mountain_ridge", "value"), &PlanetField3D::set_mountain_ridge);
	ClassDB::bind_method(D_METHOD("get_mountain_ridge"), &PlanetField3D::get_mountain_ridge);
	ClassDB::bind_method(D_METHOD("set_plan_freedom", "value"), &PlanetField3D::set_plan_freedom);
	ClassDB::bind_method(D_METHOD("get_plan_freedom"), &PlanetField3D::get_plan_freedom);
	ClassDB::bind_method(D_METHOD("set_cliff_strength", "value"), &PlanetField3D::set_cliff_strength);
	ClassDB::bind_method(D_METHOD("get_cliff_strength"), &PlanetField3D::get_cliff_strength);
	ClassDB::bind_method(D_METHOD("set_ice_strength", "value"), &PlanetField3D::set_ice_strength);
	ClassDB::bind_method(D_METHOD("get_ice_strength"), &PlanetField3D::get_ice_strength);
	ClassDB::bind_method(D_METHOD("set_terrace_step", "value"), &PlanetField3D::set_terrace_step);
	ClassDB::bind_method(D_METHOD("get_terrace_step"), &PlanetField3D::get_terrace_step);
	ClassDB::bind_method(D_METHOD("set_terrace_riser", "value"), &PlanetField3D::set_terrace_riser);
	ClassDB::bind_method(D_METHOD("get_terrace_riser"), &PlanetField3D::get_terrace_riser);
	ClassDB::bind_method(D_METHOD("eval_unshelved_offset", "unit_dir"), &PlanetField3D::eval_unshelved_offset);
	ClassDB::bind_method(D_METHOD("set_plateau_height", "value"), &PlanetField3D::set_plateau_height);
	ClassDB::bind_method(D_METHOD("get_plateau_height"), &PlanetField3D::get_plateau_height);
	ClassDB::bind_method(D_METHOD("set_plateau_period", "value"), &PlanetField3D::set_plateau_period);
	ClassDB::bind_method(D_METHOD("get_plateau_period"), &PlanetField3D::get_plateau_period);
	ClassDB::bind_method(D_METHOD("set_plateau_levels", "value"), &PlanetField3D::set_plateau_levels);
	ClassDB::bind_method(D_METHOD("get_plateau_levels"), &PlanetField3D::get_plateau_levels);
	ClassDB::bind_method(D_METHOD("set_plateau_edge", "value"), &PlanetField3D::set_plateau_edge);
	ClassDB::bind_method(D_METHOD("get_plateau_edge"), &PlanetField3D::get_plateau_edge);
	ClassDB::bind_method(D_METHOD("set_plateau_spread", "value"), &PlanetField3D::set_plateau_spread);
	ClassDB::bind_method(D_METHOD("get_plateau_spread"), &PlanetField3D::get_plateau_spread);
	ClassDB::bind_method(D_METHOD("set_plateau_seed", "value"), &PlanetField3D::set_plateau_seed);
	ClassDB::bind_method(D_METHOD("get_plateau_seed"), &PlanetField3D::get_plateau_seed);
	ClassDB::bind_method(D_METHOD("set_landform_period", "value"), &PlanetField3D::set_landform_period);
	ClassDB::bind_method(D_METHOD("get_landform_period"), &PlanetField3D::get_landform_period);
	ClassDB::bind_method(D_METHOD("set_landform_height", "value"), &PlanetField3D::set_landform_height);
	ClassDB::bind_method(D_METHOD("get_landform_height"), &PlanetField3D::get_landform_height);
	ClassDB::bind_method(D_METHOD("set_landform_tier_step", "value"), &PlanetField3D::set_landform_tier_step);
	ClassDB::bind_method(D_METHOD("get_landform_tier_step"), &PlanetField3D::get_landform_tier_step);
	ClassDB::bind_method(D_METHOD("set_landform_density", "value"), &PlanetField3D::set_landform_density);
	ClassDB::bind_method(D_METHOD("get_landform_density"), &PlanetField3D::get_landform_density);
	ClassDB::bind_method(D_METHOD("set_hill_period", "value"), &PlanetField3D::set_hill_period);
	ClassDB::bind_method(D_METHOD("get_hill_period"), &PlanetField3D::get_hill_period);
	ClassDB::bind_method(D_METHOD("set_hill_height", "value"), &PlanetField3D::set_hill_height);
	ClassDB::bind_method(D_METHOD("get_hill_height"), &PlanetField3D::get_hill_height);
	ClassDB::bind_method(D_METHOD("set_hill_tier_step", "value"), &PlanetField3D::set_hill_tier_step);
	ClassDB::bind_method(D_METHOD("get_hill_tier_step"), &PlanetField3D::get_hill_tier_step);
	ClassDB::bind_method(D_METHOD("set_hill_density", "value"), &PlanetField3D::set_hill_density);
	ClassDB::bind_method(D_METHOD("get_hill_density"), &PlanetField3D::get_hill_density);
	ClassDB::bind_method(D_METHOD("set_landform_warp", "value"), &PlanetField3D::set_landform_warp);
	ClassDB::bind_method(D_METHOD("get_landform_warp"), &PlanetField3D::get_landform_warp);
	ClassDB::bind_method(D_METHOD("set_landform_riser", "value"), &PlanetField3D::set_landform_riser);
	ClassDB::bind_method(D_METHOD("get_landform_riser"), &PlanetField3D::get_landform_riser);
	ClassDB::bind_method(D_METHOD("set_landform_seed", "value"), &PlanetField3D::set_landform_seed);
	ClassDB::bind_method(D_METHOD("get_landform_seed"), &PlanetField3D::get_landform_seed);
	ClassDB::bind_method(D_METHOD("set_hill_seed", "value"), &PlanetField3D::set_hill_seed);
	ClassDB::bind_method(D_METHOD("get_hill_seed"), &PlanetField3D::get_hill_seed);
	ClassDB::bind_method(D_METHOD("set_biome_kernel_radius", "value"), &PlanetField3D::set_biome_kernel_radius);
	ClassDB::bind_method(D_METHOD("get_biome_kernel_radius"), &PlanetField3D::get_biome_kernel_radius);
	ClassDB::bind_method(D_METHOD("use_default_biomes"), &PlanetField3D::use_default_biomes);
	ClassDB::bind_method(D_METHOD("has_biomes"), &PlanetField3D::has_biomes);
	ClassDB::bind_method(D_METHOD("get_blended_params", "unit_dir"), &PlanetField3D::get_blended_params);
	ClassDB::bind_method(D_METHOD("resolve_biome_at", "temperature", "moisture"), &PlanetField3D::resolve_biome_at);
	ClassDB::bind_method(D_METHOD("has_water"), &PlanetField3D::has_water);
	ClassDB::bind_method(D_METHOD("sea_ice", "unit_dir"), &PlanetField3D::sea_ice);
	ClassDB::bind_method(D_METHOD("eval_ground", "unit_dir"), &PlanetField3D::eval_ground);
	ClassDB::bind_method(D_METHOD("eval_land", "unit_dir"), &PlanetField3D::eval_land);
	ClassDB::bind_method(D_METHOD("solid_at", "unit_dir", "radius"), &PlanetField3D::solid_at);
	ClassDB::bind_method(D_METHOD("sea_calmed", "unit_dir", "heights"), &PlanetField3D::sea_calmed);
	ClassDB::bind_method(D_METHOD("floe_at", "unit_dir"), &PlanetField3D::floe_at);
	ClassDB::bind_method(D_METHOD("ice_mesh", "tile", "tile_size", "kinds"), &PlanetField3D::ice_mesh);
	ClassDB::bind_method(D_METHOD("sea_depth", "unit_dir"), &PlanetField3D::sea_depth);
	ClassDB::bind_method(D_METHOD("is_submerged", "unit_dir"), &PlanetField3D::is_submerged);
	ClassDB::bind_method(D_METHOD("is_point_underwater", "point"), &PlanetField3D::is_point_underwater);
	ClassDB::bind_method(D_METHOD("dig_floor_radius", "unit_dir"), &PlanetField3D::dig_floor_radius);
	ClassDB::bind_method(D_METHOD("can_dig", "unit_dir"), &PlanetField3D::can_dig);
	ClassDB::bind_method(D_METHOD("distance_to_coast", "unit_dir", "max_search"), &PlanetField3D::distance_to_coast);
	ClassDB::bind_method(D_METHOD("set_dig_margin", "value"), &PlanetField3D::set_dig_margin);
	ClassDB::bind_method(D_METHOD("get_dig_margin"), &PlanetField3D::get_dig_margin);
	ClassDB::bind_method(D_METHOD("get_min_radius"), &PlanetField3D::get_min_radius);
	ClassDB::bind_method(D_METHOD("get_max_radius"), &PlanetField3D::get_max_radius);

	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "base_radius", PROPERTY_HINT_RANGE, "0.001,10000000,0.001,or_greater,suffix:m"), "set_base_radius", "get_base_radius");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "amplitude", PROPERTY_HINT_RANGE, "0,100000,0.001,or_greater,suffix:m"), "set_amplitude", "get_amplitude");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "seed"), "set_seed", "get_seed");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "period", PROPERTY_HINT_RANGE, "0.001,1000000,0.001,or_greater,suffix:m"), "set_period", "get_period");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "octaves", PROPERTY_HINT_RANGE, "1,32,1"), "set_octaves", "get_octaves");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "lacunarity", PROPERTY_HINT_RANGE, "1,8,0.001"), "set_lacunarity", "get_lacunarity");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "gain", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_gain", "get_gain");

	ADD_GROUP("Shaping", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "shape_standard", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_shape_standard", "get_shape_standard");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "shape_billow", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_shape_billow", "get_shape_billow");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "shape_ridged", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_shape_ridged", "get_shape_ridged");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "slope_erosion", PROPERTY_HINT_RANGE, "0,8,0.001,or_greater"), "set_slope_erosion", "get_slope_erosion");

	ADD_GROUP("Domain Warp", "warp_");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "warp_amplitude", PROPERTY_HINT_RANGE, "0,10000,0.001,or_greater,suffix:m"), "set_warp_amplitude", "get_warp_amplitude");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "warp_period", PROPERTY_HINT_RANGE, "0.001,1000000,0.001,or_greater,suffix:m"), "set_warp_period", "get_warp_period");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "warp_seed"), "set_warp_seed", "get_warp_seed");


	ADD_GROUP("Biomes", "");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "macro_map", PROPERTY_HINT_RESOURCE_TYPE, "PlanetMacroMap3D"), "set_macro_map", "get_macro_map");
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "biome_profiles", PROPERTY_HINT_TYPE_STRING,
						 vformat("%d/%d:PlanetBiomeProfile3D", Variant::OBJECT, PROPERTY_HINT_RESOURCE_TYPE)),
			"set_biome_profiles", "get_biome_profiles");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "biome_kernel_radius", PROPERTY_HINT_RANGE, "0.01,2,0.001"), "set_biome_kernel_radius", "get_biome_kernel_radius");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "macro_height_scale", PROPERTY_HINT_RANGE, "0,100000,0.001,or_greater,suffix:m"), "set_macro_height_scale", "get_macro_height_scale");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "mountain_amplitude", PROPERTY_HINT_RANGE, "0,8,0.001"), "set_mountain_amplitude", "get_mountain_amplitude");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "mountain_ridge", PROPERTY_HINT_RANGE, "0,4,0.001"), "set_mountain_ridge", "get_mountain_ridge");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "plan_freedom"), "set_plan_freedom", "get_plan_freedom");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "cliff_strength", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_cliff_strength", "get_cliff_strength");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "ice_strength", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_ice_strength", "get_ice_strength");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "terrace_step", PROPERTY_HINT_RANGE, "0,1000,0.1,or_greater,suffix:m"), "set_terrace_step", "get_terrace_step");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "terrace_riser", PROPERTY_HINT_RANGE, "0.02,1,0.001"), "set_terrace_riser", "get_terrace_riser");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "plateau_height", PROPERTY_HINT_RANGE, "0,1000,0.1,or_greater,suffix:m"), "set_plateau_height", "get_plateau_height");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "plateau_period", PROPERTY_HINT_RANGE, "1,1000000,1,or_greater,suffix:m"), "set_plateau_period", "get_plateau_period");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "plateau_levels", PROPERTY_HINT_RANGE, "1,16,1"), "set_plateau_levels", "get_plateau_levels");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "plateau_edge", PROPERTY_HINT_RANGE, "0.01,1,0.001"), "set_plateau_edge", "get_plateau_edge");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "plateau_spread", PROPERTY_HINT_RANGE, "0,8,0.01"), "set_plateau_spread", "get_plateau_spread");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "plateau_seed"), "set_plateau_seed", "get_plateau_seed");

	ADD_GROUP("Landforms", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "landform_period", PROPERTY_HINT_RANGE, "100,100000,1,or_greater,suffix:m"), "set_landform_period", "get_landform_period");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "landform_height", PROPERTY_HINT_RANGE, "0,5000,0.1,or_greater,suffix:m"), "set_landform_height", "get_landform_height");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "landform_tier_step", PROPERTY_HINT_RANGE, "1,500,0.1,or_greater,suffix:m"), "set_landform_tier_step", "get_landform_tier_step");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "landform_density", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_landform_density", "get_landform_density");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "hill_period", PROPERTY_HINT_RANGE, "100,100000,1,or_greater,suffix:m"), "set_hill_period", "get_hill_period");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "hill_height", PROPERTY_HINT_RANGE, "0,1000,0.1,or_greater,suffix:m"), "set_hill_height", "get_hill_height");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "hill_tier_step", PROPERTY_HINT_RANGE, "1,500,0.1,or_greater,suffix:m"), "set_hill_tier_step", "get_hill_tier_step");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "hill_density", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_hill_density", "get_hill_density");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "landform_warp", PROPERTY_HINT_RANGE, "0,0.6,0.001"), "set_landform_warp", "get_landform_warp");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "landform_riser", PROPERTY_HINT_RANGE, "0.02,0.5,0.001"), "set_landform_riser", "get_landform_riser");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "landform_seed"), "set_landform_seed", "get_landform_seed");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "hill_seed"), "set_hill_seed", "get_hill_seed");


	ADD_GROUP("Coasts", "coast_");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "coast_enabled"), "set_coast_enabled", "get_coast_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "coast_noise_period", PROPERTY_HINT_RANGE, "1,1000000,1,or_greater,suffix:m"), "set_coast_noise_period", "get_coast_noise_period");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "coast_noise_amplitude", PROPERTY_HINT_RANGE, "0,10000,1,or_greater,suffix:m"), "set_coast_noise_amplitude", "get_coast_noise_amplitude");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "coast_character_period", PROPERTY_HINT_RANGE, "1,1000000,1,or_greater,suffix:m"), "set_coast_character_period", "get_coast_character_period");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "coast_cliff_height", PROPERTY_HINT_RANGE, "0,1000,1,or_greater,suffix:m"), "set_coast_cliff_height", "get_coast_cliff_height");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "coast_cliff_width", PROPERTY_HINT_RANGE, "0.01,100,0.01,or_greater"), "set_coast_cliff_width", "get_coast_cliff_width");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "coast_seed"), "set_coast_seed", "get_coast_seed");

	ADD_GROUP("Surface Levels", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "floor_radius", PROPERTY_HINT_RANGE, "0,10000000,0.001,or_greater,suffix:m"), "set_floor_radius", "get_floor_radius");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "dig_margin", PROPERTY_HINT_RANGE, "0,10000,0.5,or_greater,suffix:m along surface"), "set_dig_margin", "get_dig_margin");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sea_level_radius", PROPERTY_HINT_RANGE, "0,10000000,0.001,or_greater,suffix:m"), "set_sea_level_radius", "get_sea_level_radius");

}
