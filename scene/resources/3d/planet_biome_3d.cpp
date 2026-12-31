/**************************************************************************/
/*  planet_biome_3d.cpp                                                   */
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

#include "planet_biome_3d.h"

#include "core/object/class_db.h"
#include "core/variant/variant_utility.h"

// ---------------------------------------------------------------- PlanetBiomeProfile3D

#define PB_SETGET(name, member, lo, hi)                                          \
	void PlanetBiomeProfile3D::set_##name(real_t p_v) {                          \
		data.member = CLAMP(float(p_v), float(lo), float(hi));                   \
		emit_changed();                                                          \
	}                                                                            \
	real_t PlanetBiomeProfile3D::get_##name() const { return data.member; }

PB_SETGET(anchor_temperature, anchor_temperature, 0.0, 1.0)
PB_SETGET(anchor_moisture, anchor_moisture, 0.0, 1.0)
PB_SETGET(base_elevation, base_elevation, -4.0, 4.0)
PB_SETGET(amplitude_scale, amplitude_scale, 0.0, 16.0)
PB_SETGET(frequency_scale, frequency_scale, 0.001, 64.0)
PB_SETGET(roughness, roughness, 0.0, 1.0)
PB_SETGET(terrace_strength, terrace_strength, 0.0, 1.0)
PB_SETGET(plateau_strength, plateau_strength, 0.0, 1.0)
PB_SETGET(landform_strength, landform_strength, 0.0, 2.0)
PB_SETGET(hill_strength, hill_strength, 0.0, 2.0)
PB_SETGET(sea_ice, sea_ice, 0.0, 1.0)
PB_SETGET(shape_standard, shape.standard, 0.0, 1.0)
PB_SETGET(shape_billow, shape.billow, 0.0, 1.0)
PB_SETGET(shape_ridged, shape.ridged, 0.0, 1.0)

#undef PB_SETGET

void PlanetBiomeProfile3D::set_cliff_set(int p_set) {
	data.cliff_set = CLAMP(p_set, 0, PlanetBiomeTable::MAX_BIOMES - 1);
	emit_changed();
}
int PlanetBiomeProfile3D::get_cliff_set() const {
	return data.cliff_set;
}

// Integers, so they do not go through the float clamp macro above. Clamped to the palette anyway:
// an index the renderer has no material for would read a texture layer that is not there.
void PlanetBiomeProfile3D::set_ground_material(int p_v) {
	data.ground_material = CLAMP(p_v, 0, 15);
	emit_changed();
}
int PlanetBiomeProfile3D::get_ground_material() const { return data.ground_material; }

void PlanetBiomeProfile3D::set_cliff_material(int p_v) {
	data.cliff_material = CLAMP(p_v, 0, 15);
	emit_changed();
}
int PlanetBiomeProfile3D::get_cliff_material() const { return data.cliff_material; }

void PlanetBiomeProfile3D::_validate_property(PropertyInfo &p_property) const {
	Resource::_validate_property(p_property);
	if (p_property.name == "terrain_shape") {
		PlanetTree3D::hint_from_list(p_property, "planets/biomes/terrain_shapes");
	} else if (p_property.name == "favoured_ores") {
		PlanetTree3D::hint_from_list(p_property, "planets/biomes/ores");
	}
}

void PlanetBiomeProfile3D::set_terrain_shape(const String &p_v) {
	terrain_shape = p_v;
	emit_changed();
}
String PlanetBiomeProfile3D::get_terrain_shape() const {
	return terrain_shape;
}

void PlanetBiomeProfile3D::set_ground_tint(const Color &p_v) {
	ground_tint = p_v;
	emit_changed();
}
Color PlanetBiomeProfile3D::get_ground_tint() const {
	return ground_tint;
}

void PlanetBiomeProfile3D::set_trees(const TypedArray<PlanetTree3D> &p_v) {
	trees = p_v;
	emit_changed();
}
TypedArray<PlanetTree3D> PlanetBiomeProfile3D::get_trees() const {
	return trees;
}

