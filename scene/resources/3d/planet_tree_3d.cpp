/**************************************************************************/
/*  planet_tree_3d.cpp                                                    */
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

#include "planet_tree_3d.h"

#include "core/config/project_settings.h"
#include "core/object/class_db.h"

void PlanetTree3D::hint_from_list(PropertyInfo &p_property, const String &p_setting) {
	const PackedStringArray names = GLOBAL_GET(p_setting);
	const String all = String(",").join(names);
	if (p_property.type == Variant::PACKED_STRING_ARRAY) {
		p_property.hint = PROPERTY_HINT_TYPE_STRING;
		p_property.hint_string = vformat("%d/%d:%s", Variant::STRING, PROPERTY_HINT_ENUM_SUGGESTION, all);
	} else {
		p_property.hint = PROPERTY_HINT_ENUM_SUGGESTION;
		p_property.hint_string = all;
	}
}

void PlanetTree3D::register_settings() {
	GLOBAL_DEF("planets/trees/trunk_styles", PackedStringArray());
	GLOBAL_DEF("planets/trees/foliage_types", PackedStringArray());
	GLOBAL_DEF("planets/trees/trunk_materials", PackedStringArray());
	GLOBAL_DEF("planets/trees/foliage_materials", PackedStringArray());
	GLOBAL_DEF("planets/biomes/terrain_shapes", PackedStringArray());
	GLOBAL_DEF("planets/biomes/ores", PackedStringArray());
}

void PlanetTree3D::_validate_property(PropertyInfo &p_property) const {
	Resource::_validate_property(p_property);
	if (p_property.name == "trunk_style") {
		PlanetTree3D::hint_from_list(p_property, "planets/trees/trunk_styles");
	} else if (p_property.name == "foliage_type") {
		PlanetTree3D::hint_from_list(p_property, "planets/trees/foliage_types");
	} else if (p_property.name == "trunk_materials") {
		PlanetTree3D::hint_from_list(p_property, "planets/trees/trunk_materials");
	} else if (p_property.name == "foliage_materials") {
		PlanetTree3D::hint_from_list(p_property, "planets/trees/foliage_materials");
	}
}

void PlanetTree3D::set_trunk_style(const String &p_v) {
	trunk_style = p_v;
	emit_changed();
}
String PlanetTree3D::get_trunk_style() const {
	return trunk_style;
}

void PlanetTree3D::set_foliage_type(const String &p_v) {
	foliage_type = p_v;
	emit_changed();
}
String PlanetTree3D::get_foliage_type() const {
	return foliage_type;
}

void PlanetTree3D::set_models(const PackedStringArray &p_v) {
	models = p_v;
	emit_changed();
}
PackedStringArray PlanetTree3D::get_models() const {
	return models;
}

void PlanetTree3D::set_model_height(real_t p_v) {
	model_height = MAX(p_v, real_t(0.1));
	emit_changed();
}
real_t PlanetTree3D::get_model_height() const {
	return model_height;
}

void PlanetTree3D::set_trunk_materials(const PackedStringArray &p_v) {
	trunk_materials = p_v;
	emit_changed();
}
PackedStringArray PlanetTree3D::get_trunk_materials() const {
	return trunk_materials;
}

void PlanetTree3D::set_trunk_tint(const Color &p_v) {
	trunk_tint = p_v;
	emit_changed();
}
Color PlanetTree3D::get_trunk_tint() const {
	return trunk_tint;
}

void PlanetTree3D::set_foliage_materials(const PackedStringArray &p_v) {
	foliage_materials = p_v;
	emit_changed();
}
PackedStringArray PlanetTree3D::get_foliage_materials() const {
	return foliage_materials;
}

void PlanetTree3D::set_leaf_variation(real_t p_v) {
	leaf_variation = CLAMP(p_v, real_t(0), real_t(2));
	emit_changed();
}
real_t PlanetTree3D::get_leaf_variation() const {
	return leaf_variation;
}

void PlanetTree3D::set_leaf_texture(const String &p_v) {
	leaf_texture = p_v;
	emit_changed();
}
String PlanetTree3D::get_leaf_texture() const {
	return leaf_texture;
}

void PlanetTree3D::set_leaf_texture_mean(real_t p_v) {
	leaf_texture_mean = CLAMP(p_v, real_t(0), real_t(1));
	emit_changed();
}
real_t PlanetTree3D::get_leaf_texture_mean() const {
	return leaf_texture_mean;
}

void PlanetTree3D::set_height(const Vector2 &p_v) {
	height = p_v;
	emit_changed();
}
Vector2 PlanetTree3D::get_height() const {
	return height;
}

void PlanetTree3D::set_trunk_radius(real_t p_v) {
	trunk_radius = CLAMP(p_v, real_t(0.01), real_t(10));
	emit_changed();
}
real_t PlanetTree3D::get_trunk_radius() const {
	return trunk_radius;
}

void PlanetTree3D::set_trunk_height(real_t p_v) {
	trunk_height = CLAMP(p_v, real_t(0.1), real_t(20));
	emit_changed();
}
real_t PlanetTree3D::get_trunk_height() const {
	return trunk_height;
}

