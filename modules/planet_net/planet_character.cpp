/**************************************************************************/
/*  planet_character.cpp                                                  */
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

#include "planet_character.h"
#include "planet_net_protocol.h"

#include "core/object/class_db.h"

void PlanetCharacter::step(const Vector2 &p_move, float p_yaw, int p_buttons, double p_dt) {
	PlanetNet::WalkerInput in;
	in.move = Vector2(float(p_move.x), float(p_move.y));
	in.yaw = p_yaw;
	in.buttons = uint16_t(p_buttons);
	in.abilities = ability_input;
	in.aim = aim_input;
	++walker.water.tick;
	state = walker.step(state, in, p_dt);
}

double PlanetCharacter::get_wave_height(const Vector3 &p_rest, double p_rough, double p_depth, double p_seconds) {
	ERR_FAIL_COND_V(!PlanetNet::sea_waves().ready, 0.0);
	static PlanetNet::PlanetWater water;
	double high[PlanetNet::SeaWaves::MOVING];
	water.heights(p_rough, p_depth, high);
	return water.height_at(p_rest, high, p_seconds);
}

Dictionary PlanetCharacter::get_gun_info(int p_weapon) {
	using namespace PlanetNet;
	Dictionary d;
	if (p_weapon < 0 || p_weapon >= WEAPON_COUNT || !moves().gun(uint8_t(p_weapon)).is_gun()) {
		return d;
	}
	const Gun &g = moves().gun(uint8_t(p_weapon));
	d["name"] = String(g.name);
	d["fire"] = int(g.fire);
	d["cycle"] = int(g.cycle);
	d["reload"] = int(g.reload);
	d["capacity"] = int(g.capacity);
	d["settle_ticks"] = int(g.settle_ticks);
	d["spread_max"] = g.spread_max;
	d["spread_min"] = g.spread_min;
	d["glint"] = g.glint;
	d["speed"] = g.speed;
	d["instant"] = g.instant;
	d["pierce"] = g.pierce;
	return d;
}

Dictionary PlanetCharacter::get_move_info(int p_id) {
	using namespace PlanetNet;
	Dictionary d;
	if (p_id < 0 || p_id >= ACTION_COUNT) {
		return d;
	}
	const Move &m = moves().get(uint8_t(p_id));
	d["id"] = p_id;
	d["name"] = String(m.name);
	d["kind"] = int(m.kind);
	d["ticks"] = int(m.ticks);
	d["stamina"] = int(m.stamina);
	d["focus"] = int(m.focus);
	d["cooldown"] = int(m.cooldown);
	d["steer"] = m.steer;
	d["upper_body"] = m.upper_body;
	d["track_to"] = int(m.track_to);
	d["track_rate"] = m.track_rate;
	d["root"] = int(m.root);
	d["root_from"] = int(m.root_from);
	d["root_to"] = int(m.root_to);
	d["root_speed"] = m.root_speed;
	d["invulnerable_from"] = int(m.invulnerable_from);
	d["invulnerable_to"] = int(m.invulnerable_to);
	d["armour"] = int(m.armour);
	d["armour_from"] = int(m.armour_from);
	d["armour_to"] = int(m.armour_to);
	d["fragile"] = m.fragile;
	d["shape"] = int(m.shape);
	d["hit_from"] = int(m.hit_from);
	d["hit_to"] = int(m.hit_to);
	d["reach"] = m.reach;
	d["arc"] = m.arc;
	d["radius"] = m.radius;
	d["range"] = m.range;
	d["damage"] = int(m.damage);
	d["head_damage"] = int(m.head_damage);
	d["chamber_at"] = int(m.chamber_at);
	d["load_at"] = int(m.load_at);
	d["poise_damage"] = int(m.poise_damage);
	d["reaction"] = int(m.reaction);
	Array cancels;
	for (uint8_t i = 0; i < m.cancel_count; ++i) {
		Dictionary c;
		c["into"] = int(m.cancels[i].into);
		c["from"] = int(m.cancels[i].from);
		c["to"] = int(m.cancels[i].to);
		c["extra_stamina"] = int(m.cancels[i].extra_stamina);
		cancels.push_back(c);
	}
	d["cancels"] = cancels;
	return d;
}

