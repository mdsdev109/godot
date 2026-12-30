/**************************************************************************/
/*  planet_tree_3d.h                                                      */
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
#include "core/variant/typed_array.h"

// A kind of tree a planet's biomes may grow (PlanetBiomeProfile3D::trees): its shape, which its models have, and the materials
// it may be finished in. The names it chooses from are lists in the project settings (planets/trees/*), so a project adds a bark
// or a foliage of its own without a change here. The engine draws and places none: that is the game's.
class PlanetTree3D : public Resource {
	GDCLASS(PlanetTree3D, Resource);

	String trunk_style = "";
	String foliage_type = "";
	PackedStringArray models;
	real_t model_height = 8.0;
	PackedStringArray trunk_materials;
	Color trunk_tint = Color(1, 1, 1);
	PackedStringArray foliage_materials;
	real_t leaf_variation = 1.0;
	String leaf_texture = "";
	real_t leaf_texture_mean = 0.057;
	Vector2 height = Vector2(6, 12);
	real_t trunk_radius = 0.4;
	real_t trunk_height = 2.6;
	real_t root_spread = 0.0;
	String stumps = "";
	real_t stump_radius = 0.42;
	Vector2 near_distance;
	Vector2 far_distance;
	int impostor_px = 192;
	real_t impostor_far_px = 16.0;
	real_t shadow_width = 1.0;

protected:
	static void _bind_methods();
	void _validate_property(PropertyInfo &p_property) const;

public:
	// The names of the project's list `p_setting`, for a property of one of them or of several.
	static void hint_from_list(PropertyInfo &p_property, const String &p_setting);
	static void register_settings();

	void set_trunk_style(const String &p_v);
	String get_trunk_style() const;
	void set_foliage_type(const String &p_v);
	String get_foliage_type() const;
	void set_models(const PackedStringArray &p_v);
	PackedStringArray get_models() const;
	void set_model_height(real_t p_v);
	real_t get_model_height() const;
	void set_trunk_materials(const PackedStringArray &p_v);
	PackedStringArray get_trunk_materials() const;
	void set_trunk_tint(const Color &p_v);
	Color get_trunk_tint() const;
	void set_foliage_materials(const PackedStringArray &p_v);
	PackedStringArray get_foliage_materials() const;
	void set_leaf_variation(real_t p_v);
	real_t get_leaf_variation() const;
	void set_leaf_texture(const String &p_v);
	String get_leaf_texture() const;
	void set_leaf_texture_mean(real_t p_v);
	real_t get_leaf_texture_mean() const;
	void set_height(const Vector2 &p_v);
	Vector2 get_height() const;
	void set_trunk_radius(real_t p_v);
	real_t get_trunk_radius() const;
	void set_trunk_height(real_t p_v);
	real_t get_trunk_height() const;
	void set_root_spread(real_t p_v);
	real_t get_root_spread() const;
	void set_stumps(const String &p_v);
	String get_stumps() const;
	void set_stump_radius(real_t p_v);
	real_t get_stump_radius() const;
	void set_near_distance(const Vector2 &p_v);
	Vector2 get_near_distance() const;
	void set_far_distance(const Vector2 &p_v);
	Vector2 get_far_distance() const;
	void set_impostor_px(int p_v);
	int get_impostor_px() const;
	void set_impostor_far_px(real_t p_v);
	real_t get_impostor_far_px() const;
	void set_shadow_width(real_t p_v);
	real_t get_shadow_width() const;
};