void PlanetTree3D::set_root_spread(real_t p_v) {
	root_spread = CLAMP(p_v, real_t(0), real_t(20));
	emit_changed();
}
real_t PlanetTree3D::get_root_spread() const {
	return root_spread;
}

void PlanetTree3D::set_stumps(const String &p_v) {
	stumps = p_v;
	emit_changed();
}
String PlanetTree3D::get_stumps() const {
	return stumps;
}

void PlanetTree3D::set_stump_radius(real_t p_v) {
	stump_radius = CLAMP(p_v, real_t(0.01), real_t(10));
	emit_changed();
}
real_t PlanetTree3D::get_stump_radius() const {
	return stump_radius;
}

void PlanetTree3D::set_near_distance(const Vector2 &p_v) {
	near_distance = p_v;
	emit_changed();
}
Vector2 PlanetTree3D::get_near_distance() const {
	return near_distance;
}

void PlanetTree3D::set_far_distance(const Vector2 &p_v) {
	far_distance = p_v;
	emit_changed();
}
Vector2 PlanetTree3D::get_far_distance() const {
	return far_distance;
}

void PlanetTree3D::set_impostor_px(int p_v) {
	impostor_px = CLAMP(p_v, int(64), int(512));
	emit_changed();
}
int PlanetTree3D::get_impostor_px() const {
	return impostor_px;
}

void PlanetTree3D::set_impostor_far_px(real_t p_v) {
	impostor_far_px = CLAMP(p_v, real_t(0), real_t(128));
	emit_changed();
}
real_t PlanetTree3D::get_impostor_far_px() const {
	return impostor_far_px;
}

void PlanetTree3D::set_shadow_width(real_t p_v) {
	shadow_width = CLAMP(p_v, real_t(0), real_t(2));
	emit_changed();
}
real_t PlanetTree3D::get_shadow_width() const {
	return shadow_width;
}