void PlanetBiomeProfile3D::set_trees_picked(int p_v) {
	trees_picked = CLAMP(p_v, int(1), int(16));
	emit_changed();
}
int PlanetBiomeProfile3D::get_trees_picked() const {
	return trees_picked;
}

void PlanetBiomeProfile3D::set_tree_density(real_t p_v) {
	tree_density = CLAMP(p_v, real_t(0), real_t(1));
	emit_changed();
}
real_t PlanetBiomeProfile3D::get_tree_density() const {
	return tree_density;
}

void PlanetBiomeProfile3D::set_tree_clumping(real_t p_v) {
	tree_clumping = CLAMP(p_v, real_t(0), real_t(1));
	emit_changed();
}
real_t PlanetBiomeProfile3D::get_tree_clumping() const {
	return tree_clumping;
}

void PlanetBiomeProfile3D::set_tree_clump_size(real_t p_v) {
	tree_clump_size = MAX(p_v, real_t(20));
	emit_changed();
}
real_t PlanetBiomeProfile3D::get_tree_clump_size() const {
	return tree_clump_size;
}

void PlanetBiomeProfile3D::set_odd_coloured(real_t p_v) {
	odd_coloured = CLAMP(p_v, real_t(0), real_t(1));
	emit_changed();
}
real_t PlanetBiomeProfile3D::get_odd_coloured() const {
	return odd_coloured;
}

void PlanetBiomeProfile3D::set_giant_trees(const TypedArray<PlanetTree3D> &p_v) {
	giant_trees = p_v;
	emit_changed();
}
TypedArray<PlanetTree3D> PlanetBiomeProfile3D::get_giant_trees() const {
	return giant_trees;
}

void PlanetBiomeProfile3D::set_giant_trees_picked(int p_v) {
	giant_trees_picked = CLAMP(p_v, int(1), int(16));
	emit_changed();
}
int PlanetBiomeProfile3D::get_giant_trees_picked() const {
	return giant_trees_picked;
}

void PlanetBiomeProfile3D::set_giant_odd_coloured(real_t p_v) {
	giant_odd_coloured = CLAMP(p_v, real_t(0), real_t(1));
	emit_changed();
}
real_t PlanetBiomeProfile3D::get_giant_odd_coloured() const {
	return giant_odd_coloured;
}

void PlanetBiomeProfile3D::set_flowers(real_t p_v) {
	flowers = CLAMP(p_v, real_t(0), real_t(1));
	emit_changed();
}
real_t PlanetBiomeProfile3D::get_flowers() const {
	return flowers;
}

void PlanetBiomeProfile3D::set_bushes(real_t p_v) {
	bushes = CLAMP(p_v, real_t(0), real_t(1));
	emit_changed();
}
real_t PlanetBiomeProfile3D::get_bushes() const {
	return bushes;
}

void PlanetBiomeProfile3D::set_ferns(real_t p_v) {
	ferns = CLAMP(p_v, real_t(0), real_t(1));
	emit_changed();
}
real_t PlanetBiomeProfile3D::get_ferns() const {
	return ferns;
}

void PlanetBiomeProfile3D::set_boulders(real_t p_v) {
	boulders = CLAMP(p_v, real_t(0), real_t(1));
	emit_changed();
}
real_t PlanetBiomeProfile3D::get_boulders() const {
	return boulders;
}

void PlanetBiomeProfile3D::set_ore_amount(real_t p_v) {
	ore_amount = CLAMP(p_v, real_t(0), real_t(1));
	emit_changed();
}
real_t PlanetBiomeProfile3D::get_ore_amount() const {
	return ore_amount;
}