void PlanetCharacter::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_field", "field"), &PlanetCharacter::set_field);
	ClassDB::bind_method(D_METHOD("set_bend", "ground_radius", "radius", "sea_radius", "fade_start", "fade_end", "relief_start", "relief_end"), &PlanetCharacter::set_bend, DEFVAL(0.0), DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("shot_path", "from", "through", "range"), &PlanetCharacter::shot_path);
	ClassDB::bind_method(D_METHOD("drawn_path", "eye", "dir", "range", "amount"), &PlanetCharacter::drawn_path);
	ClassDB::bind_method(D_METHOD("trace_path", "points"), &PlanetCharacter::trace_path);
	ClassDB::bind_method(D_METHOD("get_muzzle"), &PlanetCharacter::get_muzzle);
	ClassDB::bind_method(D_METHOD("set_weapon", "weapon", "rounds", "stowed"), &PlanetCharacter::set_weapon, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("shot_body", "a", "b", "feet", "low"), &PlanetCharacter::shot_body);
	ClassDB::bind_method(D_METHOD("receive_shot", "attacker", "head"), &PlanetCharacter::receive_shot);
	ClassDB::bind_method(D_METHOD("is_low"), &PlanetCharacter::is_low);
	ClassDB::bind_method(D_METHOD("get_field"), &PlanetCharacter::get_field);
	ClassDB::bind_method(D_METHOD("set_planet_radius", "radius"), &PlanetCharacter::set_planet_radius);
	ClassDB::bind_method(D_METHOD("get_planet_radius"), &PlanetCharacter::get_planet_radius);
	ClassDB::bind_method(D_METHOD("set_walk_speed", "speed"), &PlanetCharacter::set_walk_speed);
	ClassDB::bind_method(D_METHOD("get_walk_speed"), &PlanetCharacter::get_walk_speed);
	ClassDB::bind_method(D_METHOD("set_sprint_speed", "speed"), &PlanetCharacter::set_sprint_speed);
	ClassDB::bind_method(D_METHOD("get_sprint_speed"), &PlanetCharacter::get_sprint_speed);
	ClassDB::bind_method(D_METHOD("set_climb_speed", "speed"), &PlanetCharacter::set_climb_speed);
	ClassDB::bind_method(D_METHOD("get_climb_speed"), &PlanetCharacter::get_climb_speed);
	ClassDB::bind_method(D_METHOD("set_jump_speed", "speed"), &PlanetCharacter::set_jump_speed);
	ClassDB::bind_method(D_METHOD("get_jump_speed"), &PlanetCharacter::get_jump_speed);
	ClassDB::bind_method(D_METHOD("set_gravity", "gravity"), &PlanetCharacter::set_gravity);
	ClassDB::bind_method(D_METHOD("get_gravity"), &PlanetCharacter::get_gravity);
	ClassDB::bind_method(D_METHOD("set_can_climb", "can"), &PlanetCharacter::set_can_climb);
	ClassDB::bind_method(D_METHOD("get_can_climb"), &PlanetCharacter::get_can_climb);
	ClassDB::bind_method(D_METHOD("set_input_buffer_ticks", "ticks"), &PlanetCharacter::set_input_buffer_ticks);
	ClassDB::bind_method(D_METHOD("get_input_buffer_ticks"), &PlanetCharacter::get_input_buffer_ticks);
	ClassDB::bind_method(D_METHOD("add_carve", "centre", "radius"), &PlanetCharacter::add_carve);
	ClassDB::bind_method(D_METHOD("clear_carves"), &PlanetCharacter::clear_carves);
	ClassDB::bind_method(D_METHOD("get_ground_radius", "direction"), &PlanetCharacter::get_ground_radius);
	ClassDB::bind_method(D_METHOD("is_inside", "point"), &PlanetCharacter::is_inside);
	ClassDB::bind_method(D_METHOD("set_physics_space", "space"), &PlanetCharacter::set_physics_space);
	ClassDB::bind_method(D_METHOD("get_physics_space"), &PlanetCharacter::get_physics_space);
	ClassDB::bind_method(D_METHOD("set_collision_mask", "mask"), &PlanetCharacter::set_collision_mask);
	ClassDB::bind_method(D_METHOD("get_collision_mask"), &PlanetCharacter::get_collision_mask);
	ClassDB::bind_method(D_METHOD("add_exclude", "body"), &PlanetCharacter::add_exclude);
	ClassDB::bind_method(D_METHOD("clear_excludes"), &PlanetCharacter::clear_excludes);
	ClassDB::bind_method(D_METHOD("set_use_terrain", "use"), &PlanetCharacter::set_use_terrain);
	ClassDB::bind_method(D_METHOD("get_use_terrain"), &PlanetCharacter::get_use_terrain);
	ClassDB::bind_method(D_METHOD("set_gravity_centre", "centre"), &PlanetCharacter::set_gravity_centre);
	ClassDB::bind_method(D_METHOD("get_gravity_centre"), &PlanetCharacter::get_gravity_centre);
	ClassDB::bind_method(D_METHOD("set_uniform_down", "down"), &PlanetCharacter::set_uniform_down);
	ClassDB::bind_method(D_METHOD("get_uniform_down"), &PlanetCharacter::get_uniform_down);
	ClassDB::bind_method(D_METHOD("get_up_at", "point"), &PlanetCharacter::get_up_at);
	ClassDB::bind_method(D_METHOD("cast_ray", "from", "to"), &PlanetCharacter::cast_ray);
	ClassDB::bind_method(D_METHOD("add_shell", "centre", "inner_radius", "outer_radius"), &PlanetCharacter::add_shell);
	ClassDB::bind_method(D_METHOD("clear_shells"), &PlanetCharacter::clear_shells);
	ClassDB::bind_method(D_METHOD("place", "point"), &PlanetCharacter::place);
	ClassDB::bind_method(D_METHOD("step", "move", "yaw", "buttons", "delta"), &PlanetCharacter::step, DEFVAL(1.0 / PlanetNet::TICK_HZ));
	ClassDB::bind_method(D_METHOD("get_position"), &PlanetCharacter::get_position);
	ClassDB::bind_method(D_METHOD("get_velocity"), &PlanetCharacter::get_velocity);
	ClassDB::bind_method(D_METHOD("get_rotation"), &PlanetCharacter::get_rotation);
	ClassDB::bind_method(D_METHOD("get_reference"), &PlanetCharacter::get_reference);
	ClassDB::bind_method(D_METHOD("get_mode"), &PlanetCharacter::get_mode);
	ClassDB::bind_method(D_METHOD("get_normal"), &PlanetCharacter::get_normal);
	ClassDB::bind_method(D_METHOD("get_stamina"), &PlanetCharacter::get_stamina);
	ClassDB::bind_method(D_METHOD("set_stamina", "stamina"), &PlanetCharacter::set_stamina);
	ClassDB::bind_method(D_METHOD("get_stamina_max"), &PlanetCharacter::get_stamina_max);
	ClassDB::bind_method(D_METHOD("set_stamina_max", "max"), &PlanetCharacter::set_stamina_max);
	ClassDB::bind_method(D_METHOD("is_exhausted"), &PlanetCharacter::is_exhausted);
	ClassDB::bind_method(D_METHOD("get_action"), &PlanetCharacter::get_action);
	ClassDB::bind_method(D_METHOD("get_action_ticks"), &PlanetCharacter::get_action_ticks);
	ClassDB::bind_method(D_METHOD("is_invulnerable"), &PlanetCharacter::is_invulnerable);
	ClassDB::bind_method(D_METHOD("is_hitting"), &PlanetCharacter::is_hitting);
	ClassDB::bind_method(D_METHOD("add_body", "feet", "radius"), &PlanetCharacter::add_body);
	ClassDB::bind_method(D_METHOD("clear_bodies"), &PlanetCharacter::clear_bodies);
	ClassDB::bind_method(D_METHOD("swing_reaches", "feet", "radius"), &PlanetCharacter::swing_reaches);
	ClassDB::bind_method(D_METHOD("in_sight", "from", "to", "slack"), &PlanetCharacter::in_sight, DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("can_cast_at", "point"), &PlanetCharacter::can_cast_at);
	ClassDB::bind_method(D_METHOD("guards", "from"), &PlanetCharacter::guards);
	ClassDB::bind_method(D_METHOD("recoil", "push", "blocked"), &PlanetCharacter::recoil);
	ClassDB::bind_method(D_METHOD("react", "push", "move"), &PlanetCharacter::react);
	ClassDB::bind_method(D_METHOD("take_hit", "attack", "away"), &PlanetCharacter::take_hit);
	ClassDB::bind_method(D_METHOD("set_ability_input", "abilities", "aim"), &PlanetCharacter::set_ability_input);
	ClassDB::bind_method(D_METHOD("get_combat"), &PlanetCharacter::get_combat);
	ClassDB::bind_method(D_METHOD("get_focus_max"), &PlanetCharacter::get_focus_max);
	ClassDB::bind_method(D_METHOD("set_focus", "focus"), &PlanetCharacter::set_focus);
	ClassDB::bind_method(D_METHOD("set_loadout", "moves"), &PlanetCharacter::set_loadout);
	ClassDB::bind_method(D_METHOD("clear_cooldowns"), &PlanetCharacter::clear_cooldowns);
	ClassDB::bind_method(D_METHOD("get_poise"), &PlanetCharacter::get_poise);
	ClassDB::bind_method(D_METHOD("receive", "attacker"), &PlanetCharacter::receive);
	ClassDB::bind_method(D_METHOD("is_crouching"), &PlanetCharacter::is_crouching);
	ClassDB::bind_method(D_METHOD("set_dead", "dead"), &PlanetCharacter::set_dead);
	ClassDB::bind_method(D_METHOD("set_no_climb", "no"), &PlanetCharacter::set_no_climb);
	ClassDB::bind_method(D_METHOD("get_no_climb"), &PlanetCharacter::get_no_climb);
	ClassDB::bind_method(D_METHOD("is_dead"), &PlanetCharacter::is_dead);
	ClassDB::bind_method(D_METHOD("get_poise_max"), &PlanetCharacter::get_poise_max);
	ClassDB::bind_static_method("PlanetCharacter", D_METHOD("get_move_info", "id"), &PlanetCharacter::get_move_info);
	ClassDB::bind_static_method("PlanetCharacter", D_METHOD("set_ocean_waves", "table"), &PlanetCharacter::set_ocean_waves);
	ClassDB::bind_static_method("PlanetCharacter", D_METHOD("has_ocean_waves"), &PlanetCharacter::has_ocean_waves);
	ClassDB::bind_static_method("PlanetCharacter", D_METHOD("get_wave_height", "rest", "rough", "depth", "seconds"), &PlanetCharacter::get_wave_height);
	ClassDB::bind_method(D_METHOD("set_water", "on"), &PlanetCharacter::set_water);
	ClassDB::bind_method(D_METHOD("get_water"), &PlanetCharacter::get_water);
	ClassDB::bind_method(D_METHOD("set_tick", "tick"), &PlanetCharacter::set_tick);
	ClassDB::bind_method(D_METHOD("get_tick"), &PlanetCharacter::get_tick);
	ClassDB::bind_method(D_METHOD("set_sky_shift", "offset", "from_tick", "before"), &PlanetCharacter::set_sky_shift);
	ClassDB::bind_method(D_METHOD("set_sea", "rough"), &PlanetCharacter::set_sea);
	ClassDB::bind_method(D_METHOD("get_sea"), &PlanetCharacter::get_sea);
	ClassDB::bind_method(D_METHOD("water_over", "point"), &PlanetCharacter::water_over);
	ClassDB::bind_method(D_METHOD("water_column", "point"), &PlanetCharacter::water_column);
	ClassDB::bind_method(D_METHOD("get_float_depth"), &PlanetCharacter::get_float_depth);
	ClassDB::bind_static_method("PlanetCharacter", D_METHOD("get_gun_info", "weapon"), &PlanetCharacter::get_gun_info);
	ClassDB::bind_static_method("PlanetCharacter", D_METHOD("get_move_count"), &PlanetCharacter::get_move_count);
	ClassDB::bind_static_method("PlanetCharacter", D_METHOD("get_move_table_hash"), &PlanetCharacter::get_move_table_hash);

	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "field", PROPERTY_HINT_RESOURCE_TYPE, "PlanetField3D"), "set_field", "get_field");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "planet_radius", PROPERTY_HINT_NONE, "suffix:m"), "set_planet_radius", "get_planet_radius");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "walk_speed", PROPERTY_HINT_NONE, "suffix:m/s"), "set_walk_speed", "get_walk_speed");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "sprint_speed", PROPERTY_HINT_NONE, "suffix:m/s"), "set_sprint_speed", "get_sprint_speed");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "climb_speed", PROPERTY_HINT_NONE, "suffix:m/s"), "set_climb_speed", "get_climb_speed");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "jump_speed", PROPERTY_HINT_NONE, "suffix:m/s"), "set_jump_speed", "get_jump_speed");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "gravity", PROPERTY_HINT_NONE, "suffix:m/s²"), "set_gravity", "get_gravity");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "can_climb"), "set_can_climb", "get_can_climb");
	ADD_PROPERTY(PropertyInfo(Variant::RID, "physics_space"), "set_physics_space", "get_physics_space");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "collision_mask", PROPERTY_HINT_LAYERS_3D_PHYSICS), "set_collision_mask", "get_collision_mask");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "use_terrain"), "set_use_terrain", "get_use_terrain");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "gravity_centre"), "set_gravity_centre", "get_gravity_centre");
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "uniform_down"), "set_uniform_down", "get_uniform_down");
}