void PlanetTree3D::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_trunk_style", "value"), &PlanetTree3D::set_trunk_style);
	ClassDB::bind_method(D_METHOD("get_trunk_style"), &PlanetTree3D::get_trunk_style);
	ClassDB::bind_method(D_METHOD("set_foliage_type", "value"), &PlanetTree3D::set_foliage_type);
	ClassDB::bind_method(D_METHOD("get_foliage_type"), &PlanetTree3D::get_foliage_type);
	ClassDB::bind_method(D_METHOD("set_models", "value"), &PlanetTree3D::set_models);
	ClassDB::bind_method(D_METHOD("get_models"), &PlanetTree3D::get_models);
	ClassDB::bind_method(D_METHOD("set_model_height", "value"), &PlanetTree3D::set_model_height);
	ClassDB::bind_method(D_METHOD("get_model_height"), &PlanetTree3D::get_model_height);
	ClassDB::bind_method(D_METHOD("set_trunk_materials", "value"), &PlanetTree3D::set_trunk_materials);
	ClassDB::bind_method(D_METHOD("get_trunk_materials"), &PlanetTree3D::get_trunk_materials);
	ClassDB::bind_method(D_METHOD("set_trunk_tint", "value"), &PlanetTree3D::set_trunk_tint);
	ClassDB::bind_method(D_METHOD("get_trunk_tint"), &PlanetTree3D::get_trunk_tint);
	ClassDB::bind_method(D_METHOD("set_foliage_materials", "value"), &PlanetTree3D::set_foliage_materials);
	ClassDB::bind_method(D_METHOD("get_foliage_materials"), &PlanetTree3D::get_foliage_materials);
	ClassDB::bind_method(D_METHOD("set_leaf_variation", "value"), &PlanetTree3D::set_leaf_variation);
	ClassDB::bind_method(D_METHOD("get_leaf_variation"), &PlanetTree3D::get_leaf_variation);
	ClassDB::bind_method(D_METHOD("set_leaf_texture", "value"), &PlanetTree3D::set_leaf_texture);
	ClassDB::bind_method(D_METHOD("get_leaf_texture"), &PlanetTree3D::get_leaf_texture);
	ClassDB::bind_method(D_METHOD("set_leaf_texture_mean", "value"), &PlanetTree3D::set_leaf_texture_mean);
	ClassDB::bind_method(D_METHOD("get_leaf_texture_mean"), &PlanetTree3D::get_leaf_texture_mean);
	ClassDB::bind_method(D_METHOD("set_height", "value"), &PlanetTree3D::set_height);
	ClassDB::bind_method(D_METHOD("get_height"), &PlanetTree3D::get_height);
	ClassDB::bind_method(D_METHOD("set_trunk_radius", "value"), &PlanetTree3D::set_trunk_radius);
	ClassDB::bind_method(D_METHOD("get_trunk_radius"), &PlanetTree3D::get_trunk_radius);
	ClassDB::bind_method(D_METHOD("set_trunk_height", "value"), &PlanetTree3D::set_trunk_height);
	ClassDB::bind_method(D_METHOD("get_trunk_height"), &PlanetTree3D::get_trunk_height);
	ClassDB::bind_method(D_METHOD("set_root_spread", "value"), &PlanetTree3D::set_root_spread);
	ClassDB::bind_method(D_METHOD("get_root_spread"), &PlanetTree3D::get_root_spread);
	ClassDB::bind_method(D_METHOD("set_stumps", "value"), &PlanetTree3D::set_stumps);
	ClassDB::bind_method(D_METHOD("get_stumps"), &PlanetTree3D::get_stumps);
	ClassDB::bind_method(D_METHOD("set_stump_radius", "value"), &PlanetTree3D::set_stump_radius);
	ClassDB::bind_method(D_METHOD("get_stump_radius"), &PlanetTree3D::get_stump_radius);
	ClassDB::bind_method(D_METHOD("set_near_distance", "value"), &PlanetTree3D::set_near_distance);
	ClassDB::bind_method(D_METHOD("get_near_distance"), &PlanetTree3D::get_near_distance);
	ClassDB::bind_method(D_METHOD("set_far_distance", "value"), &PlanetTree3D::set_far_distance);
	ClassDB::bind_method(D_METHOD("get_far_distance"), &PlanetTree3D::get_far_distance);
	ClassDB::bind_method(D_METHOD("set_impostor_px", "value"), &PlanetTree3D::set_impostor_px);
	ClassDB::bind_method(D_METHOD("get_impostor_px"), &PlanetTree3D::get_impostor_px);
	ClassDB::bind_method(D_METHOD("set_impostor_far_px", "value"), &PlanetTree3D::set_impostor_far_px);
	ClassDB::bind_method(D_METHOD("get_impostor_far_px"), &PlanetTree3D::get_impostor_far_px);
	ClassDB::bind_method(D_METHOD("set_shadow_width", "value"), &PlanetTree3D::set_shadow_width);
	ClassDB::bind_method(D_METHOD("get_shadow_width"), &PlanetTree3D::get_shadow_width);

	ADD_GROUP("Shape", "");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "trunk_style", PROPERTY_HINT_ENUM_SUGGESTION, ""), "set_trunk_style", "get_trunk_style");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "foliage_type", PROPERTY_HINT_ENUM_SUGGESTION, ""), "set_foliage_type", "get_foliage_type");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_STRING_ARRAY, "models", PROPERTY_HINT_TYPE_STRING, vformat("%d/%d:*.glb", Variant::STRING, PROPERTY_HINT_FILE)), "set_models", "get_models");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "model_height", PROPERTY_HINT_RANGE, "0.1,100,0.01,or_greater,suffix:m"), "set_model_height", "get_model_height");

	ADD_GROUP("Materials", "");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_STRING_ARRAY, "trunk_materials", PROPERTY_HINT_TYPE_STRING, ""), "set_trunk_materials", "get_trunk_materials");
	ADD_PROPERTY(PropertyInfo(Variant::COLOR, "trunk_tint", PROPERTY_HINT_COLOR_NO_ALPHA, ""), "set_trunk_tint", "get_trunk_tint");
	ADD_PROPERTY(PropertyInfo(Variant::PACKED_STRING_ARRAY, "foliage_materials", PROPERTY_HINT_TYPE_STRING, ""), "set_foliage_materials", "get_foliage_materials");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "leaf_variation", PROPERTY_HINT_RANGE, "0,2,0.01"), "set_leaf_variation", "get_leaf_variation");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "leaf_texture", PROPERTY_HINT_FILE, "*.png"), "set_leaf_texture", "get_leaf_texture");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "leaf_texture_mean", PROPERTY_HINT_RANGE, "0,1,0.0001"), "set_leaf_texture_mean", "get_leaf_texture_mean");

	ADD_GROUP("Size", "");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "height", PROPERTY_HINT_NONE, "suffix:m"), "set_height", "get_height");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "trunk_radius", PROPERTY_HINT_RANGE, "0.01,10,0.01,suffix:m"), "set_trunk_radius", "get_trunk_radius");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "trunk_height", PROPERTY_HINT_RANGE, "0.1,20,0.1,suffix:m"), "set_trunk_height", "get_trunk_height");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "root_spread", PROPERTY_HINT_RANGE, "0,20,0.01,suffix:m"), "set_root_spread", "get_root_spread");

	ADD_GROUP("Stump", "");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "stumps", PROPERTY_HINT_FILE, "*.glb"), "set_stumps", "get_stumps");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "stump_radius", PROPERTY_HINT_RANGE, "0.01,10,0.01,suffix:m"), "set_stump_radius", "get_stump_radius");

	ADD_GROUP("Drawing", "");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "near_distance", PROPERTY_HINT_NONE, "suffix:m"), "set_near_distance", "get_near_distance");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR2, "far_distance", PROPERTY_HINT_NONE, "suffix:m"), "set_far_distance", "get_far_distance");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "impostor_px", PROPERTY_HINT_RANGE, "64,512,1"), "set_impostor_px", "get_impostor_px");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "impostor_far_px", PROPERTY_HINT_RANGE, "0,128,1"), "set_impostor_far_px", "get_impostor_far_px");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "shadow_width", PROPERTY_HINT_RANGE, "0,2,0.01"), "set_shadow_width", "get_shadow_width");
}