void PlanetBiomeProfile3D::set_favoured_ores(const PackedStringArray &p_v) {
	favoured_ores = p_v;
	emit_changed();
}
PackedStringArray PlanetBiomeProfile3D::get_favoured_ores() const {
	return favoured_ores;
}

void PlanetBiomeProfile3D::set_wildlife(const Ref<Resource> &p_v) {
	wildlife = p_v;
	emit_changed();
}
Ref<Resource> PlanetBiomeProfile3D::get_wildlife() const {
	return wildlife;
}

void PlanetBiomeProfile3D::_bind_methods() {
#define PB_BIND(name)                                                                             \
	ClassDB::bind_method(D_METHOD("set_" #name, "value"), &PlanetBiomeProfile3D::set_##name);      \
	ClassDB::bind_method(D_METHOD("get_" #name), &PlanetBiomeProfile3D::get_##name);

	PB_BIND(anchor_temperature)
	PB_BIND(anchor_moisture)
	PB_BIND(base_elevation)
	PB_BIND(amplitude_scale)
	PB_BIND(frequency_scale)
	PB_BIND(roughness)
	PB_BIND(terrace_strength)
	PB_BIND(plateau_strength)
	PB_BIND(landform_strength)
	PB_BIND(hill_strength)
	PB_BIND(sea_ice)
	PB_BIND(cliff_set)
	PB_BIND(shape_standard)
	PB_BIND(shape_billow)
	PB_BIND(shape_ridged)
	PB_BIND(ground_material)
	PB_BIND(cliff_material)
#undef PB_BIND

	ClassDB::bind_method(D_METHOD("set_terrain_shape", "value"), &PlanetBiomeProfile3D::set_terrain_shape);
	ClassDB::bind_method(D_METHOD("get_terrain_shape"), &PlanetBiomeProfile3D::get_terrain_shape);
	ClassDB::bind_method(D_METHOD("set_ground_tint", "value"), &PlanetBiomeProfile3D::set_ground_tint);
	ClassDB::bind_method(D_METHOD("get_ground_tint"), &PlanetBiomeProfile3D::get_ground_tint);
	ClassDB::bind_method(D_METHOD("set_trees", "value"), &PlanetBiomeProfile3D::set_trees);
	ClassDB::bind_method(D_METHOD("get_trees"), &PlanetBiomeProfile3D::get_trees);
	ClassDB::bind_method(D_METHOD("set_trees_picked", "value"), &PlanetBiomeProfile3D::set_trees_picked);
	ClassDB::bind_method(D_METHOD("get_trees_picked"), &PlanetBiomeProfile3D::get_trees_picked);
	ClassDB::bind_method(D_METHOD("set_tree_density", "value"), &PlanetBiomeProfile3D::set_tree_density);
	ClassDB::bind_method(D_METHOD("get_tree_density"), &PlanetBiomeProfile3D::get_tree_density);
	ClassDB::bind_method(D_METHOD("set_tree_clumping", "value"), &PlanetBiomeProfile3D::set_tree_clumping);
	ClassDB::bind_method(D_METHOD("get_tree_clumping"), &PlanetBiomeProfile3D::get_tree_clumping);
	ClassDB::bind_method(D_METHOD("set_tree_clump_size", "value"), &PlanetBiomeProfile3D::set_tree_clump_size);
	ClassDB::bind_method(D_METHOD("get_tree_clump_size"), &PlanetBiomeProfile3D::get_tree_clump_size);
	ClassDB::bind_method(D_METHOD("set_odd_coloured", "value"), &PlanetBiomeProfile3D::set_odd_coloured);
	ClassDB::bind_method(D_METHOD("get_odd_coloured"), &PlanetBiomeProfile3D::get_odd_coloured);
	ClassDB::bind_method(D_METHOD("set_giant_trees", "value"), &PlanetBiomeProfile3D::set_giant_trees);
	ClassDB::bind_method(D_METHOD("get_giant_trees"), &PlanetBiomeProfile3D::get_giant_trees);
	ClassDB::bind_method(D_METHOD("set_giant_trees_picked", "value"), &PlanetBiomeProfile3D::set_giant_trees_picked);
	ClassDB::bind_method(D_METHOD("get_giant_trees_picked"), &PlanetBiomeProfile3D::get_giant_trees_picked);
	ClassDB::bind_method(D_METHOD("set_giant_odd_coloured", "value"), &PlanetBiomeProfile3D::set_giant_odd_coloured);
	ClassDB::bind_method(D_METHOD("get_giant_odd_coloured"), &PlanetBiomeProfile3D::get_giant_odd_coloured);
	ClassDB::bind_method(D_METHOD("set_flowers", "value"), &PlanetBiomeProfile3D::set_flowers);
	ClassDB::bind_method(D_METHOD("get_flowers"), &PlanetBiomeProfile3D::get_flowers);
	ClassDB::bind_method(D_METHOD("set_bushes", "value"), &PlanetBiomeProfile3D::set_bushes);
	ClassDB::bind_method(D_METHOD("get_bushes"), &PlanetBiomeProfile3D::get_bushes);
	ClassDB::bind_method(D_METHOD("set_ferns", "value"), &PlanetBiomeProfile3D::set_ferns);
	ClassDB::bind_method(D_METHOD("get_ferns"), &PlanetBiomeProfile3D::get_ferns);
	ClassDB::bind_method(D_METHOD("set_boulders", "value"), &PlanetBiomeProfile3D::set_boulders);
	ClassDB::bind_method(D_METHOD("get_boulders"), &PlanetBiomeProfile3D::get_boulders);
	ClassDB::bind_method(D_METHOD("set_ore_amount", "value"), &PlanetBiomeProfile3D::set_ore_amount);
	ClassDB::bind_method(D_METHOD("get_ore_amount"), &PlanetBiomeProfile3D::get_ore_amount);
	ClassDB::bind_method(D_METHOD("set_favoured_ores", "value"), &PlanetBiomeProfile3D::set_favoured_ores);
	ClassDB::bind_method(D_METHOD("get_favoured_ores"), &PlanetBiomeProfile3D::get_favoured_ores);
	ClassDB::bind_method(D_METHOD("set_wildlife", "value"), &PlanetBiomeProfile3D::set_wildlife);
	ClassDB::bind_method(D_METHOD("get_wildlife"), &PlanetBiomeProfile3D::get_wildlife);

	ADD_GROUP("Climate Anchor", "anchor_");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "anchor_temperature", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_anchor_temperature", "get_anchor_temperature");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "anchor_moisture", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_anchor_moisture", "get_anchor_moisture");

	ADD_GROUP("Terrain", "");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "terrain_shape", PROPERTY_HINT_ENUM_SUGGESTION, ""), "set_terrain_shape", "get_terrain_shape");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "base_elevation", PROPERTY_HINT_RANGE, "-4,4,0.001"), "set_base_elevation", "get_base_elevation");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "amplitude_scale", PROPERTY_HINT_RANGE, "0,16,0.001"), "set_amplitude_scale", "get_amplitude_scale");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "frequency_scale", PROPERTY_HINT_RANGE, "0.001,64,0.001"), "set_frequency_scale", "get_frequency_scale");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "roughness", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_roughness", "get_roughness");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "terrace_strength", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_terrace_strength", "get_terrace_strength");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "plateau_strength", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_plateau_strength", "get_plateau_strength");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "landform_strength", PROPERTY_HINT_RANGE, "0,2,0.001"), "set_landform_strength", "get_landform_strength");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "hill_strength", PROPERTY_HINT_RANGE, "0,2,0.001"), "set_hill_strength", "get_hill_strength");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sea_ice", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_sea_ice", "get_sea_ice");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "cliff_set", PROPERTY_HINT_RANGE, "0,15,1"), "set_cliff_set", "get_cliff_set");

	ADD_GROUP("Shape Mix", "shape_");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "shape_standard", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_shape_standard", "get_shape_standard");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "shape_billow", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_shape_billow", "get_shape_billow");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "shape_ridged", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_shape_ridged", "get_shape_ridged");

	ADD_GROUP("Surface", "");
	const char *mat_hint = "Grass,Dry Grass,Sand,Gravel,Rock,Cliff,Snow,Ice";
	ADD_PROPERTY(PropertyInfo(Variant::INT, "ground_material", PROPERTY_HINT_ENUM, mat_hint), "set_ground_material", "get_ground_material");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "cliff_material", PROPERTY_HINT_ENUM, mat_hint), "set_cliff_material", "get_cliff_material");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "ground_tint", PROPERTY_HINT_COLOR_NO_ALPHA, ""), "set_ground_tint", "get_ground_tint");

	ADD_GROUP("Trees", "");
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "trees", PROPERTY_HINT_ARRAY_TYPE, MAKE_RESOURCE_TYPE_HINT("PlanetTree3D")), "set_trees", "get_trees");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "trees_picked", PROPERTY_HINT_RANGE, "1,16,1"), "set_trees_picked", "get_trees_picked");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "odd_coloured", PROPERTY_HINT_RANGE, "0,1,0.005"), "set_odd_coloured", "get_odd_coloured");

	ADD_GROUP("Giant Trees", "giant_");
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "giant_trees", PROPERTY_HINT_ARRAY_TYPE, MAKE_RESOURCE_TYPE_HINT("PlanetTree3D")), "set_giant_trees", "get_giant_trees");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "giant_trees_picked", PROPERTY_HINT_RANGE, "1,16,1"), "set_giant_trees_picked", "get_giant_trees_picked");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "giant_odd_coloured", PROPERTY_HINT_RANGE, "0,1,0.005"), "set_giant_odd_coloured", "get_giant_odd_coloured");

	ADD_GROUP("Tree Placement", "tree_");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "tree_density", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_tree_density", "get_tree_density");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "tree_clumping", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_tree_clumping", "get_tree_clumping");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "tree_clump_size", PROPERTY_HINT_RANGE, "20,2000,1,or_greater,suffix:m"), "set_tree_clump_size", "get_tree_clump_size");

	ADD_GROUP("Plants", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "flowers", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_flowers", "get_flowers");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "bushes", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_bushes", "get_bushes");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "ferns", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_ferns", "get_ferns");

	ADD_GROUP("Rocks", "");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "boulders", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_boulders", "get_boulders");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "ore_amount", PROPERTY_HINT_RANGE, "0,1,0.01"), "set_ore_amount", "get_ore_amount");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_STRING_ARRAY, "favoured_ores", PROPERTY_HINT_TYPE_STRING, ""), "set_favoured_ores", "get_favoured_ores");

	ADD_GROUP("Animals", "");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "wildlife", PROPERTY_HINT_RESOURCE_TYPE, "Resource"), "set_wildlife", "get_wildlife");
}

// ---------------------------------------------------------------- PlanetMacroMap3D

void PlanetMacroMap3D::set_resolution(int p_resolution) {
	ERR_FAIL_COND_MSG(p_resolution < 4 || p_resolution > 8192, "PlanetMacroMap3D resolution must be between 4 and 8192.");
	ERR_FAIL_COND_MSG((p_resolution & (p_resolution - 1)) != 0, "PlanetMacroMap3D resolution must be a power of two.");
	resolution = p_resolution;
	// The existing map is now the wrong size. Dropped rather than resampled: a resize is a re-bake or
	// a re-import, and silently stretching authored data would be worse than making it explicit.
	data.reset();
	_republish();
	emit_changed();
}
int PlanetMacroMap3D::get_resolution() const { return resolution; }

void PlanetMacroMap3D::set_bake_radius(real_t p_radius) {
	ERR_FAIL_COND_MSG(p_radius <= 0, "PlanetMacroMap3D bake_radius must be positive.");
	bake_radius = p_radius;
	emit_changed();
}
real_t PlanetMacroMap3D::get_bake_radius() const { return bake_radius; }

#define PM_SETGET(name, member, type, lo, hi)                                   \
	void PlanetMacroMap3D::set_##name(type p_v) {                               \
		bake_params.member = CLAMP(p_v, type(lo), type(hi));                    \
		emit_changed();                                                         \
	}                                                                           \
	type PlanetMacroMap3D::get_##name() const { return type(bake_params.member); }

PM_SETGET(continent_period, continent_period, real_t, 1.0, 1e9)
PM_SETGET(continent_octaves, continent_octaves, int, 1, 12)
PM_SETGET(polar_weight, polar_weight, real_t, 0.0, 1.0)
PM_SETGET(polar_falloff, polar_falloff, real_t, 0.05, 16.0)
PM_SETGET(temperature_scale, temperature_scale, real_t, 0.0, 4.0)
PM_SETGET(moisture_temperature_weight, moisture_temperature_weight, real_t, 0.0, 1.0)
PM_SETGET(lapse_rate, lapse_rate, real_t, 0.0, 2.0)
PM_SETGET(moisture_period, moisture_period, real_t, 1.0, 1e9)
PM_SETGET(moisture_octaves, moisture_octaves, int, 1, 12)
PM_SETGET(temperature_period, temperature_period, real_t, 1.0, 1e9)
PM_SETGET(temperature_octaves, temperature_octaves, int, 1, 12)
PM_SETGET(climate_gain, climate_gain, real_t, 0.05, 0.95)
PM_SETGET(weirdness_period, weirdness_period, real_t, 1.0, 1e9)
PM_SETGET(weirdness_octaves, weirdness_octaves, int, 1, 12)

#undef PM_SETGET

void PlanetMacroMap3D::set_normalize_channels(bool p_v) {
	bake_params.normalize_channels = p_v;
	emit_changed();
}
bool PlanetMacroMap3D::get_normalize_channels() const { return bake_params.normalize_channels; }

void PlanetMacroMap3D::set_seed(int p_seed) {
	bake_params.seed = uint32_t(p_seed);
	emit_changed();
}
int PlanetMacroMap3D::get_seed() const { return int(bake_params.seed); }

PlanetMacroMap3D::~PlanetMacroMap3D() {
	PlanetMacroMapRegistry::unregister_map(registry_id);
}

// Replaces the registered map with the current data. Called after anything that produces new texels,
// so a shape resolving the id always gets what the inspector is showing.
void PlanetMacroMap3D::_republish() {
	if (data != nullptr) {
		data->measure();
	}
	PlanetMacroMapRegistry::unregister_map(registry_id);
	registry_id = data != nullptr ? PlanetMacroMapRegistry::register_map(data) : 0;
}

void PlanetMacroMap3D::bake() {
	std::shared_ptr<PlanetMacroMapData> fresh = std::make_shared<PlanetMacroMapData>();
	fresh->allocate(resolution);
	fresh->bake(bake_params, bake_radius);
	data = fresh;
	_republish();
	emit_changed();
}

Error PlanetMacroMap3D::set_face_image(int p_face, const Ref<Image> &p_image) {
	ERR_FAIL_INDEX_V(p_face, PlanetMacroMapData::FACE_COUNT, ERR_INVALID_PARAMETER);
	ERR_FAIL_COND_V_MSG(p_image.is_null(), ERR_INVALID_PARAMETER, "PlanetMacroMap3D face image is null.");
	ERR_FAIL_COND_V_MSG(p_image->get_width() != resolution || p_image->get_height() != resolution,
			ERR_INVALID_PARAMETER,
			vformat("PlanetMacroMap3D face image must be %dx%d to match the map resolution.", resolution, resolution));

	if (data == nullptr || !data->is_valid()) {
		std::shared_ptr<PlanetMacroMapData> fresh = std::make_shared<PlanetMacroMapData>();
		fresh->allocate(resolution);
		data = fresh;
	}

	for (int y = 0; y < resolution; ++y) {
		for (int x = 0; x < resolution; ++x) {
			const Color c = p_image->get_pixel(x, y);
			PlanetMacroSample &s = data->at_mut(p_face, x, y);
			s.height = float(c.r);
			s.temperature = float(c.g);
			s.moisture = float(c.b);
			s.weirdness = float(c.a);
		}
	}
	_republish();
	emit_changed();
	return OK;
}

Ref<Image> PlanetMacroMap3D::get_face_image(int p_face) const {
	ERR_FAIL_INDEX_V(p_face, PlanetMacroMapData::FACE_COUNT, Ref<Image>());
	ERR_FAIL_COND_V_MSG(!is_baked(), Ref<Image>(), "PlanetMacroMap3D has no data; bake() or set_face_image() first.");

	// Half-float rather than 8-bit: 256 levels of continental height is about 78 m per step over a
	// 20 km range, and bilinear interpolation turns that into visible macro-scale faceting rather
	// than hiding it. Round-trips through export and re-import without losing authored detail.
	Ref<Image> img = Image::create_empty(resolution, resolution, false, Image::FORMAT_RGBAH);
	for (int y = 0; y < resolution; ++y) {
		for (int x = 0; x < resolution; ++x) {
			const PlanetMacroSample &s = data->at(p_face, x, y);
			img->set_pixel(x, y, Color(s.height, s.temperature, s.moisture, s.weirdness));
		}
	}
	return img;
}

Ref<Image> PlanetMacroMap3D::get_face_image_float(int p_face) const {
	ERR_FAIL_INDEX_V(p_face, PlanetMacroMapData::FACE_COUNT, Ref<Image>());
	ERR_FAIL_COND_V_MSG(!is_baked(), Ref<Image>(), "PlanetMacroMap3D has no data; bake() or set_face_image() first.");

	// Full 32-bit float, unlike get_face_image(). Half-float is right for authoring round-trips and
	// wrong for a renderer: its 5e-4 quantisation of the climate is multiplied by the biome frequency
	// scale into a noise lattice coordinate of about 1300 units, which moves the terrain by most of a
	// cell and shows up as the GPU surface disagreeing with the collider by metres.
	Ref<Image> img = Image::create_empty(resolution, resolution, false, Image::FORMAT_RGBAF);
	for (int y = 0; y < resolution; ++y) {
		for (int x = 0; x < resolution; ++x) {
			const PlanetMacroSample &s = data->at(p_face, x, y);
			img->set_pixel(x, y, Color(s.height, s.temperature, s.moisture, s.weirdness));
		}
	}
	return img;
}

Color PlanetMacroMap3D::sample_direction(const Vector3 &p_dir) const {
	if (!is_baked()) {
		return Color(0, 0, 0, 0);
	}
	Vector3 d = p_dir;
	if (d.length_squared() <= 0) {
		return Color(0, 0, 0, 0);
	}
	d.normalize();
	const PlanetMacroSample s = data->sample(d);
	return Color(s.height, s.temperature, s.moisture, s.weirdness);
}

void PlanetMacroMap3D::_bind_methods() {
#define PM_BIND(name)                                                                        \
	ClassDB::bind_method(D_METHOD("set_" #name, "value"), &PlanetMacroMap3D::set_##name);     \
	ClassDB::bind_method(D_METHOD("get_" #name), &PlanetMacroMap3D::get_##name);

	PM_BIND(resolution)
	PM_BIND(bake_radius)
	PM_BIND(seed)
	PM_BIND(continent_period)
	PM_BIND(continent_octaves)
	PM_BIND(polar_weight)
	PM_BIND(polar_falloff)
	PM_BIND(temperature_scale)
	PM_BIND(moisture_temperature_weight)
	PM_BIND(lapse_rate)
	PM_BIND(moisture_period)
	PM_BIND(moisture_octaves)
	PM_BIND(temperature_period)
	PM_BIND(temperature_octaves)
	PM_BIND(climate_gain)
	PM_BIND(normalize_channels)
	PM_BIND(weirdness_period)
	PM_BIND(weirdness_octaves)
#undef PM_BIND

	ClassDB::bind_method(D_METHOD("bake"), &PlanetMacroMap3D::bake);
	ClassDB::bind_method(D_METHOD("get_registry_id"), &PlanetMacroMap3D::get_registry_id);
	ClassDB::bind_method(D_METHOD("is_baked"), &PlanetMacroMap3D::is_baked);
	ClassDB::bind_method(D_METHOD("set_face_image", "face", "image"), &PlanetMacroMap3D::set_face_image);
	ClassDB::bind_method(D_METHOD("get_face_image", "face"), &PlanetMacroMap3D::get_face_image);
	ClassDB::bind_method(D_METHOD("get_face_image_float", "face"), &PlanetMacroMap3D::get_face_image_float);
	ClassDB::bind_method(D_METHOD("sample_direction", "direction"), &PlanetMacroMap3D::sample_direction);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "resolution", PROPERTY_HINT_ENUM, "64:64,128:128,256:256,512:512,1024:1024,2048:2048,4096:4096"), "set_resolution", "get_resolution");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "bake_radius", PROPERTY_HINT_RANGE, "1,100000000,0.001,or_greater,suffix:m"), "set_bake_radius", "get_bake_radius");

	ADD_GROUP("Procedural Bake", "");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "seed"), "set_seed", "get_seed");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "continent_period", PROPERTY_HINT_RANGE, "1,100000000,1,or_greater,suffix:m"), "set_continent_period", "get_continent_period");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "continent_octaves", PROPERTY_HINT_RANGE, "1,12,1"), "set_continent_octaves", "get_continent_octaves");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "temperature_period", PROPERTY_HINT_RANGE, "1,100000000,1,or_greater,suffix:m"), "set_temperature_period", "get_temperature_period");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "temperature_octaves", PROPERTY_HINT_RANGE, "1,12,1"), "set_temperature_octaves", "get_temperature_octaves");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "climate_gain", PROPERTY_HINT_RANGE, "0.05,0.95,0.001"), "set_climate_gain", "get_climate_gain");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "polar_weight", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_polar_weight", "get_polar_weight");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "polar_falloff", PROPERTY_HINT_RANGE, "0.05,16,0.01"), "set_polar_falloff", "get_polar_falloff");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "temperature_scale", PROPERTY_HINT_RANGE, "0,4,0.001"), "set_temperature_scale", "get_temperature_scale");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "moisture_temperature_weight", PROPERTY_HINT_RANGE, "0,1,0.001"), "set_moisture_temperature_weight", "get_moisture_temperature_weight");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "lapse_rate", PROPERTY_HINT_RANGE, "0,2,0.001"), "set_lapse_rate", "get_lapse_rate");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "moisture_period", PROPERTY_HINT_RANGE, "1,100000000,1,or_greater,suffix:m"), "set_moisture_period", "get_moisture_period");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "moisture_octaves", PROPERTY_HINT_RANGE, "1,12,1"), "set_moisture_octaves", "get_moisture_octaves");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "weirdness_period", PROPERTY_HINT_RANGE, "1,100000000,1,or_greater,suffix:m"), "set_weirdness_period", "get_weirdness_period");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "weirdness_octaves", PROPERTY_HINT_RANGE, "1,12,1"), "set_weirdness_octaves", "get_weirdness_octaves");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "normalize_channels"), "set_normalize_channels", "get_normalize_channels");
}
