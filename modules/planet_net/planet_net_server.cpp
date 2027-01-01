/**************************************************************************/
/*  planet_net_server.cpp                                                 */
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

#include "planet_net_server.h"

#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/object/class_db.h"
#include "core/math/geometry_3d.h"
#include "core/os/os.h"

using namespace PlanetNet;

Error PlanetNetServer::listen(int p_port, int p_max_clients) {
	ERR_FAIL_COND_V_MSG(link.is_open(), ERR_ALREADY_IN_USE, "Already listening; stop() first.");
	_configure_regions();
	return link.listen(p_port, p_max_clients);
}

// Closes the host. The world stays: connected players are recorded under their keys and leave it,
// everything else remains, so a script can save_world() after stopping.
void PlanetNetServer::stop() {
	for (KeyValue<int, Client> &C : clients) {
		_release_client(C.value);
	}
	clients.clear();
	link.close();
	tick = 0;
	snapshot_seq = 0;
	accumulator = 0.0;
}

void PlanetNetServer::_release_client(Client &r_client) {
	if (r_client.entity == 0) {
		return;
	}
	const Entity *e = entities.getptr(r_client.entity);
	if (!r_client.player_key.is_empty()) {
		PlayerRecord *rec = players.getptr(r_client.player_key);
		if (rec != nullptr) {
			if (e != nullptr) {
				rec->state = e->state;
			}
			rec->online = false;
		}
	}
	destroy_entity(int64_t(r_client.entity));
	r_client.entity = 0;
}

void PlanetNetServer::set_link_conditions(double p_latency_ms, double p_jitter_ms, double p_loss) {
	link.conditions.latency_ms = p_latency_ms;
	link.conditions.jitter_ms = p_jitter_ms;
	link.conditions.loss = p_loss;
}

void PlanetNetServer::set_server_id(int p_id) {
	ERR_FAIL_COND_MSG(p_id < 1 || p_id > 0xffff, "Server id must be in [1, 65535].");
	server_id = uint16_t(p_id);
}

void PlanetNetServer::set_spawn_direction(const Vector3 &p_direction) {
	ERR_FAIL_COND_MSG(p_direction.length_squared() < 1e-12, "Spawn direction must not be zero.");
	spawn_direction = p_direction.normalized();
}

void PlanetNetServer::set_planet_radius(double p_radius) {
	planet_radius = p_radius;
	walker.radius = p_radius;
	_configure_regions();
}

void PlanetNetServer::set_region_size(double p_size) {
	region_size = p_size;
	_configure_regions();
}

void PlanetNetServer::_configure_regions() {
	ERR_FAIL_COND_MSG(!clients.is_empty(), "Regions cannot change while clients are connected: they have been told the layout.");
	regions.configure(planet_radius, region_size);
	region_index.clear();
	for (KeyValue<uint64_t, Entity> &E : entities) {
		E.value.indexed = false;
		_index(E.key, E.value);
	}
}

void PlanetNetServer::_index(uint64_t p_id, Entity &r_entity) {
	r_entity.region = regions.key_of(r_entity.state.position);
	region_index[r_entity.region].push_back(p_id);
	r_entity.indexed = true;
}

void PlanetNetServer::_unindex(uint64_t p_id, Entity &r_entity) {
	if (!r_entity.indexed) {
		return;
	}
	LocalVector<uint64_t> *ids = region_index.getptr(r_entity.region);
	if (ids != nullptr) {
		const int64_t at = ids->find(p_id);
		if (at >= 0) {
			ids->remove_at_unordered(uint32_t(at));
		}
		if (ids->is_empty()) {
			region_index.erase(r_entity.region);
		}
	}
	r_entity.indexed = false;
}

int64_t PlanetNetServer::create_entity(int p_type, const Vector3 &p_position) {
	return int64_t(_create_with_id((uint64_t(server_id) << ENTITY_SERVER_SHIFT) | next_entity++, p_type, p_position));
}

int64_t PlanetNetServer::expect_player(const String &p_key, const Vector3 &p_position, bool p_noclip) {
	ERR_FAIL_COND_V(p_key.is_empty(), 0);
	const uint64_t already = _awaiting(p_key);
	if (already != 0) {
		destroy_entity(int64_t(already));
	}
	const int64_t id = create_entity(ENTITY_TYPE_PLAYER, p_position);
	Entity *e = entities.getptr(uint64_t(id));
	ERR_FAIL_NULL_V(e, 0);
	e->await_key = p_key;
	e->persistent = false;
	e->team = TEAM_PLAYERS;
	e->health_max = player_health;
	e->health = player_health;
	if (p_noclip) {
		set_entity_noclip(id, true);
	}
	return id;
}

int64_t PlanetNetServer::create_npc(int p_type, const Vector3 &p_position) {
	const int64_t id = create_entity(p_type, p_position);
	Entity *e = entities.getptr(uint64_t(id));
	ERR_FAIL_NULL_V(e, 0);
	e->npc = true;
	e->persistent = false;
	e->team = TEAM_ENEMIES;
	WalkerState s = walker.place(walker_state(*e), p_position);
	s.flags |= FLAG_NO_CLIMB; // an NPC does not climb (docs/COMBAT.md, "The bandit")
	store_walker_state(*e, s);
	return id;
}

void PlanetNetServer::set_entity_input(int64_t p_id, const Vector2 &p_move, float p_yaw, int p_buttons, int p_abilities, const Vector3 &p_aim) {
	Entity *e = entities.getptr(uint64_t(p_id));
	ERR_FAIL_NULL(e);
	e->npc_input.move = Vector2(float(p_move.x), float(p_move.y));
	e->npc_input.yaw = p_yaw;
	e->npc_input.buttons = uint16_t(p_buttons);
	e->npc_input.abilities = uint8_t(p_abilities & 63);
	e->npc_input.aim = p_aim;
}

Dictionary PlanetNetServer::get_entity_walker(int64_t p_id) const {
	const Entity *e = entities.getptr(uint64_t(p_id));
	if (e == nullptr || !has_walker(*e)) {
		return Dictionary();
	}
	const WalkerState s = walker_state(*e);
	Dictionary d = combat_of(s);
	d["position"] = s.position;
	d["velocity"] = s.velocity;
	d["rotation"] = s.rotation;
	d["up"] = walker.up_at(s.position);
	d["reference"] = Walker::transport(s.reference, walker.up_at(s.position));
	d["mode"] = int(s.mode);
	d["action"] = int(s.action);
	d["action_ticks"] = int(s.action_ticks);
	d["stamina"] = int(s.stamina);
	d["health"] = int(e->health);
	d["health_max"] = int(e->health_max);
	d["dead"] = s.action == ACTION_DEATH;
	d["no_climb"] = (s.flags & FLAG_NO_CLIMB) != 0;
	d["noclip"] = (s.flags & FLAG_NOCLIP) != 0;
	d["crouch"] = (s.flags & FLAG_CROUCH) != 0;
	return d;
}

uint64_t PlanetNetServer::_create_with_id(uint64_t p_id, int p_type, const Vector3 &p_position) {
	ERR_FAIL_COND_V_MSG(entities.has(p_id), 0, "Entity id already in use.");
	if ((p_id >> ENTITY_SERVER_SHIFT) == server_id) {
		next_entity = MAX(next_entity, (p_id & ((uint64_t(1) << ENTITY_SERVER_SHIFT) - 1)) + 1);
	}
	Entity e;
	e.state.id = p_id;
	e.state.type = uint16_t(p_type);
	e.state.position = p_position;
	for (int i = 0; i < HISTORY_TICKS; ++i) {
		e.history[i] = p_position;
		e.history_tick[i] = tick;
		e.history_rotation[i] = e.state.rotation;
	}
	const uint64_t id = e.state.id;
	entities.insert(id, e);
	_index(id, entities[id]);
	return id;
}

void PlanetNetServer::destroy_entity(int64_t p_id) {
	Entity *e = entities.getptr(uint64_t(p_id));
	if (e == nullptr) {
		return;
	}
	_unindex(uint64_t(p_id), *e);
	entities.erase(uint64_t(p_id));
}

PackedInt64Array PlanetNetServer::get_entity_ids() const {
	PackedInt64Array ids;
	for (const KeyValue<uint64_t, Entity> &E : entities) {
		ids.push_back(int64_t(E.key));
	}
	return ids;
}

Vector3 PlanetNetServer::get_entity_position(int64_t p_id) const {
	const Entity *e = entities.getptr(uint64_t(p_id));
	return e != nullptr ? e->state.position : Vector3();
}

void PlanetNetServer::set_entity_position(int64_t p_id, const Vector3 &p_position) {
	Entity *e = entities.getptr(uint64_t(p_id));
	ERR_FAIL_NULL(e);
	e->state.position = p_position;
	if (e->walk.deck != 0) {
		e->walk.deck = 0; // put somewhere else than where it stood
		e->walk.flags &= ~FLAG_HELM;
		e->walk.reference = Vector3();
	}
}

void PlanetNetServer::set_entity_state(int64_t p_id, const Vector3 &p_position, const Quaternion &p_rotation, const Vector3 &p_velocity) {
	Entity *e = entities.getptr(uint64_t(p_id));
	ERR_FAIL_NULL(e);
	e->state.position = p_position;
	e->state.rotation = p_rotation;
	e->state.velocity = p_velocity;
}

Vector3 PlanetNetServer::get_entity_position_at(int64_t p_id, double p_tick) const {
	const Entity *e = entities.getptr(uint64_t(p_id));
	if (e == nullptr) {
		return Vector3();
	}
	const double t0 = Math::floor(p_tick);
	if (t0 < 0.0 || t0 + 1.0 > double(tick) || double(tick) - t0 >= HISTORY_TICKS) {
		return e->state.position;
	}
	const uint32_t a = uint32_t(t0);
	const uint32_t b = a + 1;
	const int ia = int(a % HISTORY_TICKS);
	const int ib = int(b % HISTORY_TICKS);
	if (e->history_tick[ia] != a || e->history_tick[ib] != b) {
		return e->state.position;
	}
	return e->history[ia].lerp(e->history[ib], p_tick - t0);
}

Quaternion PlanetNetServer::_told_at(const Entity &p_entity, double p_tick) const {
	const double t0 = Math::floor(p_tick);
	if (t0 < 0.0 || t0 > double(tick) || double(tick) - t0 >= HISTORY_TICKS) {
		return p_entity.state.rotation;
	}
	const auto told = [&](double p_at) {
		const int i = int(uint32_t(p_at) % HISTORY_TICKS);
		return p_entity.history_tick[i] == uint32_t(p_at) ? p_entity.history_rotation[i] : p_entity.state.rotation;
	};
	return t0 + 1.0 > double(tick) ? told(t0) : told(t0).slerp(told(t0 + 1.0), p_tick - t0);
}

Quaternion PlanetNetServer::get_entity_rotation_at(int64_t p_id, double p_tick) const {
	const Entity *e = entities.getptr(uint64_t(p_id));
	return e != nullptr ? _told_at(*e, p_tick) : Quaternion();
}

Quaternion PlanetNetServer::_turned_at(const Entity &p_entity, double p_tick) const {
	const double t0 = Math::floor(p_tick);
	if (turn_rate <= 0.0 || t0 < 0.0 || t0 > double(tick) || double(tick) - t0 >= HISTORY_TICKS) {
		return _told_at(p_entity, p_tick);
	}
	// Eased toward it a tick at a time, as that game has done, from as long before as still tells.
	const double back = MIN(Math::ceil(4.0 * TICK_HZ / turn_rate), HISTORY_TICKS - 2.0 - (double(tick) - t0));
	const double part = 1.0 - Math::exp(-turn_rate / TICK_HZ);
	Quaternion out = _told_at(p_entity, p_tick - MAX(back, 0.0));
	for (double k = back - 1.0; k >= 0.0; k -= 1.0) {
		out = out.slerp(_told_at(p_entity, p_tick - k), part);
	}
	return out;
}

PackedFloat64Array PlanetNetServer::_zones_at(uint64_t p_id, double p_tick) const {
	if (!zone_source.is_valid()) {
		return PackedFloat64Array();
	}
	const PackedFloat64Array zones = zone_source.call(int64_t(p_id), p_tick);
	ERR_FAIL_COND_V(zones.size() % Walker::ZONE_SIZE != 0, PackedFloat64Array());
	return zones;
}

Array PlanetNetServer::get_entity_zones_at(int64_t p_id, double p_tick) const {
	Array out;
	const Entity *e = entities.getptr(uint64_t(p_id));
	if (e == nullptr) {
		return out;
	}
	const Vector3 feet = get_entity_position_at(p_id, p_tick);
	const Basis turned(_turned_at(*e, p_tick));
	const PackedFloat64Array zones = _zones_at(uint64_t(p_id), p_tick);
	const double *z = zones.ptr();
	for (int64_t i = 0; i < zones.size(); i += Walker::ZONE_SIZE) {
		Array one;
		one.push_back(feet + turned.xform(Vector3(z[i], z[i + 1], z[i + 2])));
		one.push_back(feet + turned.xform(Vector3(z[i + 3], z[i + 4], z[i + 5])));
		one.push_back(z[i + 6]);
		one.push_back(int(z[i + 7]));
		one.push_back(turned.xform(Vector3(z[i + 8], z[i + 9], z[i + 10])));
		out.push_back(one);
	}
	return out;
}

// Aboard something, a target is where it stood on that at the tick asked for -- on the vessel as it is now: the vessel
// is not in the attacker's past, its client predicts it (planet-demo docs/SHIPS.md, "Lag compensation").
Vector3 PlanetNetServer::_target_at(uint64_t p_id, double p_tick, uint64_t &r_deck, Vector3 &r_berth) const {
	r_deck = 0;
	r_berth = Vector3();
	const Entity *e = entities.getptr(p_id);
	if (e == nullptr) {
		return Vector3();
	}
	uint64_t deck = e->walk.deck;
	Vector3 berth = e->walk.berth;
	const double t0 = Math::floor(p_tick);
	if (t0 >= 0.0 && t0 + 1.0 <= double(tick) && double(tick) - t0 < HISTORY_TICKS) {
		const int ia = int(uint32_t(t0) % HISTORY_TICKS);
		const int ib = int((uint32_t(t0) + 1) % HISTORY_TICKS);
		if (e->history_tick[ia] == uint32_t(t0) && e->history_tick[ib] == uint32_t(t0) + 1) {
			if (e->history_deck[ia] != e->history_deck[ib] || e->history_deck[ia] == 0) {
				return get_entity_position_at(int64_t(p_id), p_tick);
			}
			deck = e->history_deck[ia];
			berth = e->history_berth[ia].lerp(e->history_berth[ib], p_tick - t0);
		}
	}
	const Entity *d = deck != 0 ? entities.getptr(deck) : nullptr;
	const FloatShape *shape = d != nullptr ? float_types.getptr(int(d->state.type)) : nullptr;
	if (shape == nullptr) {
		return get_entity_position_at(int64_t(p_id), p_tick);
	}
	r_deck = deck;
	r_berth = berth;
	return shape->deck_xf(d->state.position, d->state.rotation).xform(berth);
}

int PlanetNetServer::get_entity_owner(int64_t p_id) const {
	const Entity *e = entities.getptr(uint64_t(p_id));
	return e != nullptr ? e->owner_peer : 0;
}

int64_t PlanetNetServer::get_client_entity(int p_peer) const {
	const Client *c = clients.getptr(p_peer);
	return c != nullptr ? int64_t(c->entity) : 0;
}

PackedInt32Array PlanetNetServer::get_client_peers() const {
	PackedInt32Array peers;
	for (const KeyValue<int, Client> &E : clients) {
		peers.push_back(E.key);
	}
	return peers;
}

PackedInt64Array PlanetNetServer::get_client_view(int p_peer) const {
	PackedInt64Array ids;
	const Client *c = clients.getptr(p_peer);
	if (c != nullptr) {
		for (const KeyValue<uint64_t, View> &V : c->views) {
			if (!V.value.removing) {
				ids.push_back(int64_t(V.key));
			}
		}
	}
	return ids;
}

void PlanetNetServer::set_entity_health(int64_t p_id, int p_health_max) {
	Entity *e = entities.getptr(uint64_t(p_id));
	ERR_FAIL_NULL(e);
	e->health_max = MAX(p_health_max, 0);
	e->health = e->health_max;
}

void PlanetNetServer::_resolve_swings() {
	for (KeyValue<uint64_t, Entity> &T : entities) {
		Entity &t = T.value;
		// Reactions run out; health comes back after a rest.
		if (t.react > 0 && --t.react == 0) {
			t.state.pose = 0;
		}
		// An NPC keeps its wounds, as offline play's bandits do: healing every 5 s without a blow, a bandit
		// fought online was back to full whenever the fight paused. An animal keeps them too.
		if (t.health_max > 0 && t.health < t.health_max && tick - t.hurt_tick > uint32_t(HEALTH_REST_TICKS) && !t.npc && !t.mirror && !bodied_types.has(int(t.state.type))) {
			t.health = t.health_max;
			_send_health(t);
		}
	}
	// Every walker's move: the players', judged where each saw its targets; the enemies', which see the
	// server's present, judged there.
	LocalVector<uint64_t> attackers;
	LocalVector<uint32_t> views;
	for (KeyValue<int, Client> &C : clients) {
		if (C.value.entity != 0 && entities.has(C.value.entity)) {
			attackers.push_back(C.value.entity);
			views.push_back(C.value.view_tick != 0 ? C.value.view_tick : tick);
		}
	}
	for (const KeyValue<uint64_t, Entity> &E : entities) {
		if (E.value.npc && !E.value.mirror) {
			attackers.push_back(E.key);
			views.push_back(tick);
		}
	}
	for (uint32_t k = 0; k < attackers.size(); ++k) {
		const uint64_t attacker = attackers[k];
		Entity *a = entities.getptr(attacker);
		if (a == nullptr) {
			continue;
		}
		const Move &m = moves().get(a->walk.action);
		const uint32_t start = tick - a->walk.action_ticks;
		if (m.shape == SHAPE_AREA && a->cast_start != start) {
			// An aimed move begun: everyone who sees the caster is told where it lands, to draw it. (A shot is told
			// once judged, with where it stopped: _resolve_shot.)
			a->cast_start = start;
			_send_cast(attacker, *a, start);
		}
		if (!walker.hitting(a->walk)) {
			continue;
		}
		// Where the others were on this player's screen when it swung: its view, at most max_rewind_ticks back.
		const uint32_t view = views[k];
		const uint32_t most = uint32_t(max_rewind_ticks);
		const double at = double(MAX(view, tick > most ? tick - most : 0u));
		if (m.shape == SHAPE_SHOT) {
			// A shot: once, along its path (planet-demo docs/SHOOTER.md).
			if (a->swing_start != start) {
				a->swing_start = start;
				_resolve_shot(attacker, *a, at);
			}
			continue;
		}
		if (a->swing_start != start) {
			a->swing_start = start;
			a->swing_hits.clear();
		}
		const WalkerState swing = walker_state(*a);
		_gather_decks(a->state, attacker);
		for (KeyValue<uint64_t, Entity> &T : entities) {
			Entity &t = T.value;
			if (T.key == attacker || t.health_max <= 0) {
				continue;
			}
			// Players strike each other only with player_hits; otherwise blows land only across sides.
			const bool both_players = t.state.type == ENTITY_TYPE_PLAYER && a->state.type == ENTITY_TYPE_PLAYER;
			if (both_players ? !player_hits : (a->team != 0 && a->team == t.team)) {
				continue;
			}
			if (a->swing_hits.has(T.key)) {
				continue;
			}
			// Far off now is far off then too (the rewind is under a second): skip the history.
			const Vector3 centre = m.shape == SHAPE_AREA ? a->walk.aim : a->state.position;
			const BodyShape shape = _body_of(t.state);
			const double near = MAX(m.reach, m.radius) + 6.0 + (shape.is_there() ? shape.reach() : 0.0);
			if (t.state.position.distance_squared_to(centre) > near * near) {
				continue;
			}
			uint64_t on = 0;
			Vector3 berth;
			Vector3 then = _target_at(T.key, at, on, berth);
			const PackedFloat64Array zones = shape.is_there() ? _zones_at(T.key, at) : PackedFloat64Array();
			if (!zones.is_empty()) {
				// Whichever of its zones it reaches, nearest first: each from the ground under it, those over its head left out.
				const Basis turned(_turned_at(t, at));
				const Vector3 up = walker.up_at(then);
				const double *z = zones.ptr();
				double nearest = 1e300;
				Vector3 there;
				for (int64_t i = 0; i < zones.size(); i += Walker::ZONE_SIZE) {
					const Vector3 a = then + turned.xform(Vector3(z[i], z[i + 1], z[i + 2]));
					const Vector3 b = then + turned.xform(Vector3(z[i + 3], z[i + 4], z[i + 5]));
					const double thick = z[i + 6];
					const Vector3 middle = centre + up * walker.body_middle;
					const Vector3 along = Walker::nearest_along((a + b) * 0.5, (b - a) * 0.5, middle);
					const Vector3 p = Walker::nearest_along(along, turned.xform(Vector3(z[i + 8], z[i + 9], z[i + 10])), middle); // (of a box)
					const double high = (p - centre).dot(up);
					if (high - thick > SWING_UP) {
						continue;
					}
					const Vector3 under = p - up * (p - then).dot(up);
					const double off = (under - centre).length() - thick;
					if (off < nearest && walker.swing_reaches_aboard(swing, on, berth, under, thick)) {
						nearest = off;
						there = under;
					}
				}
				if (nearest == 1e300) {
					continue;
				}
				then = there;
			} else {
				if (shape.is_there()) {
					// Of an animal, the part of it nearest where the blow is.
					const Vector3 facing = BodyShape::facing(t.state.rotation, walker.up_at(then));
					then = Walker::nearest_along(then + facing * shape.middle, facing * shape.half, centre);
				}
				if (!walker.swing_reaches_aboard(swing, on, berth, then, shape.is_there() ? shape.radius : TARGET_RADIUS)) {
					continue;
				}
			}
			a->swing_hits.push_back(T.key);
			if (t.mirror) {
				// Another server's: its owner judges the blow, told by the scripts over the mesh.
				emit_signal(SNAME("mirror_struck"), int64_t(attacker), int64_t(T.key), then, PackedInt32Array());
				continue;
			}
			_strike(attacker, walker_state(*a), T.key, t, then);
		}
	}
}

void PlanetNetServer::send_message(int p_peer, int p_channel, const String &p_text) {
	const Client *c = clients.getptr(p_peer);
	if (c == nullptr || !c->welcomed) {
		return;
	}
	Writer w;
	w.u8(MSG_MESSAGE);
	w.u8(uint8_t(CLAMP(p_channel, 0, 255)));
	w.text(p_text);
	link.send(p_peer, CHANNEL_CONTROL, w.data(), true);
}

void PlanetNetServer::send_data(int p_peer, int p_kind, const PackedByteArray &p_bytes) {
	const Client *c = clients.getptr(p_peer);
	ERR_FAIL_COND_MSG(uint32_t(p_bytes.size()) > MAX_DATA, "PlanetNetServer.send_data: more than MAX_DATA bytes.");
	if (c == nullptr || !c->welcomed) {
		return;
	}
	Writer w;
	w.u8(MSG_DATA);
	w.u8(uint8_t(CLAMP(p_kind, 0, 255)));
	w.u32(uint32_t(p_bytes.size()));
	w.raw(p_bytes.ptr(), uint32_t(p_bytes.size()));
	link.send(p_peer, CHANNEL_WORLD, w.data(), true);
}

void PlanetNetServer::broadcast_message(int p_channel, const String &p_text) {
	for (KeyValue<int, Client> &C : clients) {
		send_message(C.key, p_channel, p_text);
	}
}

int PlanetNetServer::get_entity_peer(int64_t p_id) const {
	const Entity *e = entities.getptr(uint64_t(p_id));
	return e != nullptr ? int(e->owner_peer) : 0;
}

void PlanetNetServer::_send_health(const Entity &p_entity) {
	// To the player it is, only: its own health, when it changes (not in every snapshot, where four bytes
	// more starved a budget-limited client's farthest entities).
	if (p_entity.owner_peer == 0 || p_entity.state.type != ENTITY_TYPE_PLAYER) {
		return;
	}
	Writer w;
	w.u8(MSG_HEALTH);
	w.u16(uint16_t(MAX(0, p_entity.health)));
	w.u16(uint16_t(MAX(0, p_entity.health_max)));
	link.send(p_entity.owner_peer, CHANNEL_CONTROL, w.data(), true);
}

void PlanetNetServer::_send_cast(uint64_t p_caster, const Entity &p_entity, uint32_t p_start, const Vector3 *p_end, float p_speed, const Vector3 &p_way) {
	const Vector3 end = p_end != nullptr ? *p_end : p_entity.walk.aim;
	Writer w;
	w.u8(MSG_CAST);
	w.u64(p_caster);
	w.u8(p_entity.walk.action);
	w.f64(p_entity.walk.aim.x);
	w.f64(p_entity.walk.aim.y);
	w.f64(p_entity.walk.aim.z);
	w.u32(p_start);
	w.f64(end.x);
	w.f64(end.y);
	w.f64(end.z);
	w.f32(p_speed);
	w.f32(float(p_way.x));
	w.f32(float(p_way.y));
	w.f32(float(p_way.z));
	for (KeyValue<int, Client> &C : clients) {
		const Client &c = C.value;
		const View *seen = c.views.getptr(p_caster);
		if (c.welcomed && (c.entity == p_caster || (seen != nullptr && !seen->removing))) {
			link.send(C.key, CHANNEL_CONTROL, w.data(), true);
		}
	}
	Dictionary cast;
	cast["caster"] = int64_t(p_caster);
	cast["move"] = int(p_entity.walk.action);
	cast["aim"] = p_entity.walk.aim;
	cast["tick"] = int(p_start);
	cast["end"] = end;
	cast["speed"] = p_speed;
	cast["way"] = p_way;
	emit_signal(SNAME("cast"), cast);
}

// A shot from `r_attacker` (the move it is in), on the tick it is fired: the line from its muzzle through the point it was
// aimed at, straight as its shooter sees it, turned by its spread. Each thing is judged where that line meets it as it is
// drawn (Walker::Line). Its first Gun::instant metres are judged now, each body where the shooter saw it (`p_at`, as a
// swing's); the rest, if nothing met it, flies as a bullet (_fly_bullets).
void PlanetNetServer::_resolve_shot(uint64_t p_attacker, Entity &r_attacker, double p_at) {
	const WalkerState shooter = walker_state(r_attacker);
	const Move &m = moves().get(shooter.action);
	_gather_decks(r_attacker.state, p_attacker);
	// And whatever ship it is aimed at, for how that is drawn.
	for (const uint64_t id : deck_ids) {
		const Entity *d = entities.getptr(id);
		const FloatShape *shape = d != nullptr ? float_types.getptr(int(d->state.type)) : nullptr;
		if (shape != nullptr && shape->ship && walker.deck_of(id) == nullptr && d->state.position.distance_to(shooter.aim) < shape->reach + Walker::ON_SHIP) {
			_push_deck(id, *d, *shape, 0);
		}
	}
	const Vector3 from = walker.muzzle(shooter);
	// Spread by how settled the aim was (Gun::spread_*), drawn here from the server's own numbers: a client
	// predicts everything else of a shot, never this, so it cannot aim to cancel it.
	const Gun &gun = moves().gun(shooter.weapon);
	const double settled = CLAMP(double(shooter.shot_settle) / MAX(1.0, 2.0 * double(gun.settle_ticks)), 0.0, 1.0);
	const double spread = (gun.spread_max + (gun.spread_min - gun.spread_max) * settled) * shot_spread;
	Vector3 way = walker.shot_way(from, shooter.aim, shooter.deck);
	if (way == Vector3()) {
		way = -walker.up_at(from);
	}
	if (spread > 0.0) {
		Vector3 e1 = way.cross(walker.up_at(from));
		if (e1.length_squared() < 1e-12) {
			e1 = way.cross(Vector3(1, 0, 0));
		}
		e1.normalize();
		const Vector3 e2 = e1.cross(way).normalized();
		const double r = spread * Math::sqrt(_shot_random());
		const double a = Math::TAU * _shot_random();
		way = (way + e1 * (r * Math::cos(a)) + e2 * (r * Math::sin(a))).normalized();
	}
	const Bend bend = walker.bend_at(from);
	Walker::Line line;
	Walker::line_along(bend, from, way, m.range, line);
	const double chord = m.range / double(line.ground.size() - 1);
	// Cut where the game puts something in its way (a tree, a boulder): it goes no further.
	int64_t obstacle = -1;
	Vector3 obstacle_point;
	_shot_obstacle(line, obstacle, obstacle_point);
	// Split where its instant part ends.
	const uint32_t whole = uint32_t(gun.instant / chord);
	const bool flies = gun.speed > 0.0 && gun.instant < m.range && whole + 1 < line.ground.size();
	Walker::Line near = line;
	Bullet b;
	if (flies) {
		const double part = gun.instant / chord - double(whole);
		auto split = [&](const LocalVector<Vector3> &p_all, LocalVector<Vector3> &r_near, LocalVector<Vector3> &r_rest) {
			const Vector3 cut = p_all[whole].lerp(p_all[whole + 1], part);
			r_near.resize(whole + 1);
			r_near.push_back(cut);
			r_rest.push_back(cut);
			for (uint32_t k = whole + 1; k < p_all.size(); ++k) {
				r_rest.push_back(p_all[k]);
			}
		};
		split(line.ground, near.ground, b.line.ground);
		split(line.air, near.air, b.line.air);
		for (uint32_t k = 0; k < b.line.ground.size(); ++k) {
			b.along.push_back(k == 0 ? 0.0 : (double(k) - part) * chord);
		}
	}
	const uint32_t start = tick - shooter.action_ticks;
	r_attacker.cast_start = start;
	ShotMeet meet;
	if (_shot_meets(near, bend, nullptr, shooter.deck, p_attacker, r_attacker.state.type, r_attacker.team, m.range, p_at, meet) || !flies) {
		const Vector3 end = meet.met ? meet.point : near.ground[near.ground.size() - 1];
		_send_cast(p_attacker, r_attacker, start, &end, 0.0f, way);
		_shot_done(p_attacker, shooter, start, from, meet, end, false, obstacle, obstacle_point);
		return;
	}
	// In flight from where its instant part ended: everyone who sees the shooter is told, with its speed.
	b.shooter = p_attacker;
	b.attack = shooter;
	b.type = r_attacker.state.type;
	b.team = r_attacker.team;
	b.start = start;
	b.from = from;
	b.speed = gun.speed;
	b.aboard = shooter.deck;
	b.bend = bend;
	b.obstacle = obstacle;
	b.obstacle_point = obstacle_point;
	_send_cast(p_attacker, r_attacker, start, &b.line.ground[0], float(gun.speed), way);
	bullets.push_back(b);
}

// The game's obstacles along a shot's path (shot_obstacles): the path cut at the first, its id and point; false for
// none (the path untouched).
bool PlanetNetServer::_shot_obstacle(Walker::Line &r_line, int64_t &r_id, Vector3 &r_point) {
	LocalVector<Vector3> &r_path = r_line.ground;
	r_id = -1;
	if (!shot_obstacles.is_valid() || r_path.size() < 2) {
		return false;
	}
	PackedVector3Array packed;
	packed.resize(int(r_path.size()));
	for (uint32_t k = 0; k < r_path.size(); ++k) {
		packed.set(int(k), r_path[k]);
	}
	const Variant got = shot_obstacles.call(packed);
	if (got.get_type() != Variant::DICTIONARY) {
		return false;
	}
	const Dictionary d = got;
	if (!d.has("point") || !d.has("id")) {
		return false;
	}
	const Vector3 point = d["point"];
	// The chord it is in: the one nearest the point.
	uint32_t best = 0;
	double best_d = 1e300;
	double best_t = 0.0;
	for (uint32_t k = 0; k + 1 < r_path.size(); ++k) {
		const Vector3 a = r_path[k];
		const Vector3 ab = r_path[k + 1] - a;
		const double t = CLAMP(ab.length_squared() > 1e-12 ? (point - a).dot(ab) / ab.length_squared() : 0.0, 0.0, 1.0);
		const double dd = (a + ab * t).distance_squared_to(point);
		if (dd < best_d) {
			best_d = dd;
			best = k;
			best_t = t;
		}
	}
	const Vector3 beside = r_line.air[best].lerp(r_line.air[best + 1], best_t);
	r_path.resize(best + 1);
	r_path.push_back(point);
	r_line.air.resize(best + 1);
	r_line.air.push_back(beside);
	r_id = int64_t(d["id"]);
	r_point = point;
	return true;
}

// A shot's path judged: the first of the ground or a collider (Walker::trace) and the bodies' hit zones along it --
// each body where it was at tick `p_at` (rewound), or now (`p_at` < 0). Across sides only, as blows.
bool PlanetNetServer::_shot_meets(const Walker::Line &p_line, const Bend &p_bend, const LocalVector<double> *p_times, uint64_t p_aboard, uint64_t p_shooter, uint16_t p_type, uint8_t p_team, double p_range, double p_at, ShotMeet &r_meet) {
	r_meet = ShotMeet();
	const uint32_t points = p_line.ground.size();
	if (points < 2) {
		return false;
	}
	// The ground and what stands on it, and the ships anywhere along it.
	walker.decks.clear();
	auto near_line = [&](const Vector3 &p_at_point, double p_within) {
		return Geometry3D::get_closest_point_to_segment(p_at_point, p_line.ground[0], p_line.ground[points - 1]).distance_to(p_at_point) < p_within ||
				Geometry3D::get_closest_point_to_segment(p_at_point, p_line.air[0], p_line.air[points - 1]).distance_to(p_at_point) < p_within;
	};
	for (const uint64_t id : deck_ids) {
		const Entity *d = entities.getptr(id);
		const FloatShape *shape = d != nullptr ? float_types.getptr(int(d->state.type)) : nullptr;
		if (shape != nullptr && shape->ship && near_line(d->state.position, shape->reach + p_range * 0.05 + 20.0)) {
			_push_deck(id, *d, *shape, 0);
		}
	}
	// How far along it a point in chord k is: k and the fraction of the chord.
	double best_along = 0.0;
	r_meet.met = walker.trace_line(p_line, p_bend, p_aboard, p_times, r_meet.point, best_along, r_meet.deck);
	const int last = MIN(int(best_along), int(points) - 2);
	const double solid = r_meet.met ? best_along : 1e300; // what it goes no further than, in a body or not
	const double reach = p_range * 0.05 + 10.0 + (p_times != nullptr ? 100.0 * MAX(Math::abs((*p_times)[0]), Math::abs((*p_times)[points - 1])) : 0.0);
	for (KeyValue<uint64_t, Entity> &T : entities) {
		Entity &t = T.value;
		if (T.key == p_shooter || t.health_max <= 0) {
			continue;
		}
		const bool both_players = t.state.type == ENTITY_TYPE_PLAYER && p_type == ENTITY_TYPE_PLAYER;
		if (both_players ? !player_hits : (p_team != 0 && p_team == t.team)) {
			continue;
		}
		if (!near_line(t.state.position, reach)) {
			continue;
		}
		uint64_t on = t.walk.deck;
		Vector3 berth;
		const Vector3 feet = p_at >= 0.0 ? _target_at(T.key, p_at, on, berth) : t.state.position;
		const Entity *stands = on != 0 ? entities.getptr(on) : nullptr;
		const Vector3 up = stands != nullptr ? Basis(stands->state.rotation).get_column(1) : walker.up_at(feet);
		// Aboard something, it is drawn as that is, and goes on with it while a bullet flies.
		const Vector3 going = stands == nullptr || p_times == nullptr ? Vector3() : stands->state.velocity;
		const Walker::Deck *under = walker.deck_of(on);
		const LocalVector<Vector3> &path = on != 0 && (on == p_aboard || (under != nullptr && walker.drawn_apart(*under, p_aboard, p_bend))) ? p_line.air : p_line.ground;
		const bool low = has_walker(t) && Walker::low_body(walker_state(t));
		const BodyShape shape = _body_of(t.state);
		const Vector3 forward = shape.is_there() ? BodyShape::facing(t.state.rotation, up) : Vector3();
		// Its zones, asked for once it comes near.
		PackedFloat64Array zones;
		bool asked = false;
		Basis turned;
		LocalVector<ShotSection> sections;
		double run = 0.0; // metres of the path so far, from the first piece of it near this body
		double in = 1e300; // the first of the sections, and how far along the path that is
		double in_along = 0.0;
		double until = 1e300; // where the solid is
		const double wide = shape.is_there() ? MAX(shape.reach() * 1.5, 2.5) : 2.5; // (its tail is not in that)
		for (int c = 0; c <= last; ++c) {
			const Vector3 pa = path[c] - (p_times != nullptr ? going * (*p_times)[c] : Vector3());
			const Vector3 pb = path[c + 1] - (p_times != nullptr ? going * (*p_times)[c + 1] : Vector3());
			const double half = pa.distance_to(pb) * 0.5 + wide;
			if (feet.distance_squared_to((pa + pb) * 0.5) > half * half) {
				continue;
			}
			if (shape.is_there() && !asked) {
				asked = true;
				zones = _zones_at(T.key, p_at >= 0.0 ? p_at : double(tick));
				turned = Basis(_turned_at(t, p_at >= 0.0 ? p_at : double(tick)));
			}
			if (!zones.is_empty()) {
				// All it goes through, on past the end of the path if that ends in it (a bullet's stretch of this tick).
				const double length = pa.distance_to(pb);
				Walker::shot_through(pa, pb, run, c == int(points) - 2, feet, turned, zones.ptr(), int(zones.size()) / Walker::ZONE_SIZE, sections);
				if (int(solid) == c) {
					until = run + (solid - c) * length;
				}
				for (const ShotSection &s : sections) {
					if (s.from < in) {
						in = s.from;
						in_along = double(c) + (s.from - run) / MAX(length, 1e-9);
					}
				}
				run += length;
				continue;
			}
			bool head = false;
			const double f = shape.is_there() ? Walker::shot_animal(pa, pb, feet, up, forward, shape, head) : Walker::shot_body(pa, pb, feet, up, low, head);
			if (f >= 0.0 && double(c) + f < best_along) {
				best_along = double(c) + f;
				r_meet.met = true;
				r_meet.target = T.key;
				r_meet.deck = 0;
				r_meet.part = head ? PART_HEAD : PART_TRUNK;
				r_meet.sections.clear();
				r_meet.point = pa.lerp(pb, f);
				r_meet.feet = feet;
			}
			if (f >= 0.0) {
				break; // its nearest meeting is in the first chord that meets it
			}
		}
		if (in < 1e300 && in_along <= double(points - 1) && in_along < best_along) {
			best_along = in_along;
			r_meet.met = true;
			r_meet.target = T.key;
			r_meet.deck = 0;
			r_meet.feet = feet;
			const int c = MIN(int(in_along), int(points) - 2);
			const Vector3 pa = path[c] - (p_times != nullptr ? going * (*p_times)[c] : Vector3());
			const Vector3 pb = path[c + 1] - (p_times != nullptr ? going * (*p_times)[c + 1] : Vector3());
			r_meet.point = pa.lerp(pb, in_along - c);
			r_meet.sections.clear();
			for (const ShotSection &s : sections) {
				if (s.from < until) {
					r_meet.sections.push_back(s);
				}
			}
		}
	}
	return r_meet.met;
}

int PlanetNetServer::_wound(const Move &p_move, int p_part, bool p_bodied) const {
	return int(MIN(1e6, Math::round(double(p_part == PART_HEAD ? p_move.head_damage : p_move.damage) * (p_bodied ? body_parts[p_part].worth : 1.0))));
}

int PlanetNetServer::_worst(const Move &p_move, const PackedInt32Array &p_parts, bool p_bodied) const {
	int worst = p_parts.is_empty() ? int(PART_TRUNK) : p_parts[0];
	for (const int part : p_parts) {
		if (_wound(p_move, part, p_bodied) > _wound(p_move, worst, p_bodied)) {
			worst = part;
		}
	}
	return worst;
}

PackedInt32Array PlanetNetServer::_parts_of(const ShotMeet &p_meet) {
	PackedInt32Array parts;
	for (const ShotSection &s : p_meet.sections) {
		parts.push_back(s.part);
	}
	if (parts.is_empty()) {
		parts.push_back(p_meet.part);
	}
	return parts;
}

void PlanetNetServer::_pierce(const WalkerState &p_attack, ShotMeet &r_meet) const {
	if (r_meet.sections.is_empty()) {
		return;
	}
	const Move &m = moves().get(p_attack.action);
	r_meet.stopped = Walker::shot_pierce(r_meet.sections, moves().gun(p_attack.weapon).pierce, body_parts);
	r_meet.part = _worst(m, _parts_of(r_meet), true); // only an animal has zones of its own
}

void PlanetNetServer::_tell_sections(const ShotMeet &p_meet, Dictionary &r_into) {
	Array through;
	for (const ShotSection &s : p_meet.sections) {
		Dictionary d;
		d["zone"] = s.zone;
		d["part"] = s.part;
		d["from"] = s.from;
		d["to"] = s.to;
		through.push_back(d);
	}
	r_into["through"] = through;
	r_into["stopped"] = p_meet.stopped;
}

void PlanetNetServer::set_body_part(int p_part, double p_soaks, double p_worth) {
	ERR_FAIL_INDEX(p_part, int(PART_COUNT));
	body_parts[p_part].soaks = MAX(p_soaks, 0.0);
	body_parts[p_part].worth = MAX(p_worth, 0.0);
}

Dictionary PlanetNetServer::shot_through(const PackedFloat64Array &p_zones, const Vector3 &p_from, const Vector3 &p_to, double p_pierce) const {
	ShotMeet meet;
	Walker::shot_through(p_from, p_to, 0.0, true, Vector3(), Basis(), p_zones.ptr(), int(p_zones.size()) / Walker::ZONE_SIZE, meet.sections);
	meet.stopped = Walker::shot_pierce(meet.sections, p_pierce, body_parts);
	Dictionary out;
	_tell_sections(meet, out);
	return out;
}

// A shot's end: what it met struck (a body), and the scripts told (`shot`) -- with what the game put in its way
// (`obstacle`, its id, -1 for none) where that is what it ended on.
void PlanetNetServer::_shot_done(uint64_t p_shooter, const WalkerState &p_attack, uint32_t p_start, const Vector3 &p_from, const ShotMeet &p_met, const Vector3 &p_end, bool p_flown, int64_t p_obstacle, const Vector3 &p_obstacle_point) {
	ShotMeet meet = p_met;
	_pierce(p_attack, meet);
	if (meet.target != 0) {
		Entity *t = entities.getptr(meet.target);
		if (t != nullptr) {
			if (t->mirror) {
				emit_signal(SNAME("mirror_struck"), int64_t(p_shooter), int64_t(meet.target), meet.feet, _parts_of(meet));
			} else {
				_strike(p_shooter, p_attack, meet.target, *t, meet.point, _parts_of(meet), nullptr, &meet);
			}
		}
	}
	++shots_resolved;
	Dictionary shot;
	shot["shooter"] = int64_t(p_shooter);
	shot["from"] = p_from;
	shot["aim"] = p_attack.aim;
	shot["end"] = p_end;
	shot["target"] = int64_t(meet.target);
	shot["deck"] = int64_t(meet.deck);
	shot["head"] = meet.target != 0 && meet.part == PART_HEAD;
	shot["part"] = meet.part;
	_tell_sections(meet, shot);
	shot["ground"] = meet.met && meet.target == 0;
	shot["tick"] = int(tick);
	shot["fired"] = int(p_start);
	shot["flown"] = p_flown;
	// Ended on the obstacle: nothing met first, or only its own collider (a tree near a player is solid too).
	const bool on_obstacle = p_obstacle >= 0 && meet.target == 0 && (!meet.met || meet.point.distance_to(p_obstacle_point) < 1.5);
	shot["obstacle"] = on_obstacle ? p_obstacle : int64_t(-1);
	emit_signal(SNAME("shot"), shot);
}

// Bullets in flight, a tick each: moved along their paths, judged against what is there now; landed, struck and told.
void PlanetNetServer::_fly_bullets(double p_dt) {
	for (uint32_t i = 0; i < bullets.size();) {
		Bullet &b = bullets[i];
		const double to = b.flown + b.speed * p_dt;
		const double total = b.along[b.along.size() - 1];
		// This tick's stretch of it, and when it is at each point: at the stretch's end now.
		Walker::Line stretch;
		LocalVector<double> times;
		auto put = [&](uint32_t k, double p_along) {
			const double f = CLAMP((p_along - b.along[k]) / MAX(b.along[k + 1] - b.along[k], 1e-9), 0.0, 1.0);
			stretch.ground.push_back(b.line.ground[k].lerp(b.line.ground[k + 1], f));
			stretch.air.push_back(b.line.air[k].lerp(b.line.air[k + 1], f));
			times.push_back((MIN(p_along, total) - MIN(to, total)) / b.speed);
		};
		for (uint32_t k = 0; k + 1 < b.along.size(); ++k) {
			if (b.along[k + 1] < b.flown || b.along[k] > to) {
				continue;
			}
			if (times.is_empty()) {
				put(k, b.flown);
			}
			put(k, MIN(to, b.along[k + 1]));
		}
		ShotMeet meet;
		const bool met = _shot_meets(stretch, b.bend, &times, b.aboard, b.shooter, b.type, b.team, b.speed * p_dt, -1.0, meet);
		if (met || to >= total) {
			const Vector3 end = met ? meet.point : b.line.ground[b.line.ground.size() - 1];
			Writer w;
			w.u8(MSG_SHOT_END);
			w.u64(b.shooter);
			w.u32(b.start);
			w.f64(end.x);
			w.f64(end.y);
			w.f64(end.z);
			w.u64(meet.target);
			w.u32(tick);
			for (KeyValue<int, Client> &C : clients) {
				if (C.value.welcomed) {
					link.send(C.key, CHANNEL_CONTROL, w.data(), true);
				}
			}
			const Bullet done = b;
			bullets.remove_at_unordered(i);
			_shot_done(done.shooter, done.attack, done.start, done.from, meet, end, true, done.obstacle, done.obstacle_point);
			continue;
		}
		b.flown = to;
		++i;
	}
}

// Uniform in [0, 1): the server's own, for a shot's spread (xorshift64*, seeded from the clock at start).
double PlanetNetServer::_shot_random() {
	if (shot_rng == 0) {
		shot_rng = uint64_t(OS::get_singleton()->get_ticks_usec()) * 0x9E3779B97F4A7C15ull | 1u;
	}
	shot_rng ^= shot_rng >> 12;
	shot_rng ^= shot_rng << 25;
	shot_rng ^= shot_rng >> 27;
	return double((shot_rng * 0x2545F4914F6CDD1Dull) >> 11) * (1.0 / 9007199254740992.0);
}

void PlanetNetServer::_strike(uint64_t p_attacker, const WalkerState &p_attack, uint64_t p_target, Entity &r_target, const Vector3 &p_at, const PackedInt32Array &p_parts, const Move *p_with, const ShotMeet *p_shot) {
	const uint8_t attack = p_attack.action;
	const Move &m = p_with != nullptr ? *p_with : moves().get(attack);
	const bool walks = has_walker(r_target);
	const bool bodied = bodied_types.has(int(r_target.state.type));
	const int part = _worst(m, p_parts, bodied);
	uint8_t result = HIT_STRUCK;
	uint8_t reaction = ACTION_NONE;
	int damage = 0;
	if (walks) {
		// The one rule for a blow on a walker (Walker::strike), offline play's too; a shot's, Walker::shot_strike.
		WalkerState ts = walker_state(r_target);
		if (m.shape == SHAPE_SHOT) {
			result = walker.shot_strike(p_attack, ts, part == PART_HEAD, reaction, damage);
		} else {
			result = walker.strike(m, p_attack, ts, reaction, damage, GUARD_BREAK_PUSH);
		}
		if (ts.deck != 0) {
			// Struck aboard: the push is the deck's frame's.
			const Entity *raft = entities.getptr(ts.deck);
			if (raft != nullptr) {
				ts.drift = Basis(raft->state.rotation).xform_inv(ts.velocity - (ts.velocity == r_target.state.velocity ? raft->state.velocity : Vector3()));
				ts.drift.y = 0.0;
			}
		}
		store_walker_state(r_target, ts);

	} else {
		// A target without a walker (the dummy) has no poise and no guard: every blow lands its reaction.
		damage = m.shape == SHAPE_SHOT ? _wound(m, part, bodied) : m.damage;
		// Of an animal, what is worth twice a plain wound is told as a head is: its heart, not its skull.
		result = m.shape == SHAPE_SHOT && (bodied ? body_parts[part].worth >= 2.0 : part == PART_HEAD) ? HIT_HEAD : HIT_STRUCK;
		reaction = Walker::reaction_move(m.reaction);
		if (reaction != ACTION_NONE) {
			r_target.react = moves().get(reaction).ticks;
			r_target.state.pose = uint16_t(reaction << 4);
		}
	}
	if (damage > 0) {
		r_target.health = MAX(0, r_target.health - damage);
		r_target.hurt_tick = tick;
		_send_health(r_target);
		// An enemy's health gone: it is down for good (a player's floors at 0, and refills).
		if (r_target.npc && r_target.health == 0 && r_target.walk.action != ACTION_DEATH) {
			WalkerState ds = walker_state(r_target);
			ds.action = ACTION_DEATH;
			ds.action_ticks = 0;
			store_walker_state(r_target, ds);
			emit_signal(SNAME("entity_died"), int64_t(p_target));
		} else if (r_target.health == 0 && bodied_types.has(int(r_target.state.type))) {
			// An animal's: no more struck, and what becomes of it is the game's.
			r_target.health_max = 0;
			emit_signal(SNAME("entity_died"), int64_t(p_target));
		}
	}
	++hits_resolved;
	Writer w;
	w.u8(MSG_HIT);
	w.u64(p_attacker);
	w.u64(p_target);
	w.u8(result);
	w.u8(attack);
	w.u16(uint16_t(damage));
	w.u16(uint16_t(MAX(0, r_target.health)));
	w.f64(p_at.x);
	w.f64(p_at.y);
	w.f64(p_at.z);
	w.u8(reaction);
	w.u8(uint8_t(part));
	// To each client that sees either end, and to both.
	for (KeyValue<int, Client> &C : clients) {
		const Client &c = C.value;
		if (!c.welcomed) {
			continue;
		}
		const View *seen_target = c.views.getptr(p_target);
		const View *seen_attacker = c.views.getptr(p_attacker);
		if (c.entity == p_attacker || c.entity == p_target || (seen_target != nullptr && !seen_target->removing) ||
				(seen_attacker != nullptr && !seen_attacker->removing)) {
			link.send(C.key, CHANNEL_CONTROL, w.data(), true);
		}
	}
	Dictionary hit;
	hit["attacker"] = int64_t(p_attacker);
	hit["target"] = int64_t(p_target);
	hit["result"] = int(result);
	hit["attack"] = int(attack);
	hit["damage"] = damage;
	hit["health"] = int(r_target.health);
	hit["point"] = p_at;
	hit["reaction"] = int(reaction);
	hit["tick"] = int(tick);
	hit["part"] = part;
	hit["parts"] = p_parts; // every one a shot reached, a zone each, in order; none of a blow
	hit["poise"] = int(m.poise_damage);
	if (p_shot != nullptr) {
		_tell_sections(*p_shot, hit);
	}
	emit_signal(SNAME("hit"), hit);
}

void PlanetNetServer::_record_history(Entity &r_entity) {
	const int i = int(tick % HISTORY_TICKS);
	r_entity.history[i] = r_entity.state.position;
	r_entity.history_tick[i] = tick;
	r_entity.history_rotation[i] = r_entity.state.rotation;
	r_entity.history_deck[i] = r_entity.walk.deck;
	r_entity.history_berth[i] = r_entity.walk.berth;
}

void PlanetNetServer::poll(double p_delta) {
	if (!link.is_open()) {
		return;
	}
	LocalVector<PlanetNetLink::Event> events;
	link.poll(events);
	for (PlanetNetLink::Event &ev : events) {
		switch (ev.kind) {
			case PlanetNetLink::EVENT_CONNECTED:
				clients.insert(ev.peer, Client());
				break;
			case PlanetNetLink::EVENT_DISCONNECTED: {
				Client *c = clients.getptr(ev.peer);
				if (c != nullptr) {
					_release_client(*c);
					clients.erase(ev.peer);
					emit_signal(SNAME("client_disconnected"), ev.peer);
				}
			} break;
			case PlanetNetLink::EVENT_RECEIVED:
				_handle(ev.peer, ev.data);
				break;
		}
	}

	if (autosave_interval > 0.0 && !world_path.is_empty()) {
		autosave_timer += p_delta;
		if (autosave_timer >= autosave_interval) {
			autosave_timer = 0.0;
			save_world();
		}
	}

	const double dt = 1.0 / TICK_HZ;
	if (epoch >= 0.0) {
		// The shared clock: step to the tick the wall clock says, however poll() is called. A long hitch
		// runs at most a quarter second of ticks and skips the rest, so every server stays on the same tick.
		const double now = (OS::get_singleton()->get_unix_time() - epoch) * TICK_HZ;
		const uint32_t target = uint32_t(MAX(Math::floor(now), 0.0));
		if (target > tick + uint32_t(TICK_HZ / 4)) {
			tick = target - uint32_t(TICK_HZ / 4);
		}
		while (tick < target) {
			_step();
		}
		accumulator = CLAMP(now - double(tick), 0.0, 1.0) * dt;
		return;
	}
	// A long hitch runs at most a quarter second of ticks rather than spiralling.
	accumulator = MIN(accumulator + p_delta, 0.25);
	while (accumulator >= dt) {
		accumulator -= dt;
		_step();
	}
}

void PlanetNetServer::set_epoch(double p_unix_seconds) {
	epoch = p_unix_seconds;
	if (epoch >= 0.0) {
		const double now = (OS::get_singleton()->get_unix_time() - epoch) * TICK_HZ;
		tick = uint32_t(MAX(Math::floor(now), 0.0));
		accumulator = 0.0;
		for (KeyValue<uint64_t, Entity> &E : entities) {
			for (int i = 0; i < HISTORY_TICKS; ++i) {
				E.value.history_tick[i] = tick;
			}
		}
	}
}

void PlanetNetServer::slew_epoch(double p_unix_seconds) {
	if (epoch < 0.0) {
		set_epoch(p_unix_seconds);
		return;
	}
	epoch = p_unix_seconds;
}

void PlanetNetServer::_handle(int p_peer, const LocalVector<uint8_t> &p_data) {
	Client *client = clients.getptr(p_peer);
	if (client == nullptr || p_data.is_empty()) {
		return;
	}
	Reader r(p_data.ptr(), p_data.size());
	const uint8_t type = r.u8();
	switch (type) {
		case MSG_HELLO: {
			const uint16_t version = r.u16();
			const uint8_t flags = r.u8();
			const uint16_t key_length = r.u16();
			CharString key_utf8;
			key_utf8.resize_uninitialized(key_length + 1);
			for (uint16_t i = 0; i < key_length; ++i) {
				key_utf8.ptrw()[i] = char(r.u8());
			}
			key_utf8.ptrw()[key_length] = 0;
			if (!r.ok() || version != PROTOCOL_VERSION) {
				link.disconnect_peer(p_peer);
				return;
			}
			if (client->welcomed) {
				return;
			}
			const String key = String::utf8(key_utf8.get_data(), key_length);
			client->player_key = key;
			// A player handed here from another server, or brought back by the world above: this is it.
			const uint64_t waiting = key.is_empty() ? 0 : _awaiting(key);
			if (waiting != 0) {
				_bind(p_peer, *client, waiting);
				return;
			}
			if ((flags & HELLO_STANDBY) != 0) {
				// Ahead of a switch: welcomed with no entity; its inputs are kept until its player arrives.
				client->standby = true;
				client->welcomed = true;
				_send_welcome(p_peer, 0);
				return;
			}
			PlayerRecord *known = key.is_empty() ? nullptr : players.getptr(key);
			if (known != nullptr && known->online) {
				// The same player twice at once: refuse the newcomer rather than split one identity.
				link.disconnect_peer(p_peer);
				return;
			}
			int64_t id = 0;
			if (known != nullptr) {
				// Back where they left, as the same entity.
				id = int64_t(_create_with_id(known->entity, ENTITY_TYPE_PLAYER, known->state.position));
				if (id == 0) {
					link.disconnect_peer(p_peer);
					return;
				}
				Entity &e = entities[uint64_t(id)];
				e.state.rotation = known->state.rotation;
				e.state.velocity = known->state.velocity;
			} else {
				// New players start at the spawn point, spread out so they do not stack.
				const Vector3 up = spawn_direction;
				const Vector3 east = PlanetNet::Walker::local_north(up).cross(up);
				const Vector3 north = up.cross(east);
				const double spread = 3.0 / planet_radius;
				const Vector3 dir = (up + east * (spread * double(p_peer % 8)) + north * (spread * double(p_peer / 8))).normalized();
				id = create_entity(ENTITY_TYPE_PLAYER, walker.surface_point(dir));
				if (!key.is_empty()) {
					PlayerRecord rec;
					rec.entity = uint64_t(id);
					rec.state = entities[uint64_t(id)].state;
					players.insert(key, rec);
				}
			}
			if (!key.is_empty()) {
				players[key].online = true;
			}
			Entity &player = entities[uint64_t(id)];
			player.owner_peer = p_peer;
			player.persistent = false;
			player.health_max = player_health;
			player.health = player_health;
			player.team = TEAM_PLAYERS;
			client->entity = uint64_t(id);
			client->welcomed = true;
			_send_welcome(p_peer, uint64_t(id));
			_send_health(player);
			emit_signal(SNAME("client_connected"), p_peer, id);
		} break;
		case MSG_WORLD_REQUEST: {
			Vector3 point;
			point.x = r.f64();
			point.y = r.f64();
			point.z = r.f64();
			const uint16_t n = r.u16();
			PackedByteArray data;
			data.resize(n);
			for (uint16_t i = 0; i < n; ++i) {
				data.write[i] = r.u8();
			}
			if (r.ok() && client->welcomed) {
				emit_signal(SNAME("world_change_requested"), p_peer, point, data);
			}
		} break;
		case MSG_PING: {
			const double client_clock = r.f64();
			if (!r.ok()) {
				return;
			}
			Writer w;
			w.u8(MSG_PONG);
			w.f64(client_clock);
			w.f64(get_time_ticks());
			link.send(p_peer, CHANNEL_STATE, w.data(), false);
		} break;
		case MSG_TELEPORT: {
			Vector3 point;
			point.x = r.f64();
			point.y = r.f64();
			point.z = r.f64();
			Entity *e = client->entity != 0 ? entities.getptr(client->entity) : nullptr;
			if (!r.ok() || e == nullptr) {
				return;
			}
			// Counted even when refused: the client waits for the count before believing snapshots again,
			// and then resumes from wherever this leaves the player.
			++client->teleports;
			if (!allow_teleport || point.length_squared() < 1.0) {
				return;
			}
			// The scripts first: what stands there (content, colliders) can be made solid before the walker is
			// placed on it.
			emit_signal(SNAME("teleport_requested"), int64_t(client->entity), point);
			e = entities.getptr(client->entity);
			if (e == nullptr) {
				return;
			}
			store_walker_state(*e, walker.place(walker_state(*e), point));
		} break;
		case MSG_REFRAME: {
			const uint32_t from = r.u32();
			if (r.ok() && client->turned) {
				client->turned_until = MAX(from, 1u);
			}
		} break;
		case MSG_COMMAND: {
			// A console line, raw: the scripts parse, route and permit it (command_received).
			const String line = r.text();
			if (!r.ok() || !client->welcomed || line.strip_edges().is_empty()) {
				return;
			}
			emit_signal(SNAME("command_received"), p_peer, int64_t(client->entity), line);
		} break;
		case MSG_LOOK: {
			const uint64_t look = r.u64();
			Entity *e = client->entity != 0 ? entities.getptr(client->entity) : nullptr;
			if (!r.ok() || e == nullptr) {
				return;
			}
			e->state.look = look;
		} break;
		case MSG_INPUT: {
			const uint32_t newest = r.u32();
			const uint32_t bits = r.u32();
			const uint8_t n = r.u8();
			if (!r.ok()) {
				return;
			}
			if (newest != 0) {
				_acknowledge(*client, newest);
				for (uint32_t k = 0; k < 32; ++k) {
					if ((bits & (1u << k)) && newest > k + 1) {
						_acknowledge(*client, newest - 1 - k);
					}
				}
			}
			// Each packet repeats the last few inputs, so one lost packet costs nothing. Inputs for ticks
			// already simulated are too late to matter -- except to a client on standby, whose player arrives
			// stepped on from the tick its old server handed it over at (_bind): it is sent every input it may
			// need, most of them for ticks just gone here, kept as long as a standby's are (2 s).
			for (uint8_t i = 0; i < n; ++i) {
				const uint32_t input_tick = r.u32();
				WalkerInput in;
				in.move.x = r.f32();
				in.move.y = r.f32();
				in.yaw = r.f32();
				in.buttons = r.u16();
				in.abilities = uint8_t(r.u8() & 63);
				in.aim.x = r.f32();
				in.aim.y = r.f32();
				in.aim.z = r.f32();
				const uint32_t view = r.u32();
				const bool in_time = input_tick > tick || (client->standby && input_tick + uint32_t(2 * TICK_HZ) > tick);
				if (r.ok() && in_time && input_tick <= tick + 4 * TICK_HZ) {
					client->inputs[input_tick] = in;
					client->input_views[input_tick] = view;
				}
			}
		} break;
		default:
			break;
	}
}

PlanetNet::WalkerInput PlanetNetServer::_input_for(const Client &p_client, uint32_t p_tick, const WalkerInput &p_input) {
	if (p_client.turned && (p_client.turned_until == 0 || p_tick < p_client.turned_until)) {
		return carry_input(p_input, p_client.turn);
	}
	return p_input;
}

void PlanetNetServer::_send_welcome(int p_peer, uint64_t p_entity, const Transform3D *p_carry) {
	Writer w;
	w.u8(MSG_WELCOME);
	w.u16(PROTOCOL_VERSION);
	w.u16(server_id);
	w.u64(p_entity);
	w.f64(regions.radius);
	w.u32(regions.resolution);
	w.f64(regions.volume_cell);
	w.f64(walker.speed);
	w.u64(moves().hash);
	w.u64(space);
	w.u8(walker.use_terrain ? 1 : 0);
	w.f64(walker.uniform_down.x);
	w.f64(walker.uniform_down.y);
	w.f64(walker.uniform_down.z);
	w.f64(walker.gravity);
	w.u8(walker.water.on ? 1 : 0);
	w.u8(p_carry != nullptr ? 1 : 0);
	if (p_carry != nullptr) {
		for (int i = 0; i < 3; ++i) {
			for (int j = 0; j < 3; ++j) {
				w.f64(double(p_carry->basis.rows[i][j]));
			}
		}
		w.f64(double(p_carry->origin.x));
		w.f64(double(p_carry->origin.y));
		w.f64(double(p_carry->origin.z));
	}
	link.send(p_peer, CHANNEL_CONTROL, w.data(), true);
}

uint64_t PlanetNetServer::_awaiting(const String &p_key) const {
	for (const KeyValue<uint64_t, Entity> &E : entities) {
		if (!E.value.await_key.is_empty() && E.value.await_key == p_key) {
			return E.key;
		}
	}
	return 0;
}

void PlanetNetServer::_bind(int p_peer, Client &r_client, uint64_t p_id) {
	Entity *e = entities.getptr(p_id);
	ERR_FAIL_NULL(e);
	e->await_key = String();
	e->owner_peer = p_peer;
	e->mirror = false;
	e->persistent = false;
	e->team = TEAM_PLAYERS;
	if (e->health_max <= 0) {
		e->health_max = player_health;
		e->health = player_health;
	}
	r_client.entity = p_id;
	r_client.welcomed = true;
	r_client.standby = false;
	// From another zone: the inputs it sent here on standby were chosen in that zone's frame (MSG_REFRAME).
	r_client.turned = e->arrival_carried;
	r_client.turn = e->arrival_carry.basis.orthonormalized();
	r_client.turned_until = 0;
	if (!r_client.player_key.is_empty()) {
		PlayerRecord rec;
		rec.entity = p_id;
		rec.state = e->state;
		rec.online = true;
		players[r_client.player_key] = rec;
	}
	// From the tick it left its old server to now, on the inputs the client sent here meanwhile: the
	// same steps its old server and its prediction took, so the switch costs no correction.
	const double dt = 1.0 / TICK_HZ;
	if (e->walk_tick != 0 && e->walk_tick < tick) {
		WalkerState st = walker_state(*e);
		// At most CARRY_MAX_TICKS: a handover is a fraction of a second, but a player back from the store
		// left hours ago, and every tick since is a step (DomainServer woke on an aged world in 13 s).
		const uint32_t from = MAX(e->walk_tick, tick > CARRY_MAX_TICKS ? tick - CARRY_MAX_TICKS : 0u);
		for (uint32_t k = from + 1; k <= tick; ++k) {
			const WalkerInput *in = r_client.inputs.getptr(k);
			if (in != nullptr) {
				r_client.last_input = _input_for(r_client, k, *in);
				r_client.has_input = true;
			}
			const uint32_t *view = r_client.input_views.getptr(k);
			if (view != nullptr) {
				r_client.view_tick = *view;
			}
			r_client.inputs.erase(k);
			r_client.input_views.erase(k);
			walker.water.tick = k;
			_gather_decks(e->state, p_id);
			st = walker.step(st, r_client.last_input, dt);
		}
		store_walker_state(*e, st);
	}
	e->walk_tick = 0;
	r_client.last_applied_tick = tick;
	// No past here to rewind into: where it is now.
	for (int k = 0; k < HISTORY_TICKS; ++k) {
		e->history[k] = e->state.position;
		e->history_tick[k] = tick;
		e->history_rotation[k] = e->state.rotation;
	}
	_send_welcome(p_peer, p_id, e->arrival_carried ? &e->arrival_carry : nullptr);
	e->arrival_carried = false;
	_send_health(*e);
	emit_signal(SNAME("client_connected"), p_peer, int64_t(p_id));
}

void PlanetNetServer::detach_client(int p_peer) {
	Client *c = clients.getptr(p_peer);
	if (c == nullptr || c->entity == 0) {
		return;
	}
	Entity *e = entities.getptr(c->entity);
	if (e != nullptr) {
		e->owner_peer = 0;
	}
	if (!c->player_key.is_empty()) {
		PlayerRecord *rec = players.getptr(c->player_key);
		if (rec != nullptr) {
			if (e != nullptr) {
				rec->state = e->state;
			}
			rec->online = false;
		}
	}
	c->entity = 0;
	c->standby = true; // its inputs are no longer for anything here, but kept, should it come back
}

void PlanetNetServer::send_transfer(int p_peer, const String &p_address, int p_port) {
	if (!clients.has(p_peer)) {
		return;
	}
	Writer w;
	w.u8(MSG_TRANSFER);
	w.text(p_address);
	w.u16(uint16_t(CLAMP(p_port, 0, 65535)));
	link.send(p_peer, CHANNEL_CONTROL, w.data(), true);
}

void PlanetNetServer::relay_hit(const Dictionary &p_hit) {
	const uint64_t attacker = uint64_t(int64_t(p_hit.get("attacker", 0)));
	const uint64_t target = uint64_t(int64_t(p_hit.get("target", 0)));
	const Vector3 at = p_hit.get("point", Vector3());
	Writer w;
	w.u8(MSG_HIT);
	w.u64(attacker);
	w.u64(target);
	w.u8(uint8_t(int(p_hit.get("result", 0))));
	w.u8(uint8_t(int(p_hit.get("attack", 0))));
	w.u16(uint16_t(CLAMP(int(p_hit.get("damage", 0)), 0, 65535)));
	w.u16(uint16_t(CLAMP(int(p_hit.get("health", 0)), 0, 65535)));
	w.f64(at.x);
	w.f64(at.y);
	w.f64(at.z);
	w.u8(uint8_t(int(p_hit.get("reaction", 0))));
	w.u8(uint8_t(int(p_hit.get("part", 0))));
	for (KeyValue<int, Client> &C : clients) {
		const Client &c = C.value;
		if (!c.welcomed) {
			continue;
		}
		const View *seen_target = c.views.getptr(target);
		const View *seen_attacker = c.views.getptr(attacker);
		if (c.entity == attacker || c.entity == target || (seen_target != nullptr && !seen_target->removing) ||
				(seen_attacker != nullptr && !seen_attacker->removing)) {
			link.send(C.key, CHANNEL_CONTROL, w.data(), true);
		}
	}
}

void PlanetNetServer::strike(int64_t p_attacker, int64_t p_target, const Vector3 &p_at, const PackedInt32Array &p_parts) {
	for (const int part : p_parts) {
		ERR_FAIL_INDEX(part, int(PART_COUNT));
	}
	Entity *a = entities.getptr(uint64_t(p_attacker));
	Entity *t = entities.getptr(uint64_t(p_target));
	if (a == nullptr || t == nullptr || t->mirror || t->health_max <= 0) {
		return;
	}
	_strike(uint64_t(p_attacker), walker_state(*a), uint64_t(p_target), *t, p_at, p_parts);
}

// A blow by what has no walker of its own to swing -- an animal: the row `p_move`, `p_power` times as hard, landing now.
void PlanetNetServer::strike_with(int64_t p_attacker, int64_t p_target, const Vector3 &p_at, int p_move, double p_power) {
	Entity *a = entities.getptr(uint64_t(p_attacker));
	Entity *t = entities.getptr(uint64_t(p_target));
	if (a == nullptr || t == nullptr || t->mirror || t->health_max <= 0 || p_move <= ACTION_NONE || p_move >= ACTION_COUNT) {
		return;
	}
	Move m = moves().get(uint8_t(p_move));
	m.damage = uint16_t(CLAMP(Math::round(double(m.damage) * p_power), 0.0, 1000.0));
	m.poise_damage = uint16_t(CLAMP(Math::round(double(m.poise_damage) * p_power), 0.0, 1000.0));
	m.guard_cost = uint16_t(CLAMP(Math::round(double(m.guard_cost) * p_power), 0.0, 1000.0));
	m.push *= CLAMP(p_power, 0.5, 1.6);
	WalkerState from;
	from.position = a->state.position;
	from.rotation = a->state.rotation;
	from.aim = a->state.position;
	from.action = uint8_t(p_move);
	_strike(uint64_t(p_attacker), from, uint64_t(p_target), *t, p_at, PackedInt32Array(), &m);
}

namespace {
constexpr uint32_t MAGIC_EXPORT = 0x33454e50; // "PNE3"
constexpr uint32_t MAGIC_EXPORT_WHOLE = 0x32454e50; // "PNE2": the sea's fields and the deck's always there (WALK_WHOLE)
constexpr uint32_t MAGIC_EXPORT_DRY = 0x58454e50; // "PNEX": from before the sea (WalkerState::sea); stores hold them
enum ExportFlags : uint8_t {
	EXPORT_WALKER = 1,
	EXPORT_NPC = 2,
	EXPORT_PERSISTENT = 4,
	EXPORT_PLAYER = 8,
	EXPORT_VESSEL = 16, // what a vessel's next tick needs beyond its state (planet_vessel.h)
};
} // namespace

void PlanetNetServer::_write_entity(Writer &w, uint64_t p_id, const Entity &p_entity) const {
	const EntityState &s = p_entity.state;
	w.u64(p_id);
	w.u16(s.type);
	w.u64(s.frame);
	w.f64(double(s.position.x));
	w.f64(double(s.position.y));
	w.f64(double(s.position.z));
	w.f64(double(s.rotation.x));
	w.f64(double(s.rotation.y));
	w.f64(double(s.rotation.z));
	w.f64(double(s.rotation.w));
	w.f64(double(s.velocity.x));
	w.f64(double(s.velocity.y));
	w.f64(double(s.velocity.z));
	w.u16(s.pose);
	w.u64(s.look);
	const bool player = s.type == ENTITY_TYPE_PLAYER;
	const uint8_t flags = (has_walker(p_entity) ? EXPORT_WALKER : 0) | (p_entity.npc ? EXPORT_NPC : 0) |
			(p_entity.persistent ? EXPORT_PERSISTENT : 0) | (player ? EXPORT_PLAYER : 0) |
			(float_types.has(int(s.type)) ? EXPORT_VESSEL : 0);
	w.u8(flags);
	w.u8(p_entity.team);
	w.u32(uint32_t(p_entity.health));
	w.u32(uint32_t(p_entity.health_max));
	w.u8(p_entity.awareness);
	if (flags & EXPORT_WALKER) {
		write_walk(w, p_entity.walk);
	}
	if (flags & EXPORT_NPC) {
		const WalkerInput &in = p_entity.npc_input;
		w.f32(in.move.x);
		w.f32(in.move.y);
		w.f32(in.yaw);
		w.u16(in.buttons);
		w.u8(in.abilities);
		w.f32(float(in.aim.x));
		w.f32(float(in.aim.y));
		w.f32(float(in.aim.z));
	}
	if (flags & EXPORT_PLAYER) {
		String key = p_entity.await_key;
		if (key.is_empty()) {
			const Client *c = clients.getptr(p_entity.owner_peer);
			if (c != nullptr) {
				key = c->player_key;
			}
		}
		w.text(key);
	}
	if (flags & EXPORT_VESSEL) {
		write_vessel(w, _vessel_of(p_id, p_entity));
	}
}

PackedByteArray PlanetNetServer::export_entities(const PackedInt64Array &p_ids) const {
	Writer w;
	w.u32(MAGIC_EXPORT);
	w.u32(tick);
	const uint32_t count_at = w.size();
	w.u32(0);
	uint32_t n = 0;
	for (int i = 0; i < p_ids.size(); ++i) {
		const Entity *e = entities.getptr(uint64_t(p_ids[i]));
		if (e != nullptr) {
			_write_entity(w, uint64_t(p_ids[i]), *e);
			++n;
		}
	}
	// The count, in place.
	PackedByteArray out;
	out.resize(w.size());
	memcpy(out.ptrw(), w.data().ptr(), w.size());
	memcpy(out.ptrw() + count_at, &n, 4);
	return out;
}

PackedInt64Array PlanetNetServer::import_entities(const PackedByteArray &p_bytes, bool p_mirror, const Transform3D &p_transform) {
	const bool moved = !p_transform.is_equal_approx(Transform3D());
	const Basis turn = p_transform.basis.orthonormalized();
	const Quaternion turn_q = turn.get_quaternion();
	PackedInt64Array out;
	Reader r(p_bytes.ptr(), uint32_t(p_bytes.size()));
	const uint32_t magic = r.u32();
	if (magic != MAGIC_EXPORT && magic != MAGIC_EXPORT_WHOLE && magic != MAGIC_EXPORT_DRY) {
		ERR_FAIL_V_MSG(out, "Not an entity export.");
	}
	const uint32_t from_tick = r.u32();
	const uint32_t n = r.u32();
	const double dt = 1.0 / TICK_HZ;
	LocalVector<uint64_t> vessels;
	for (uint32_t i = 0; i < n && r.ok(); ++i) {
		EntityState s;
		s.id = r.u64();
		s.type = r.u16();
		s.frame = r.u64();
		s.position.x = r.f64();
		s.position.y = r.f64();
		s.position.z = r.f64();
		s.rotation.x = r.f64();
		s.rotation.y = r.f64();
		s.rotation.z = r.f64();
		s.rotation.w = r.f64();
		s.velocity.x = r.f64();
		s.velocity.y = r.f64();
		s.velocity.z = r.f64();
		s.pose = r.u16();
		s.look = r.u64();
		const uint8_t flags = r.u8();
		const uint8_t team = r.u8();
		const int32_t health = int32_t(r.u32());
		const int32_t health_max = int32_t(r.u32());
		const uint8_t awareness = r.u8();
		WalkerState walk;
		if (flags & EXPORT_WALKER) {
			read_walk(r, walk, magic == MAGIC_EXPORT ? WALK_NOW : (magic == MAGIC_EXPORT_WHOLE ? WALK_WHOLE : WALK_DRY));
		}
		WalkerInput npc_in;
		if (flags & EXPORT_NPC) {
			npc_in.move.x = r.f32();
			npc_in.move.y = r.f32();
			npc_in.yaw = r.f32();
			npc_in.buttons = r.u16();
			npc_in.abilities = r.u8();
			npc_in.aim.x = r.f32();
			npc_in.aim.y = r.f32();
			npc_in.aim.z = r.f32();
		}
		String key;
		if (flags & EXPORT_PLAYER) {
			key = r.text();
		}
		Vessel vessel;
		if (flags & EXPORT_VESSEL) {
			vessel = read_vessel(r);
		}
		if (!r.ok()) {
			break;
		}
		if (moved) {
			// Into this server's frame. Only what draws it: a mirror is never stepped here.
			s.position = p_transform.xform(s.position);
			s.velocity = turn.xform(s.velocity);
			s.rotation = (turn_q * s.rotation).normalized();
		}
		Entity *e = entities.getptr(s.id);
		if (e != nullptr && !e->mirror) {
			continue; // ours already: another server's word does not move it
		}
		if (e == nullptr) {
			if (_create_with_id(s.id, s.type, s.position) == 0) {
				continue;
			}
			e = entities.getptr(s.id);
			e->mirror = true; // until it is made ours below
		}
		e->state = s;
		e->walk = moved ? carry_state(walk, p_transform, true) : walk;
		e->walk.position = s.position;
		e->walk.velocity = s.velocity;
		e->walk.rotation = s.rotation;
		e->team = team;
		e->health = health;
		e->health_max = health_max;
		e->awareness = awareness;
		e->npc_input = npc_in;
		if (flags & EXPORT_VESSEL) {
			if (moved) {
				carry_vessel(vessel, p_transform);
			}
			_store_vessel(*e, vessel);
			e->walk.sea = vessel.sea;
			e->walk.sea_to = vessel.sea;
			const FloatShape *shape = float_types.getptr(int(s.type));
			if (shape != nullptr && shape->deck) {
				vessels.push_back(s.id);
			}
		}
		if (p_mirror) {
			e->mirror = true;
			e->mirror_tick = from_tick;
			e->npc = false;
			e->persistent = false;
			e->owner_peer = 0;
		} else {
			e->mirror = false;
			e->npc = (flags & EXPORT_NPC) != 0;
			e->persistent = (flags & EXPORT_PERSISTENT) != 0;
			e->walk_tick = from_tick;
			const FloatShape *floats = float_types.getptr(int(s.type));
			if (floats != nullptr && !floats->deck && !moved && from_tick < tick && tick - from_tick < CARRY_MAX_TICKS) {
				// On to now, as it was going, over the sea's curve.
				const double r = e->state.position.length();
				e->state.position = (e->state.position + e->state.velocity * (double(tick - from_tick) * dt)).normalized() * r;
			}
			if (flags & EXPORT_PLAYER) {
				e->await_key = key;
				e->owner_peer = 0;
				// From another zone's frame: its client is told the carry when bound, and its inputs turned.
				e->arrival_carried = moved;
				e->arrival_carry = p_transform;
			}
		}
		out.push_back(int64_t(s.id));
	}
	// Everyone who came with what they stand on, and what they stand on, on to now together: the vessels first, then
	// those aboard (planet-demo docs/SHIPS.md).
	if (moved) {
		for (int i = 0; i < out.size(); ++i) {
			Entity *e = entities.getptr(uint64_t(out[i]));
			if (e != nullptr && e->walk.deck != 0 && !entities.has(e->walk.deck)) {
				// What it stood on stayed in the zone it left.
				e->walk.deck = 0;
				e->walk.reference = Vector3();
				e->walk.flags &= ~FLAG_HELM;
			}
		}
	}
	if (!vessels.is_empty()) {
		_catch_up_vessels(vessels, from_tick);
	}
	_find_decks();
	walker.clear_bodies();
	if (p_mirror) {
		return out;
	}
	for (int i = 0; i < out.size(); ++i) {
		const uint64_t id = uint64_t(out[i]);
		Entity *e = entities.getptr(id);
		if (e == nullptr) {
			continue;
		}
		if (e->npc && from_tick < tick) {
			// Stepped on to now, on the input its brain last gave it -- for CARRY_MAX_TICKS at most: from a
			// store, hours on, it had walked 118 km in 13 s of one poll.
			WalkerState st = walker_state(*e);
			_gather_decks(e->state, id);
			for (uint32_t k = MAX(from_tick, tick > CARRY_MAX_TICKS ? tick - CARRY_MAX_TICKS : 0u); k < tick; ++k) {
				walker.water.tick = k + 1;
				st = walker.step(st, e->npc_input, dt);
			}
			store_walker_state(*e, st);
			e->walk_tick = 0;
		}
		if (e->await_key.is_empty()) {
			continue;
		}
		// Its client may be here already, on standby.
		for (KeyValue<int, Client> &C : clients) {
			if (C.value.entity == 0 && C.value.player_key == e->await_key) {
				_bind(C.key, C.value, id);
				break;
			}
		}
	}
	return out;
}

PackedInt64Array PlanetNetServer::get_entities_in_region(int p_key) const {
	PackedInt64Array out;
	const LocalVector<uint64_t> *ids = region_index.getptr(uint32_t(p_key));
	if (ids != nullptr) {
		for (const uint64_t id : *ids) {
			out.push_back(int64_t(id));
		}
	}
	return out;
}

void PlanetNetServer::add_world_change(int64_t p_id, const Vector3 &p_point, const PackedByteArray &p_data) {
	const uint32_t key = regions.key_of(p_point);
	LocalVector<WorldChange> &changes = journal[key];
	for (const WorldChange &c : changes) {
		if (c.id == uint64_t(p_id)) {
			return;
		}
	}
	WorldChange change;
	change.id = uint64_t(p_id);
	change.point = p_point;
	change.data = p_data;
	changes.push_back(change);
	for (KeyValue<int, Client> &C : clients) {
		if (C.value.welcomed && C.value.journal_regions.has(key)) {
			_send_change(C.key, change);
		}
	}
}

void PlanetNetServer::_acknowledge(Client &r_client, uint32_t p_seq) {
	SentRecord &rec = r_client.sent[p_seq % SENT_RECORDS];
	if (!rec.valid || rec.seq != p_seq) {
		return;
	}
	for (uint32_t k = 0; k < rec.ids.size(); ++k) {
		View *view = r_client.views.getptr(rec.ids[k]);
		if (view != nullptr && !view->removing && view->epoch == rec.epochs[k] &&
				(!view->has_baseline || rec.tick > view->baseline_tick)) {
			view->has_baseline = true;
			view->baseline_tick = rec.tick;
			view->baseline = rec.wires[k];
		}
	}
	for (uint32_t k = 0; k < rec.removals.size(); ++k) {
		View *view = r_client.views.getptr(rec.removals[k]);
		if (view != nullptr && view->removing && view->epoch == rec.removal_epochs[k]) {
			r_client.free_handles.push_back(view->handle);
			r_client.views.erase(rec.removals[k]);
		}
	}
	r_client.last_acked_seq = MAX(r_client.last_acked_seq, p_seq);
	rec.valid = false;
}

void PlanetNetServer::_step() {
	++tick;
	const double dt = 1.0 / TICK_HZ;
	walker.water.tick = tick;
	if (!float_types.is_empty()) {
		_step_floats(dt);
	}
	_find_decks();
	// The solid bodies as they stand before anyone moves this tick; each walker steps against the others.
	LocalVector<Solid> solids;
	if (!solid_types.is_empty() || !bodied_types.is_empty()) {
		for (const KeyValue<uint64_t, Entity> &E : entities) {
			const BodyShape shape = _body_of(E.value.state);
			if (shape.is_there()) {
				const EntityState told = Wire::encode(E.value.state, regions).decode(E.key, regions);
				Solid solid;
				solid.id = E.key;
				const Vector3 facing = BodyShape::facing(told.rotation, walker.up_at(told.position));
				solid.feet = told.position + facing * shape.middle;
				solid.radius = shape.radius;
				solid.along = facing * shape.half;
				solid.tall = shape.height;
				solids.push_back(solid);
				continue;
			}
			const double *r = solid_types.getptr(int(E.value.state.type));
			if (r != nullptr && !(E.value.walk.flags & FLAG_NOCLIP)) {
				Solid solid;
				solid.id = E.key;
				// Where the clients have it: through the wire's rounding, so a prediction against a body
				// that stands still is exact.
				solid.feet = Wire::encode(E.value.state, regions).decode(E.key, regions).position;
				solid.radius = *r;
				solid.tall = Walker::BODY_HEIGHT;
				solid.deck = E.value.walk.deck;
				const Vector3 &at = E.value.walk.berth;
				solid.berth = Vector3(float(at.x), float(at.y), float(at.z));
				solids.push_back(solid);
			}
		}
	}
	for (KeyValue<int, Client> &C : clients) {
		Client &client = C.value;
		Entity *e = client.entity != 0 ? entities.getptr(client.entity) : nullptr;
		if (e == nullptr) {
			// On standby: its inputs kept a couple of seconds back, for when its player arrives.
			if (tick > uint32_t(2 * TICK_HZ)) {
				client.inputs.erase(tick - uint32_t(2 * TICK_HZ));
				client.input_views.erase(tick - uint32_t(2 * TICK_HZ));
			}
			continue;
		}
		const WalkerInput *arrived = client.inputs.getptr(tick);
		if (client.turned && client.turned_until != 0 && tick >= client.turned_until) {
			client.turned = false;
		}
		if (arrived != nullptr) {
			client.last_input = _input_for(client, tick, *arrived);
			client.has_input = true;
			++client.inputs_applied;
		} else if (client.has_input) {
			++client.inputs_missed;
		}
		client.inputs.erase(tick);
		const uint32_t *view = client.input_views.getptr(tick);
		if (view != nullptr) {
			client.view_tick = *view;
		} else if (client.view_tick != 0) {
			++client.view_tick; // a repeated input: the screen moved on a tick too
		}
		client.input_views.erase(tick);
		_gather_decks(e->state, client.entity);
		_add_bodies(solids, *e, client.entity);
		const WalkerState s = walker.step(walker_state(*e), client.last_input, dt);
		store_walker_state(*e, s);
		if (s.deck != 0 && (s.flags & FLAG_HELM)) {
			_take_stick(s.deck, client.entity, client.last_input);
		}
		// Reported even before any input arrives, so the client starts predicting from the exact state.
		client.last_applied_tick = tick;
		const int slot = int(tick % HISTORY_TICKS);
		client.applied_tick[slot] = tick;
		client.applied_input[slot] = client.last_input;
		client.applied_arrived[slot] = arrived != nullptr;
		client.applied_position[slot] = s.position;
	}
	// Enemies: walkers stepped from what their brains set (set_entity_input).
	for (KeyValue<uint64_t, Entity> &E : entities) {
		Entity &e = E.value;
		if (!e.npc || e.mirror) {
			continue;
		}
		_gather_decks(e.state, E.key);
		_add_bodies(solids, e, E.key);
		store_walker_state(e, walker.step(walker_state(e), e.npc_input, dt));
		if (e.walk.deck != 0 && (e.walk.flags & FLAG_HELM)) {
			_take_stick(e.walk.deck, E.key, e.npc_input);
		}
	}
	walker.clear_bodies();
	_follow_decks();
	_resolve_swings();
	_fly_bullets(dt);
	for (KeyValue<uint64_t, Entity> &E : entities) {
		// An aim, for every client to draw its glint by (Walker::aim_word).
		E.value.state.aim = has_walker(E.value) ? walker.aim_word(walker_state(E.value)) : 0;
		_record_history(E.value);
		const uint32_t key = regions.key_of(E.value.state.position);
		if (!E.value.indexed || key != E.value.region) {
			_unindex(E.key, E.value);
			_index(E.key, E.value);
		}
	}
	// SNAPSHOT_HZ out of TICK_HZ ticks carry a snapshot, spread evenly.
	if ((uint64_t(tick) * SNAPSHOT_HZ) / TICK_HZ != (uint64_t(tick - 1) * SNAPSHOT_HZ) / TICK_HZ) {
		++snapshot_seq;
		for (KeyValue<int, Client> &C : clients) {
			if (C.value.welcomed) {
				_send_snapshot(C.key, C.value);
			}
		}
	}
}

void PlanetNetServer::_find_decks() {
	deck_ids.clear();
	if (float_types.is_empty()) {
		return;
	}
	for (const KeyValue<uint64_t, Entity> &E : entities) {
		const FloatShape *shape = float_types.getptr(int(E.value.state.type));
		if (shape != nullptr && shape->deck) {
			deck_ids.push_back(E.key);
		}
	}
}

void PlanetNetServer::_push_deck(uint64_t p_id, const Entity &p_deck, const FloatShape &p_shape, uint64_t p_self) {
	Walker::Deck d;
	d.id = p_id;
	d.xf = p_shape.deck_xf(p_deck.state.position, p_deck.state.rotation);
	d.velocity = p_deck.state.velocity;
	d.half_x = p_shape.half_x;
	d.half_z = p_shape.half_z;
	d.helm = p_shape.ship ? p_shape.helm : Vector3(0.0, 0.0, p_shape.half_z - 0.45);
	d.space = p_shape.space;
	d.mask = p_shape.mask;
	d.bounds = p_shape.bounds;
	if (p_deck.was_tick == tick && tick != 0) {
		d.was = p_shape.deck_xf(p_deck.was_position, p_deck.was_rotation);
	} else {
		const Vector3 turning = p_shape.ship ? d.xf.basis.xform(p_deck.whirl) : walker.up_at(p_deck.state.position) * p_deck.spin;
		Walker::deck_was(d, turning, 1.0 / TICK_HZ);
	}
	const bool held = p_deck.stick_until >= tick;
	d.taken = held && p_deck.helmsman != p_self;
	walker.decks.push_back(d);
}

// The decks near a walker about to be stepped. Another server's (a mirror) is stepped here too, from its last word.
void PlanetNetServer::_gather_decks(const EntityState &p_near, uint64_t p_self) {
	walker.decks.clear();
	Entity *self = entities.getptr(p_self);
	bool there = false;
	for (const uint64_t id : deck_ids) {
		const Entity *f = entities.getptr(id);
		const FloatShape *shape = f != nullptr ? float_types.getptr(int(f->state.type)) : nullptr;
		if (shape == nullptr) {
			continue;
		}
		const bool mine = self != nullptr && self->walk.deck == id;
		const double near = shape->ship ? shape->reach + 12.0 : 12.0;
		if (!mine && f->state.position.distance_squared_to(p_near.position) > near * near) {
			continue;
		}
		_push_deck(id, *f, *shape, p_self);
		there = there || mine;
	}
	if (self != nullptr && (there || self->walk.deck == 0)) {
		self->deck_gone = 0;
	} else if (self != nullptr && ++self->deck_gone > DECK_WAIT) {
		// Gone from under it: where it was, in the world, and falling.
		self->deck_gone = 0;
		self->walk.deck = 0;
		self->walk.flags &= ~FLAG_HELM;
		self->walk.mode = MODE_AIR;
		self->walk.reference = Vector3();
	}
}

void PlanetNetServer::_add_bodies(const LocalVector<Solid> &p_solids, const Entity &p_who, uint64_t p_self) {
	walker.clear_bodies();
	for (const Solid &solid : p_solids) {
		if (solid.id != p_self && (solid.feet.distance_squared_to(p_who.state.position) < 100.0 || (solid.deck != 0 && solid.deck == p_who.walk.deck))) {
			walker.add_body(solid.feet, solid.radius, solid.deck, solid.berth, solid.along, solid.tall);
		}
	}
}

// Whoever steers, and how: what the next tick of the vessel goes by.
void PlanetNetServer::_take_stick(uint64_t p_deck, uint64_t p_helmsman, const WalkerInput &p_input) {
	Entity *v = entities.getptr(p_deck);
	if (v != nullptr) {
		v->helmsman = p_helmsman;
		v->stick = helm_stick(p_input);
		v->twist = helm_turn(p_input);
		v->keys = helm_keys(p_input);
		v->stick_until = tick + STICK_TICKS;
	}
}

// Those aboard whom nobody steps here -- another server's, a player waiting for its client -- go with what they stand on.
void PlanetNetServer::_follow_decks() {
	if (deck_ids.is_empty()) {
		return;
	}
	for (KeyValue<uint64_t, Entity> &E : entities) {
		Entity &e = E.value;
		if (e.walk.deck == 0 || !(e.mirror || !e.await_key.is_empty())) {
			continue;
		}
		const Entity *d = entities.getptr(e.walk.deck);
		const FloatShape *shape = d != nullptr ? float_types.getptr(int(d->state.type)) : nullptr;
		if (shape != nullptr) {
			const Transform3D xf = shape->deck_xf(d->state.position, d->state.rotation);
			e.state.position = xf.xform(e.walk.berth);
			e.state.velocity = d->state.velocity + xf.basis.xform(e.walk.drift);
		}
	}
}

Vessel PlanetNetServer::_vessel_of(uint64_t p_id, const Entity &p_entity) {
	Vessel v;
	v.id = p_id;
	v.type = p_entity.state.type;
	v.position = p_entity.state.position;
	v.rotation = p_entity.state.rotation;
	v.velocity = p_entity.state.velocity;
	v.spin = p_entity.spin;
	v.whirl = p_entity.whirl;
	v.level = p_entity.level;
	v.still = p_entity.still;
	v.sea = p_entity.walk.sea;
	v.helmsman = p_entity.helmsman;
	v.stick = p_entity.stick;
	v.twist = p_entity.twist;
	v.throttle = p_entity.throttle;
	v.keys = p_entity.keys;
	v.locked = p_entity.locked;
	v.key_was = p_entity.key_was;
	v.left = p_entity.left;
	v.kept = p_entity.kept;
	v.kept_twist = p_entity.kept_twist;
	v.stick_until = p_entity.stick_until;
	return v;
}

void PlanetNetServer::_store_vessel(Entity &r_entity, const Vessel &p_vessel) {
	r_entity.state.position = p_vessel.position;
	r_entity.state.rotation = p_vessel.rotation;
	r_entity.state.velocity = p_vessel.velocity;
	r_entity.spin = p_vessel.spin;
	r_entity.whirl = p_vessel.whirl;
	r_entity.level = p_vessel.level;
	r_entity.still = p_vessel.still;
	r_entity.helmsman = p_vessel.helmsman;
	r_entity.stick = p_vessel.stick;
	r_entity.twist = p_vessel.twist;
	r_entity.throttle = p_vessel.throttle;
	r_entity.keys = p_vessel.keys;
	r_entity.locked = p_vessel.locked;
	r_entity.key_was = p_vessel.key_was;
	r_entity.left = p_vessel.left;
	r_entity.kept = p_vessel.kept;
	r_entity.kept_twist = p_vessel.kept_twist;
	r_entity.stick_until = p_vessel.stick_until;
	r_entity.knock = p_vessel.knock;
}

Dictionary PlanetNetServer::get_vessel(int64_t p_id) const {
	const Entity *e = entities.getptr(uint64_t(p_id));
	if (e == nullptr || !float_types.has(int(e->state.type))) {
		return Dictionary();
	}
	Dictionary d;
	const bool held = e->stick_until >= tick;
	d["helmsman"] = held ? int64_t(e->helmsman) : int64_t(0);
	d["stick"] = held ? e->stick : Vector3();
	d["turn"] = held ? e->twist : Vector3();
	d["velocity"] = e->state.velocity;
	d["spin"] = float_types[int(e->state.type)].ship ? double(e->whirl.y) : e->spin;
	d["whirl"] = e->whirl;
	d["throttle"] = e->throttle;
	d["locked"] = e->locked != 0;
	d["afloat"] = Math::is_nan(e->level) ? 0.0 : e->level; // a ship: how far the sea has it
	d["knock"] = e->knock;
	return d;
}

void PlanetNetServer::put_aboard(int64_t p_id, int64_t p_vessel, const Vector3 &p_berth) {
	Entity *e = entities.getptr(uint64_t(p_id));
	const Entity *v = entities.getptr(uint64_t(p_vessel));
	ERR_FAIL_NULL(e);
	ERR_FAIL_NULL(v);
	const FloatShape *shape = float_types.getptr(int(v->state.type));
	ERR_FAIL_COND(shape == nullptr || !shape->deck);
	const Transform3D xf = shape->deck_xf(v->state.position, v->state.rotation);
	WalkerState s = walker_state(*e);
	s.deck = uint64_t(p_vessel);
	s.berth = p_berth;
	s.drift = Vector3();
	s.mode = MODE_GROUND;
	s.normal = Vector3();
	s.dash = 0;
	s.reference = Vector3(0, 0, -1);
	s.position = xf.xform(p_berth);
	s.velocity = v->state.velocity;
	store_walker_state(*e, s);
}

void PlanetNetServer::set_float_stick(int64_t p_id, const Vector2 &p_stick) {
	Entity *e = entities.getptr(uint64_t(p_id));
	if (e == nullptr) {
		return;
	}
	// Whoever stands at its helm here, a mirror of another server's: named, or they would take it that someone else has it.
	e->helmsman = 0;
	for (const KeyValue<uint64_t, Entity> &E : entities) {
		if (E.value.walk.deck == uint64_t(p_id) && (E.value.walk.flags & FLAG_HELM)) {
			e->helmsman = E.key;
		}
	}
	e->stick = Vector3(p_stick.x, p_stick.y, 0.0);
	e->twist = Vector3();
	e->stick_until = tick + uint32_t(TICK_HZ / 2);
}

PackedInt64Array PlanetNetServer::get_deck_riders(int64_t p_id) const {
	PackedInt64Array out;
	for (const KeyValue<uint64_t, Entity> &E : entities) {
		if (E.value.walk.deck == uint64_t(p_id)) {
			out.push_back(int64_t(E.key));
		}
	}
	return out;
}

// What walkers and the others push into a float this tick (Entity::shove): a log given way before a body, two of them
// kept apart.
void PlanetNetServer::_shove_floats(double p_dt) {
	struct Body {
		Entity *e = nullptr;
		const FloatShape *shape = nullptr;
		Basis turn;
	};
	LocalVector<Body> awake;
	for (KeyValue<uint64_t, Entity> &E : entities) {
		const FloatShape *shape = float_types.getptr(int(E.value.state.type));
		if (shape == nullptr) {
			continue;
		}
		Body b;
		b.e = &E.value;
		b.shape = shape;
		b.turn = Basis(E.value.state.rotation);
		awake.push_back(b);
	}
	for (Body &a : awake) {
		if (a.e->mirror || !a.shape->rolls) {
			continue;
		}
		const Vector3 up = walker.up_at(a.e->state.position);
		for (const KeyValue<uint64_t, Entity> &W : entities) {
			const Entity &who = W.value;
			if (!has_walker(who) || (who.walk.flags & FLAG_NOCLIP) || who.walk.deck != 0 ||
					who.state.position.distance_squared_to(a.e->state.position) > 36.0) {
				continue;
			}
			// The nearest of its middle line to the body.
			const Vector3 rel = who.state.position - a.e->state.position;
			const double high = rel.dot(up);
			if (high > 0.6 || high < -2.0) {
				continue;
			}
			const Vector3 axis = a.turn.get_column(2);
			const double along = CLAMP(rel.dot(axis), -a.shape->half_z, a.shape->half_z);
			Vector3 off = axis * along - rel;
			off -= up * off.dot(up);
			const double reach = a.shape->circle + 0.4;
			const double dist = off.length();
			if (dist >= reach) {
				continue;
			}
			const Vector3 way = dist > 1e-4 ? off / dist : a.turn.get_column(0);
			// Up to the body's own speed, and out of it.
			const double wanted = MAX(who.state.velocity.dot(way), 0.0) + (reach - dist) * 4.0;
			const double given = MAX(0.0, wanted - a.e->state.velocity.dot(way)) * MIN(12.0 * p_dt, 1.0);
			a.e->shove += way * given;
			a.e->spin += up.dot((axis * along).cross(way)) * given / MAX(a.shape->half_z * a.shape->half_z, 0.25);
			a.e->still = 0;
		}
	}
	for (uint32_t i = 0; i < awake.size(); ++i) {
		for (uint32_t j = i + 1; j < awake.size(); ++j) {
			Body &a = awake[i];
			Body &b = awake[j];
			const double near = a.shape->half_z + b.shape->half_z + 2.0;
			if ((a.e->mirror && b.e->mirror) || (a.e->still >= FloatBody::ASLEEP && b.e->still >= FloatBody::ASLEEP) ||
					a.e->state.position.distance_squared_to(b.e->state.position) > near * near) {
				continue;
			}
			// The two circles deepest into each other.
			const double touch = a.shape->circle + b.shape->circle;
			double deepest = 0.0;
			Vector3 way;
			Vector3 arm_a;
			Vector3 arm_b;
			const Vector3 up = walker.up_at(a.e->state.position);
			for (int p = 0; p < a.shape->circles; ++p) {
				const Vector3 ra = a.turn.xform(a.shape->circle_centre(p));
				for (int q = 0; q < b.shape->circles; ++q) {
					const Vector3 rb = b.turn.xform(b.shape->circle_centre(q));
					Vector3 d = (b.e->state.position + rb) - (a.e->state.position + ra);
					if (Math::abs(d.dot(up)) > 1.0) {
						continue;
					}
					d -= up * d.dot(up);
					const double into = touch - d.length();
					if (into > deepest) {
						deepest = into;
						way = d.length_squared() > 1e-8 ? d.normalized() : a.turn.get_column(0);
						arm_a = ra;
						arm_b = rb;
					}
				}
			}
			if (deepest <= 0.0) {
				continue;
			}
			const double closing = MAX(0.0, (a.e->state.velocity - b.e->state.velocity).dot(way));
			const double part = MIN(closing * 0.7 + deepest * 2.5, 3.0) * MIN(14.0 * p_dt, 1.0);
			const double total = a.shape->mass + b.shape->mass;
			const double share_a = b.e->mirror ? 1.0 : (a.e->mirror ? 0.0 : b.shape->mass / total);
			const double share_b = 1.0 - share_a;
			a.e->shove -= way * (part * share_a);
			b.e->shove += way * (part * share_b);
			a.e->spin -= up.dot(arm_a.cross(way)) * part * share_a / MAX(a.shape->half_z * a.shape->half_z, 0.25);
			b.e->spin += up.dot(arm_b.cross(way)) * part * share_b / MAX(b.shape->half_z * b.shape->half_z, 0.25);
			a.e->still = 0;
			b.e->still = 0;
		}
	}
}

void PlanetNetServer::_step_floats(double p_dt) {
	_shove_floats(p_dt);
	LocalVector<Vessel> stepped;
	HashSet<uint64_t> manned;
	for (const KeyValue<uint64_t, Entity> &E : entities) {
		if (E.value.walk.deck != 0) {
			manned.insert(E.value.walk.deck);
		}
	}
	for (KeyValue<uint64_t, Entity> &E : entities) {
		Entity &e = E.value;
		const FloatShape *shape = float_types.getptr(int(e.state.type));
		if (shape == nullptr) {
			continue;
		}
		const bool held = e.stick_until >= tick;
		if (!held) {
			e.helmsman = 0;
		}
		if (e.mirror && !shape->deck) {
			continue;
		}
		e.state.pose = held ? 1 : 0;
		bool near = false;
		for (const KeyValue<int, Client> &C : clients) {
			const Entity *who = C.value.entity != 0 ? entities.getptr(C.value.entity) : nullptr;
			if (who != nullptr && who->state.position.distance_squared_to(e.state.position) < FLOAT_AWAKE * FLOAT_AWAKE) {
				near = true;
				break;
			}
		}
		if (shape->ship) {
			// Set going and left by everyone, it stops: it would be gone for good. (Not at once: its crew may be on their way
			// here from another server.)
			e.empty = manned.has(E.key) ? 0 : e.empty + 1;
			// On its way with nobody by, it still comes to a stop as it would.
			if (!near && !held && e.throttle == 0.0 && !e.locked && e.state.velocity.length_squared() < 1e-4 && e.whirl.length_squared() < 1e-6 && e.shove == Vector3()) {
				e.state.velocity = Vector3();
				continue;
			}
			// Afloat, with nobody to see it rock: it lies as it is until somebody is.
			if (!near && !held && e.empty > 0 && e.throttle == 0.0 && !e.locked && e.level > 0.5 && !shape->columns.is_empty()) {
				e.state.velocity = Vector3();
				e.whirl = Vector3();
				continue;
			}
		} else {
			const bool lies = e.still >= FloatBody::ASLEEP && !held && e.shove == Vector3();
			if (!near || (lies && tick % TICK_HZ != uint32_t(E.key % TICK_HZ))) {
				// Nobody to see it, or lying still ashore: looked at once a second, should the ground go or the sea come.
				e.state.velocity = Vector3();
				e.level = NAN;
				continue;
			}
			if (lies) {
				e.still = FloatBody::ASLEEP - 1;
			}
		}
		Vessel v = _vessel_of(E.key, e);
		v.velocity += e.shove;
		e.shove = Vector3();
		if (shape->ship && e.empty > LEFT_TICKS) {
			ShipBody::let_go(v);
		}
		stepped.push_back(v);
	}
	step_vessels(stepped, float_types, walker, tick, p_dt);
	for (const Vessel &v : stepped) {
		Entity *e = entities.getptr(v.id);
		if (e != nullptr) {
			e->was_position = e->state.position;
			e->was_rotation = e->state.rotation;
			e->was_tick = tick;
			_store_vessel(*e, v);
		}
	}
}

// Vessels just handed here, from the tick they left on to now, steered by whoever is at each one's helm on the inputs
// its client has sent here meanwhile: the steps they would have taken had they stayed (planet-demo docs/SHIPS.md).
void PlanetNetServer::_catch_up_vessels(const LocalVector<uint64_t> &p_ids, uint32_t p_from) {
	const double dt = 1.0 / TICK_HZ;
	LocalVector<Vessel> all;
	HashMap<uint64_t, const Client *> pilots;
	for (const uint64_t id : p_ids) {
		const Entity *e = entities.getptr(id);
		if (e == nullptr) {
			continue;
		}
		all.push_back(_vessel_of(id, *e));
		const Entity *who = e->helmsman != 0 ? entities.getptr(e->helmsman) : nullptr;
		if (who == nullptr || who->walk.deck != id || !(who->walk.flags & FLAG_HELM)) {
			continue;
		}
		for (const KeyValue<int, Client> &C : clients) {
			if (C.value.entity == e->helmsman || (C.value.entity == 0 && !who->await_key.is_empty() && C.value.player_key == who->await_key)) {
				pilots[id] = &C.value;
				break;
			}
		}
	}
	const uint32_t water_tick = walker.water.tick;
	for (uint32_t k = MAX(p_from, tick > CARRY_MAX_TICKS ? tick - CARRY_MAX_TICKS : 0u) + 1; k <= tick; ++k) {
		walker.water.tick = k;
		step_vessels(all, float_types, walker, k, dt);
		for (Vessel &v : all) {
			const Client *const *pilot = pilots.getptr(v.id);
			if (pilot == nullptr) {
				continue;
			}
			const WalkerInput *in = (*pilot)->inputs.getptr(k);
			if (in != nullptr) {
				v.stick = helm_stick(*in);
				v.twist = helm_turn(*in);
				v.keys = helm_keys(*in);
			}
			const Entity *e = entities.getptr(v.id);
			v.helmsman = e->helmsman;
			v.stick_until = k + STICK_TICKS;
		}
	}
	walker.water.tick = water_tick;
	for (const Vessel &v : all) {
		_store_vessel(entities[v.id], v);
	}
}

void PlanetNetServer::_interest_regions(const Vector3 &p_centre, HashSet<uint32_t> &r_regions) const {
	// Only a region holding something -- an entity, or a world change in its journal -- can matter to a
	// client, so only those are looked at: the cost is what exists, never the empty space in reach. It
	// used to sample every cell position in reach at half a cell, the square (on a surface) or the cube (in
	// volume mode) of reach over the cell: a ball 3000 m round in 64 m cells was 7 million keys a snapshot,
	// 65 ms a server tick. A region is in reach when its centre is within interest_radius and a cell of it
	// (more than its half-diagonal, whatever the cube sphere's warp). On a surface the distance is along the
	// ground: the player put down on the regions' sphere, so one flying high still sees what is below.
	const double reach = interest_radius + regions.cell_size();
	const double reach_squared = reach * reach;
	Vector3 at = p_centre.normalized() * regions.radius;
	if (regions.is_volume()) {
		// The grid's edge cells hold everything past it (Regions::key_of clamps), so the centre is clamped
		// the same way: two players far out in a system's space are in one edge cell and see each other.
		const double edge = double(Regions::VOLUME_SIDE / 2) * regions.volume_cell;
		at = Vector3(CLAMP(p_centre.x, -edge, edge), CLAMP(p_centre.y, -edge, edge), CLAMP(p_centre.z, -edge, edge));
	}
	for (const KeyValue<uint32_t, LocalVector<uint64_t>> &R : region_index) {
		if (regions.centre(R.key).distance_squared_to(at) <= reach_squared) {
			r_regions.insert(R.key);
		}
	}
	for (const KeyValue<uint32_t, LocalVector<WorldChange>> &J : journal) {
		if (!r_regions.has(J.key) && regions.centre(J.key).distance_squared_to(at) <= reach_squared) {
			r_regions.insert(J.key);
		}
	}
}

void PlanetNetServer::_send_snapshot(int p_peer, Client &r_client) {
	const Entity *self = r_client.entity != 0 ? entities.getptr(r_client.entity) : nullptr;
	if (self == nullptr) {
		return;
	}
	const Vector3 centre = self->state.position;

	HashSet<uint32_t> interest;
	_interest_regions(centre, interest);

	struct Candidate {
		uint64_t id = 0;
		double priority = 0.0;
		bool operator<(const Candidate &p_other) const { return priority > p_other.priority; }
	};
	LocalVector<Candidate> candidates;
	HashSet<uint64_t> wanted;
	for (const uint32_t key : interest) {
		const LocalVector<uint64_t> *ids = region_index.getptr(key);
		if (ids == nullptr) {
			continue;
		}
		for (const uint64_t id : *ids) {
			const Entity &e = entities[id];
			wanted.insert(id);
			View *view = r_client.views.getptr(id);
			if (view == nullptr) {
				uint16_t handle = 0;
				if (!r_client.free_handles.is_empty()) {
					handle = r_client.free_handles[r_client.free_handles.size() - 1];
					r_client.free_handles.resize(r_client.free_handles.size() - 1);
				} else if (r_client.next_handle <= 0xffff) {
					handle = uint16_t(r_client.next_handle++);
				} else {
					continue; // 65535 entities in one client's view: the rest wait for a free handle
				}
				view = &r_client.views.insert(id, View())->value;
				view->handle = handle;
				view->priority = 1000.0; // new to this client: soon
			} else if (view->removing) {
				view->removing = false;
				view->has_baseline = false;
				view->priority += 1000.0;
			}
			// Everything gains priority every snapshot, near things much faster: the weight falls with
			// the square of distance past 100 m, so on a tight budget what is close stays smooth, and the
			// floor means nothing far starves. The client's own player always goes first.
			const double distance = centre.distance_to(e.state.position);
			const double nearness = 400.0 / (100.0 + distance);
			view->priority += 0.3 + nearness * nearness;
			if (id == r_client.entity) {
				view->priority += 1e9;
			}
			Candidate c;
			c.id = id;
			c.priority = view->priority;
			candidates.push_back(c);
		}
	}
	r_client.in_interest = candidates.size();
	candidates.sort();

	// Regions newly in interest bring their whole world-change journal with them, reliably and in order.
	for (const uint32_t key : interest) {
		if (r_client.journal_regions.has(key)) {
			continue;
		}
		r_client.journal_regions.insert(key);
		const LocalVector<WorldChange> *changes = journal.getptr(key);
		if (changes != nullptr) {
			for (const WorldChange &change : *changes) {
				_send_change(p_peer, change);
			}
		}
	}

	SentRecord &rec = r_client.sent[snapshot_seq % SENT_RECORDS];
	rec.seq = snapshot_seq;
	rec.tick = tick;
	rec.valid = true;
	rec.ids.clear();
	rec.wires.clear();
	rec.epochs.clear();
	rec.removals.clear();
	rec.removal_handles.clear();
	rec.removal_epochs.clear();

	// Whatever left interest, or no longer exists, is removed until the client acknowledges it.
	for (KeyValue<uint64_t, View> &V : r_client.views) {
		if (!wanted.has(V.key) && !V.value.removing) {
			V.value.removing = true;
			V.value.has_baseline = false;
			++V.value.epoch;
		}
		if (V.value.removing && rec.removals.size() < 512) {
			rec.removals.push_back(V.key);
			rec.removal_handles.push_back(V.value.handle);
			rec.removal_epochs.push_back(V.value.epoch);
		}
	}

	Writer w;
	w.u8(MSG_SNAPSHOT);
	w.u32(snapshot_seq);
	w.u32(tick);
	// The client's own player, exactly: this is what its prediction for that input tick must equal.
	w.u32(r_client.last_applied_tick);
	if (r_client.last_applied_tick != 0) {
		w.f64(double(self->state.position.x));
		w.f64(double(self->state.position.y));
		w.f64(double(self->state.position.z));
		w.f64(double(self->state.velocity.x));
		w.f64(double(self->state.velocity.y));
		w.f64(double(self->state.velocity.z));
		write_walk(w, self->walk);
		w.u8(r_client.teleports);
	}
	// The vessels near it, exactly: it predicts them (planet-demo docs/SHIPS.md). The one it is aboard first.
	LocalVector<Candidate> vessels;
	for (const uint64_t id : deck_ids) {
		const double far = entities[id].state.position.distance_to(centre);
		if (id == self->walk.deck || far < VESSEL_NEAR - (r_client.vessels.has(id) ? 0.0 : 50.0)) {
			Candidate c;
			c.id = id;
			c.priority = id == self->walk.deck ? 1.0 : -far;
			vessels.push_back(c);
		}
	}
	vessels.sort();
	r_client.vessels.clear();
	w.u8(uint8_t(MIN(int(vessels.size()), VESSELS_SENT)));
	for (int i = 0; i < int(vessels.size()) && i < VESSELS_SENT; ++i) {
		write_vessel(w, _vessel_of(vessels[i].id, entities[vessels[i].id]));
		r_client.vessels.push_back(vessels[i].id);
	}
	const uint32_t count_at = w.size();
	w.u16(0);
	const uint32_t removal_bytes = 2 + 2 * rec.removals.size();
	const uint32_t budget = uint32_t(client_budget / SNAPSHOT_HZ);
	uint16_t written = 0;
	for (const Candidate &c : candidates) {
		View &view = r_client.views[c.id];
		const Entity &e = entities[c.id];
		EntityState told = e.state;
		if (e.walk.deck != 0 && r_client.vessels.has(e.walk.deck)) {
			// Aboard one it predicts: where on it.
			const Entity *d = entities.getptr(e.walk.deck);
			told.frame = e.walk.deck;
			told.position = e.walk.berth;
			told.velocity = e.walk.drift;
			told.rotation = d->state.rotation.inverse() * e.state.rotation;
		}
		const Wire now = Wire::encode(told, regions);
		const bool usable = delta_enabled && view.has_baseline && tick - view.baseline_tick <= MAX_BASELINE_AGE;
		const uint32_t before = w.size();
		if (!w.record(view.handle, c.id, now, usable ? &view.baseline : nullptr, uint8_t(usable ? tick - view.baseline_tick : 0))) {
			view.priority = 0.0; // unchanged since the client's baseline: nothing to send
			continue;
		}
		if (w.size() + removal_bytes > budget && written > 0) {
			w.truncate(before);
			break;
		}
		view.priority = 0.0;
		rec.ids.push_back(c.id);
		rec.wires.push_back(now);
		rec.epochs.push_back(view.epoch);
		++written;
		if (written == 0xffff) {
			break;
		}
	}
	w.patch_u16(count_at, written);
	w.u16(uint16_t(rec.removal_handles.size()));
	for (const uint16_t handle : rec.removal_handles) {
		w.u16(handle);
	}
	r_client.bytes_sent += w.size();
	link.send(p_peer, CHANNEL_STATE, w.data(), false);
}

Dictionary PlanetNetServer::get_stats() const {
	Dictionary d;
	d["tick"] = tick;
	d["clients"] = clients.size();
	d["entities"] = entities.size();
	d["regions_occupied"] = region_index.size();
	d["regions_per_face_edge"] = regions.resolution;
	d["region_size_m"] = regions.cell_size();
	d["bytes_sent"] = link.get_bytes_sent();
	d["bytes_received"] = link.get_bytes_received();
	d["hits_resolved"] = hits_resolved;
	d["shots_resolved"] = shots_resolved;
	return d;
}

Dictionary PlanetNetServer::get_client_stats(int p_peer) const {
	Dictionary d;
	const Client *c = clients.getptr(p_peer);
	if (c == nullptr) {
		return d;
	}
	d["snapshot_bytes_sent"] = c->bytes_sent;
	d["in_interest"] = c->in_interest;
	d["views"] = c->views.size();
	d["last_acked_seq"] = c->last_acked_seq;
	d["inputs_applied"] = c->inputs_applied;
	d["inputs_missed"] = c->inputs_missed;
	// The tick its newest input says it was drawing others at, and how far behind the server that is now:
	// what a swing of its would be rewound by (at most max_rewind_ticks).
	d["view_tick"] = int64_t(c->view_tick);
	d["view_behind"] = c->view_tick != 0 ? int64_t(tick) - int64_t(c->view_tick) : int64_t(0);
	return d;
}

Dictionary PlanetNetServer::get_client_applied(int p_peer, int p_tick) const {
	Dictionary d;
	const Client *c = clients.getptr(p_peer);
	if (c == nullptr || p_tick < 0) {
		return d;
	}
	const int slot = p_tick % HISTORY_TICKS;
	if (c->applied_tick[slot] != uint32_t(p_tick)) {
		return d;
	}
	d["tick"] = p_tick;
	d["move"] = c->applied_input[slot].move;
	d["yaw"] = c->applied_input[slot].yaw;
	d["buttons"] = c->applied_input[slot].buttons;
	d["arrived"] = c->applied_arrived[slot];
	d["position"] = c->applied_position[slot];
	return d;
}

// ---------------------------------------------------------------- world changes

void PlanetNetServer::_send_change(int p_peer, const WorldChange &p_change) {
	Writer w;
	w.u8(MSG_WORLD_CHANGE);
	w.u64(p_change.id);
	w.f64(double(p_change.point.x));
	w.f64(double(p_change.point.y));
	w.f64(double(p_change.point.z));
	w.u16(uint16_t(p_change.data.size()));
	for (int i = 0; i < p_change.data.size(); ++i) {
		w.u8(p_change.data[i]);
	}
	link.send(p_peer, CHANNEL_WORLD, w.data(), true);
}

int64_t PlanetNetServer::commit_world_change(const Vector3 &p_point, const PackedByteArray &p_data) {
	ERR_FAIL_COND_V_MSG(p_data.size() > 0xffff, 0, "A world change is at most 65535 bytes.");
	WorldChange change;
	// Carrying this server's id, as entity ids do, so changes from several servers never collide.
	change.id = (uint64_t(server_id) << ENTITY_SERVER_SHIFT) | next_change++;
	change.point = p_point;
	change.data = p_data;
	const uint32_t key = regions.key_of(p_point);
	journal[key].push_back(change);
	for (KeyValue<int, Client> &C : clients) {
		if (C.value.welcomed && C.value.journal_regions.has(key)) {
			_send_change(C.key, change);
		}
	}
	return int64_t(change.id);
}

Array PlanetNetServer::get_world_changes() const {
	LocalVector<const WorldChange *> all;
	for (const KeyValue<uint32_t, LocalVector<WorldChange>> &R : journal) {
		for (const WorldChange &c : R.value) {
			all.push_back(&c);
		}
	}
	// By id, which is commit order.
	for (uint32_t i = 1; i < all.size(); ++i) {
		const WorldChange *v = all[i];
		uint32_t j = i;
		while (j > 0 && all[j - 1]->id > v->id) {
			all[j] = all[j - 1];
			--j;
		}
		all[j] = v;
	}
	Array out;
	for (const WorldChange *c : all) {
		Dictionary d;
		d["id"] = int64_t(c->id);
		d["point"] = c->point;
		d["data"] = c->data;
		out.push_back(d);
	}
	return out;
}

int PlanetNetServer::remove_world_changes(const PackedInt64Array &p_ids) {
	HashSet<uint64_t> ids;
	for (int i = 0; i < p_ids.size(); ++i) {
		ids.insert(uint64_t(p_ids[i]));
	}
	int removed = 0;
	for (KeyValue<uint32_t, LocalVector<WorldChange>> &R : journal) {
		LocalVector<WorldChange> &changes = R.value;
		for (uint32_t i = 0; i < changes.size();) {
			if (ids.has(changes[i].id)) {
				changes.remove_at(i);
				removed++;
			} else {
				i++;
			}
		}
	}
	return removed;
}

int PlanetNetServer::get_world_change_count() const {
	int n = 0;
	for (const KeyValue<uint32_t, LocalVector<WorldChange>> &R : journal) {
		n += int(R.value.size());
	}
	return n;
}

// ---------------------------------------------------------------- persistence

namespace {

constexpr uint32_t MAGIC_WORLD = 0x44574e50; // "PNWD"
constexpr uint32_t MAGIC_REGION = 0x47524e50; // "PNRG"
constexpr uint32_t MAGIC_PLAYERS = 0x4c504e50; // "PNPL"
// 2: region files end with the region's world-change journal.
constexpr uint16_t FILE_FORMAT = 2;

void write_state(PlanetNet::Writer &w, const PlanetNet::EntityState &s) {
	w.f64(double(s.position.x));
	w.f64(double(s.position.y));
	w.f64(double(s.position.z));
	w.f32(float(s.rotation.x));
	w.f32(float(s.rotation.y));
	w.f32(float(s.rotation.z));
	w.f32(float(s.rotation.w));
	w.f32(float(s.velocity.x));
	w.f32(float(s.velocity.y));
	w.f32(float(s.velocity.z));
}

void read_state(PlanetNet::Reader &r, PlanetNet::EntityState &s) {
	s.position.x = r.f64();
	s.position.y = r.f64();
	s.position.z = r.f64();
	s.rotation.x = r.f32();
	s.rotation.y = r.f32();
	s.rotation.z = r.f32();
	s.rotation.w = r.f32();
	s.velocity.x = r.f32();
	s.velocity.y = r.f32();
	s.velocity.z = r.f32();
}

String region_file(uint32_t p_key) {
	return "region_" + String::num_uint64(p_key, 16).lpad(8, "0") + ".bin";
}

} // namespace

Error PlanetNetServer::_write_file(const String &p_name, Writer &r_writer) const {
	r_writer.u64(checksum(r_writer.data().ptr(), r_writer.size()));
	const String path = world_path.path_join(p_name);
	const String temp = path + ".tmp";
	{
		Ref<FileAccess> f = FileAccess::open(temp, FileAccess::WRITE);
		if (f.is_null()) {
			return ERR_FILE_CANT_WRITE;
		}
		f->store_buffer(r_writer.data().ptr(), r_writer.size());
		if (f->get_error() != OK) {
			return ERR_FILE_CANT_WRITE;
		}
	}
	if (FileAccess::exists(path)) {
		DirAccess::remove_absolute(path);
	}
	return DirAccess::rename_absolute(temp, path);
}

Error PlanetNetServer::_read_file(const String &p_name, uint32_t p_magic, LocalVector<uint8_t> &r_bytes) const {
	const String path = world_path.path_join(p_name);
	if (!FileAccess::exists(path)) {
		return ERR_FILE_NOT_FOUND;
	}
	const Vector<uint8_t> bytes = FileAccess::get_file_as_bytes(path);
	if (bytes.size() < 4 + 2 + 8) {
		return ERR_FILE_CORRUPT;
	}
	const uint32_t body = uint32_t(bytes.size()) - 8;
	uint64_t stored = 0;
	memcpy(&stored, bytes.ptr() + body, 8);
	uint32_t magic = 0;
	memcpy(&magic, bytes.ptr(), 4);
	uint16_t format = 0;
	memcpy(&format, bytes.ptr() + 4, 2);
	if (magic != p_magic || format != FILE_FORMAT || stored != checksum(bytes.ptr(), body)) {
		return ERR_FILE_CORRUPT;
	}
	r_bytes.resize(body - 6);
	memcpy(r_bytes.ptr(), bytes.ptr() + 6, body - 6);
	return OK;
}

Error PlanetNetServer::save_world() {
	ERR_FAIL_COND_V_MSG(world_path.is_empty(), ERR_UNCONFIGURED, "Set world_path before saving.");
	Error err = DirAccess::make_dir_recursive_absolute(world_path);
	if (err != OK && err != ERR_ALREADY_EXISTS) {
		return err;
	}
	err = OK;

	HashMap<uint32_t, LocalVector<uint64_t>> by_region;
	for (const KeyValue<uint64_t, Entity> &E : entities) {
		if (E.value.persistent) {
			by_region[regions.key_of(E.value.state.position)].push_back(E.key);
		}
	}
	// A region with changes but no entities still needs its file.
	for (const KeyValue<uint32_t, LocalVector<WorldChange>> &J : journal) {
		if (!by_region.has(J.key)) {
			by_region.insert(J.key, LocalVector<uint64_t>());
		}
	}
	for (const KeyValue<uint32_t, LocalVector<uint64_t>> &R : by_region) {
		Writer w;
		w.u32(MAGIC_REGION);
		w.u16(FILE_FORMAT);
		w.u32(R.key);
		w.u32(R.value.size());
		for (const uint64_t id : R.value) {
			const Entity &e = entities[id];
			w.u64(id);
			w.u16(e.state.type);
			w.u64(e.state.frame);
			write_state(w, e.state);
		}
		const LocalVector<WorldChange> *changes = journal.getptr(R.key);
		w.u32(changes != nullptr ? changes->size() : 0);
		if (changes != nullptr) {
			for (const WorldChange &c : *changes) {
				w.u64(c.id);
				w.f64(double(c.point.x));
				w.f64(double(c.point.y));
				w.f64(double(c.point.z));
				w.u16(uint16_t(c.data.size()));
				for (int i = 0; i < c.data.size(); ++i) {
					w.u8(c.data[i]);
				}
			}
		}
		const Error e = _write_file(region_file(R.key), w);
		err = err == OK ? e : err;
	}
	// Regions that emptied since the last save lose their files, or their entities would come back.
	for (const uint32_t key : saved_regions) {
		if (!by_region.has(key)) {
			DirAccess::remove_absolute(world_path.path_join(region_file(key)));
		}
	}
	saved_regions.clear();
	for (const KeyValue<uint32_t, LocalVector<uint64_t>> &R : by_region) {
		saved_regions.insert(R.key);
	}

	Writer p;
	p.u32(MAGIC_PLAYERS);
	p.u16(FILE_FORMAT);
	p.u32(players.size());
	for (const KeyValue<String, PlayerRecord> &P : players) {
		const CharString key = P.key.utf8();
		p.u16(uint16_t(key.length()));
		for (int i = 0; i < key.length(); ++i) {
			p.u8(uint8_t(key[i]));
		}
		p.u64(P.value.entity);
		// Connected players are saved where they are now, not where they logged in.
		const Entity *live = P.value.online ? entities.getptr(P.value.entity) : nullptr;
		write_state(p, live != nullptr ? live->state : P.value.state);
	}
	const Error pe = _write_file("players.bin", p);
	err = err == OK ? pe : err;

	Writer h;
	h.u32(MAGIC_WORLD);
	h.u16(FILE_FORMAT);
	h.u16(server_id);
	h.u64(next_entity);
	const Error he = _write_file("world.bin", h);
	return err == OK ? he : err;
}

Error PlanetNetServer::load_world() {
	ERR_FAIL_COND_V_MSG(world_path.is_empty(), ERR_UNCONFIGURED, "Set world_path before loading.");
	ERR_FAIL_COND_V_MSG(!clients.is_empty(), ERR_BUSY, "Load the world before clients connect.");
	entities.clear();
	region_index.clear();
	players.clear();
	saved_regions.clear();
	journal.clear();
	regions.configure(planet_radius, region_size);
	int change_count = 0;

	int region_count = 0;
	int entity_count = 0;
	PackedStringArray skipped;
	Error result = OK;

	LocalVector<uint8_t> bytes;
	if (_read_file("world.bin", MAGIC_WORLD, bytes) == OK) {
		Reader r(bytes.ptr(), bytes.size());
		r.u16(); // the id of the server that saved it; ids keep their own
		const uint64_t saved_next = r.u64();
		if (r.ok()) {
			next_entity = MAX(next_entity, saved_next);
		}
	}

	if (DirAccess::dir_exists_absolute(world_path)) {
		for (const String &name : DirAccess::get_files_at(world_path)) {
			if (!name.begins_with("region_") || !name.ends_with(".bin")) {
				continue;
			}
			const uint32_t key = uint32_t(name.trim_prefix("region_").trim_suffix(".bin").hex_to_int());
			// Known on disk either way, so the next save rewrites or removes it.
			saved_regions.insert(key);
			Error e = _read_file(name, MAGIC_REGION, bytes);
			if (e == OK) {
				Reader r(bytes.ptr(), bytes.size());
				r.u32(); // region key, also in the name
				const uint32_t n = r.u32();
				LocalVector<EntityState> loaded;
				for (uint32_t i = 0; i < n && r.ok(); ++i) {
					EntityState s;
					s.id = r.u64();
					s.type = r.u16();
					s.frame = r.u64();
					read_state(r, s);
					loaded.push_back(s);
				}
				const uint32_t nc = r.u32();
				LocalVector<WorldChange> changes;
				for (uint32_t i = 0; i < nc && r.ok(); ++i) {
					WorldChange c;
					c.id = r.u64();
					c.point.x = r.f64();
					c.point.y = r.f64();
					c.point.z = r.f64();
					const uint16_t len = r.u16();
					c.data.resize(len);
					for (uint16_t k = 0; k < len; ++k) {
						c.data.write[k] = r.u8();
					}
					changes.push_back(c);
				}
				if (!r.ok()) {
					e = ERR_FILE_CORRUPT;
				} else {
					for (const EntityState &s : loaded) {
						if (_create_with_id(s.id, s.type, s.position) != 0) {
							Entity &ent = entities[s.id];
							ent.state = s;
							++entity_count;
						}
					}
					for (const WorldChange &c : changes) {
						journal[regions.key_of(c.point)].push_back(c);
						if ((c.id >> ENTITY_SERVER_SHIFT) == server_id || (c.id >> ENTITY_SERVER_SHIFT) == 0) {
							next_change = MAX(next_change, (c.id & ((uint64_t(1) << ENTITY_SERVER_SHIFT) - 1)) + 1);
						}
						++change_count;
					}
					++region_count;
				}
			}
			if (e != OK) {
				skipped.push_back(name);
				result = ERR_FILE_CORRUPT;
			}
		}
	}

	int player_count = 0;
	const Error pe = _read_file("players.bin", MAGIC_PLAYERS, bytes);
	if (pe == OK) {
		Reader r(bytes.ptr(), bytes.size());
		const uint32_t n = r.u32();
		for (uint32_t i = 0; i < n && r.ok(); ++i) {
			const uint16_t len = r.u16();
			CharString key_utf8;
			key_utf8.resize_uninitialized(len + 1);
			for (uint16_t k = 0; k < len; ++k) {
				key_utf8.ptrw()[k] = char(r.u8());
			}
			key_utf8.ptrw()[len] = 0;
			PlayerRecord rec;
			rec.entity = r.u64();
			read_state(r, rec.state);
			rec.state.id = rec.entity;
			rec.state.type = ENTITY_TYPE_PLAYER;
			if (r.ok()) {
				players.insert(String::utf8(key_utf8.get_data(), len), rec);
				++player_count;
				if ((rec.entity >> ENTITY_SERVER_SHIFT) == server_id) {
					next_entity = MAX(next_entity, (rec.entity & ((uint64_t(1) << ENTITY_SERVER_SHIFT) - 1)) + 1);
				}
			}
		}
		if (!r.ok()) {
			skipped.push_back("players.bin");
			result = ERR_FILE_CORRUPT;
		}
	} else if (pe != ERR_FILE_NOT_FOUND) {
		skipped.push_back("players.bin");
		result = ERR_FILE_CORRUPT;
	}

	last_load_report = Dictionary();
	last_load_report["regions"] = region_count;
	last_load_report["entities"] = entity_count;
	last_load_report["players"] = player_count;
	last_load_report["world_changes"] = change_count;
	last_load_report["skipped"] = skipped;
	return result;
}

Error PlanetNetServer::save_regions(const PackedInt32Array &p_keys, bool p_unload) {
	ERR_FAIL_COND_V_MSG(world_path.is_empty(), ERR_UNCONFIGURED, "Set world_path before saving.");
	Error err = DirAccess::make_dir_recursive_absolute(world_path);
	if (err != OK && err != ERR_ALREADY_EXISTS) {
		return err;
	}
	err = OK;
	for (int i = 0; i < p_keys.size(); ++i) {
		const uint32_t key = uint32_t(p_keys[i]);
		LocalVector<uint64_t> ids;
		const LocalVector<uint64_t> *in_region = region_index.getptr(key);
		if (in_region != nullptr) {
			for (const uint64_t id : *in_region) {
				const Entity &e = entities[id];
				if (e.persistent && !e.mirror && e.state.type != ENTITY_TYPE_PLAYER) {
					ids.push_back(id);
				}
			}
		}
		const LocalVector<WorldChange> *changes = journal.getptr(key);
		if (ids.is_empty() && (changes == nullptr || changes->is_empty())) {
			if (saved_regions.has(key) || FileAccess::exists(world_path.path_join(region_file(key)))) {
				DirAccess::remove_absolute(world_path.path_join(region_file(key)));
			}
			saved_regions.erase(key);
		} else {
			Writer w;
			w.u32(MAGIC_REGION);
			w.u16(FILE_FORMAT);
			w.u32(key);
			w.u32(ids.size());
			for (const uint64_t id : ids) {
				const Entity &e = entities[id];
				w.u64(id);
				w.u16(e.state.type);
				w.u64(e.state.frame);
				write_state(w, e.state);
			}
			w.u32(changes != nullptr ? changes->size() : 0);
			if (changes != nullptr) {
				for (const WorldChange &c : *changes) {
					w.u64(c.id);
					w.f64(double(c.point.x));
					w.f64(double(c.point.y));
					w.f64(double(c.point.z));
					w.u16(uint16_t(c.data.size()));
					for (int k = 0; k < c.data.size(); ++k) {
						w.u8(c.data[k]);
					}
				}
			}
			const Error e = _write_file(region_file(key), w);
			err = err == OK ? e : err;
			saved_regions.insert(key);
		}
		if (p_unload) {
			for (const uint64_t id : ids) {
				destroy_entity(int64_t(id));
			}
			journal.erase(key);
			saved_regions.erase(key);
			for (KeyValue<int, Client> &C : clients) {
				C.value.journal_regions.erase(key);
			}
		}
	}
	return err;
}

PackedInt64Array PlanetNetServer::load_regions(const PackedInt32Array &p_keys) {
	PackedInt64Array out;
	LocalVector<uint8_t> bytes;
	for (int i = 0; i < p_keys.size(); ++i) {
		const uint32_t key = uint32_t(p_keys[i]);
		if (_read_file(region_file(key), MAGIC_REGION, bytes) != OK) {
			continue;
		}
		saved_regions.insert(key);
		Reader r(bytes.ptr(), bytes.size());
		r.u32();
		const uint32_t n = r.u32();
		for (uint32_t k = 0; k < n && r.ok(); ++k) {
			EntityState st;
			st.id = r.u64();
			st.type = r.u16();
			st.frame = r.u64();
			read_state(r, st);
			if (!r.ok()) {
				break;
			}
			Entity *e = entities.getptr(st.id);
			if (e != nullptr && !e->mirror) {
				continue;
			}
			if (e == nullptr) {
				if (_create_with_id(st.id, st.type, st.position) == 0) {
					continue;
				}
				e = entities.getptr(st.id);
			}
			e->state = st;
			e->mirror = false;
			e->persistent = true;
			out.push_back(int64_t(st.id));
		}
		const uint32_t nc = r.u32();
		for (uint32_t k = 0; k < nc && r.ok(); ++k) {
			WorldChange c;
			c.id = r.u64();
			c.point.x = r.f64();
			c.point.y = r.f64();
			c.point.z = r.f64();
			const uint16_t len = r.u16();
			c.data.resize(len);
			for (uint16_t b = 0; b < len; ++b) {
				c.data.write[b] = r.u8();
			}
			if (r.ok()) {
				add_world_change(int64_t(c.id), c.point, c.data);
			}
		}
	}
	return out;
}

void PlanetNetServer::set_entity_persistent(int64_t p_id, bool p_persistent) {
	Entity *e = entities.getptr(uint64_t(p_id));
	ERR_FAIL_NULL(e);
	e->persistent = p_persistent;
}

bool PlanetNetServer::is_entity_persistent(int64_t p_id) const {
	const Entity *e = entities.getptr(uint64_t(p_id));
	return e != nullptr && e->persistent;
}

PackedStringArray PlanetNetServer::get_player_keys() const {
	PackedStringArray keys;
	for (const KeyValue<String, PlayerRecord> &P : players) {
		keys.push_back(P.key);
	}
	return keys;
}

int64_t PlanetNetServer::get_player_entity(const String &p_key) const {
	const PlayerRecord *rec = players.getptr(p_key);
	return rec != nullptr ? int64_t(rec->entity) : 0;
}

Vector3 PlanetNetServer::get_player_position(const String &p_key) const {
	const PlayerRecord *rec = players.getptr(p_key);
	if (rec == nullptr) {
		return Vector3();
	}
	const Entity *live = rec->online ? entities.getptr(rec->entity) : nullptr;
	return live != nullptr ? live->state.position : rec->state.position;
}

void PlanetNetServer::_bind_methods() {
	ClassDB::bind_method(D_METHOD("listen", "port", "max_clients"), &PlanetNetServer::listen, DEFVAL(64));
	ClassDB::bind_method(D_METHOD("stop"), &PlanetNetServer::stop);
	ClassDB::bind_method(D_METHOD("is_listening"), &PlanetNetServer::is_listening);
	ClassDB::bind_method(D_METHOD("get_port"), &PlanetNetServer::get_port);
	ClassDB::bind_method(D_METHOD("poll", "delta"), &PlanetNetServer::poll);
	ClassDB::bind_method(D_METHOD("set_link_conditions", "latency_ms", "jitter_ms", "loss"), &PlanetNetServer::set_link_conditions);

	ClassDB::bind_method(D_METHOD("set_server_id", "id"), &PlanetNetServer::set_server_id);
	ClassDB::bind_method(D_METHOD("get_server_id"), &PlanetNetServer::get_server_id);
	ClassDB::bind_method(D_METHOD("set_planet_radius", "radius"), &PlanetNetServer::set_planet_radius);
	ClassDB::bind_method(D_METHOD("get_planet_radius"), &PlanetNetServer::get_planet_radius);
	ClassDB::bind_method(D_METHOD("set_region_size", "size"), &PlanetNetServer::set_region_size);
	ClassDB::bind_method(D_METHOD("get_region_size"), &PlanetNetServer::get_region_size);
	ClassDB::bind_method(D_METHOD("set_interest_radius", "radius"), &PlanetNetServer::set_interest_radius);
	ClassDB::bind_method(D_METHOD("get_interest_radius"), &PlanetNetServer::get_interest_radius);
	ClassDB::bind_method(D_METHOD("set_client_budget", "bytes_per_second"), &PlanetNetServer::set_client_budget);
	ClassDB::bind_method(D_METHOD("get_client_budget"), &PlanetNetServer::get_client_budget);
	ClassDB::bind_method(D_METHOD("set_delta_enabled", "enabled"), &PlanetNetServer::set_delta_enabled);
	ClassDB::bind_method(D_METHOD("is_delta_enabled"), &PlanetNetServer::is_delta_enabled);
	ClassDB::bind_method(D_METHOD("set_field", "field"), &PlanetNetServer::set_field);
	ClassDB::bind_method(D_METHOD("get_field"), &PlanetNetServer::get_field);
	ClassDB::bind_method(D_METHOD("set_physics_space", "space"), &PlanetNetServer::set_physics_space);
	ClassDB::bind_method(D_METHOD("get_physics_space"), &PlanetNetServer::get_physics_space);
	ClassDB::bind_method(D_METHOD("set_collision_mask", "mask"), &PlanetNetServer::set_collision_mask);
	ClassDB::bind_method(D_METHOD("get_collision_mask"), &PlanetNetServer::get_collision_mask);
	ClassDB::bind_method(D_METHOD("add_exclude", "body"), &PlanetNetServer::add_exclude);
	ClassDB::bind_method(D_METHOD("clear_excludes"), &PlanetNetServer::clear_excludes);
	ClassDB::bind_method(D_METHOD("set_walk_speed", "speed"), &PlanetNetServer::set_walk_speed);
	ClassDB::bind_method(D_METHOD("get_walk_speed"), &PlanetNetServer::get_walk_speed);
	ClassDB::bind_method(D_METHOD("set_allow_teleport", "allow"), &PlanetNetServer::set_allow_teleport);
	ClassDB::bind_method(D_METHOD("get_allow_teleport"), &PlanetNetServer::get_allow_teleport);
	ClassDB::bind_method(D_METHOD("get_entity_walk_mode", "id"), &PlanetNetServer::get_entity_walk_mode);
	ClassDB::bind_method(D_METHOD("get_entity_stamina", "id"), &PlanetNetServer::get_entity_stamina);
	ClassDB::bind_method(D_METHOD("is_entity_invulnerable", "id"), &PlanetNetServer::is_entity_invulnerable);
	ClassDB::bind_method(D_METHOD("add_carve", "centre", "radius"), &PlanetNetServer::add_carve);
	ClassDB::bind_method(D_METHOD("clear_carves"), &PlanetNetServer::clear_carves);
	ClassDB::bind_method(D_METHOD("add_shell", "centre", "inner_radius", "outer_radius"), &PlanetNetServer::add_shell);
	ClassDB::bind_method(D_METHOD("clear_shells"), &PlanetNetServer::clear_shells);
	ClassDB::bind_method(D_METHOD("get_carve_count"), &PlanetNetServer::get_carve_count);
	ClassDB::bind_method(D_METHOD("get_ground_radius", "direction"), &PlanetNetServer::get_ground_radius);
	ClassDB::bind_method(D_METHOD("set_spawn_direction", "direction"), &PlanetNetServer::set_spawn_direction);
	ClassDB::bind_method(D_METHOD("get_spawn_direction"), &PlanetNetServer::get_spawn_direction);
	ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "spawn_direction"), "set_spawn_direction", "get_spawn_direction");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "server_id", PROPERTY_HINT_RANGE, "1,65535"), "set_server_id", "get_server_id");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "planet_radius", PROPERTY_HINT_NONE, "suffix:m"), "set_planet_radius", "get_planet_radius");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "region_size", PROPERTY_HINT_NONE, "suffix:m"), "set_region_size", "get_region_size");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "interest_radius", PROPERTY_HINT_NONE, "suffix:m"), "set_interest_radius", "get_interest_radius");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "client_budget", PROPERTY_HINT_NONE, "suffix:B/s"), "set_client_budget", "get_client_budget");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "delta_enabled"), "set_delta_enabled", "is_delta_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "field", PROPERTY_HINT_RESOURCE_TYPE, "PlanetField3D"), "set_field", "get_field");
	ADD_PROPERTY(PropertyInfo(Variant::RID, "physics_space"), "set_physics_space", "get_physics_space");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "collision_mask", PROPERTY_HINT_LAYERS_3D_PHYSICS), "set_collision_mask", "get_collision_mask");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "walk_speed", PROPERTY_HINT_NONE, "suffix:m/s"), "set_walk_speed", "get_walk_speed");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "allow_teleport"), "set_allow_teleport", "get_allow_teleport");

	ClassDB::bind_method(D_METHOD("get_tick"), &PlanetNetServer::get_tick);
	ClassDB::bind_method(D_METHOD("get_time_ticks"), &PlanetNetServer::get_time_ticks);
	ClassDB::bind_method(D_METHOD("create_entity", "type", "position"), &PlanetNetServer::create_entity);
	ClassDB::bind_method(D_METHOD("destroy_entity", "id"), &PlanetNetServer::destroy_entity);
	ClassDB::bind_method(D_METHOD("has_entity", "id"), &PlanetNetServer::has_entity);
	ClassDB::bind_method(D_METHOD("get_entity_ids"), &PlanetNetServer::get_entity_ids);
	ClassDB::bind_method(D_METHOD("get_entity_position", "id"), &PlanetNetServer::get_entity_position);
	ClassDB::bind_method(D_METHOD("set_entity_position", "id", "position"), &PlanetNetServer::set_entity_position);
	ClassDB::bind_method(D_METHOD("set_entity_state", "id", "position", "rotation", "velocity"), &PlanetNetServer::set_entity_state);
	ClassDB::bind_method(D_METHOD("get_entity_position_at", "id", "tick"), &PlanetNetServer::get_entity_position_at);
	ClassDB::bind_method(D_METHOD("get_entity_owner", "id"), &PlanetNetServer::get_entity_owner);
	ClassDB::bind_method(D_METHOD("get_region_of", "position"), &PlanetNetServer::get_region_of);
	ClassDB::bind_method(D_METHOD("get_region_centre", "key"), &PlanetNetServer::get_region_centre);
	ClassDB::bind_method(D_METHOD("set_volume_cell", "size"), &PlanetNetServer::set_volume_cell);
	ClassDB::bind_method(D_METHOD("expect_player", "key", "position", "noclip"), &PlanetNetServer::expect_player);
	ClassDB::bind_method(D_METHOD("get_volume_cell"), &PlanetNetServer::get_volume_cell);
	ClassDB::bind_method(D_METHOD("get_client_entity", "peer"), &PlanetNetServer::get_client_entity);
	ClassDB::bind_method(D_METHOD("get_client_peers"), &PlanetNetServer::get_client_peers);
	ClassDB::bind_method(D_METHOD("get_client_view", "peer"), &PlanetNetServer::get_client_view);
	ClassDB::bind_method(D_METHOD("get_stats"), &PlanetNetServer::get_stats);
	ClassDB::bind_method(D_METHOD("get_client_stats", "peer"), &PlanetNetServer::get_client_stats);
	ClassDB::bind_method(D_METHOD("get_client_applied", "peer", "tick"), &PlanetNetServer::get_client_applied);

	ClassDB::bind_method(D_METHOD("set_world_path", "path"), &PlanetNetServer::set_world_path);
	ClassDB::bind_method(D_METHOD("get_world_path"), &PlanetNetServer::get_world_path);
	ClassDB::bind_method(D_METHOD("set_autosave_interval", "seconds"), &PlanetNetServer::set_autosave_interval);
	ClassDB::bind_method(D_METHOD("get_autosave_interval"), &PlanetNetServer::get_autosave_interval);
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "world_path", PROPERTY_HINT_DIR), "set_world_path", "get_world_path");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "autosave_interval", PROPERTY_HINT_RANGE, "0,3600,0.1,suffix:s"), "set_autosave_interval", "get_autosave_interval");
	ClassDB::bind_method(D_METHOD("save_world"), &PlanetNetServer::save_world);
	ClassDB::bind_method(D_METHOD("load_world"), &PlanetNetServer::load_world);
	ClassDB::bind_method(D_METHOD("get_last_load_report"), &PlanetNetServer::get_last_load_report);
	ClassDB::bind_method(D_METHOD("set_entity_persistent", "id", "persistent"), &PlanetNetServer::set_entity_persistent);
	ClassDB::bind_method(D_METHOD("is_entity_persistent", "id"), &PlanetNetServer::is_entity_persistent);
	ClassDB::bind_method(D_METHOD("get_player_keys"), &PlanetNetServer::get_player_keys);
	ClassDB::bind_method(D_METHOD("get_player_entity", "key"), &PlanetNetServer::get_player_entity);
	ClassDB::bind_method(D_METHOD("get_player_position", "key"), &PlanetNetServer::get_player_position);

	ADD_SIGNAL(MethodInfo("client_connected", PropertyInfo(Variant::INT, "peer"), PropertyInfo(Variant::INT, "entity_id")));
	ADD_SIGNAL(MethodInfo("hit", PropertyInfo(Variant::DICTIONARY, "hit")));
	ADD_SIGNAL(MethodInfo("cast", PropertyInfo(Variant::DICTIONARY, "cast")));
	ADD_SIGNAL(MethodInfo("entity_died", PropertyInfo(Variant::INT, "id")));
	ClassDB::bind_method(D_METHOD("set_entity_health", "id", "health_max"), &PlanetNetServer::set_entity_health);
	ClassDB::bind_method(D_METHOD("set_solid_type", "type", "radius"), &PlanetNetServer::set_solid_type);
	ClassDB::bind_method(D_METHOD("get_solid_types"), &PlanetNetServer::get_solid_types);
	ClassDB::bind_method(D_METHOD("set_bodied_type", "type", "on"), &PlanetNetServer::set_bodied_type, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("is_bodied_type", "type"), &PlanetNetServer::is_bodied_type);
	ClassDB::bind_static_method("PlanetNetServer", D_METHOD("pack_body", "half_length", "radius", "height", "head", "middle"), &PlanetNetServer::pack_body, DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("set_zone_source", "source"), &PlanetNetServer::set_zone_source);
	ClassDB::bind_method(D_METHOD("get_zone_source"), &PlanetNetServer::get_zone_source);
	ClassDB::bind_method(D_METHOD("get_entity_rotation_at", "id", "tick"), &PlanetNetServer::get_entity_rotation_at);
	ClassDB::bind_method(D_METHOD("get_entity_zones_at", "id", "tick"), &PlanetNetServer::get_entity_zones_at);
	ClassDB::bind_method(D_METHOD("set_body_part", "part", "soaks", "worth"), &PlanetNetServer::set_body_part);
	ClassDB::bind_method(D_METHOD("shot_through", "zones", "from", "to", "pierce"), &PlanetNetServer::shot_through);
	ClassDB::bind_method(D_METHOD("set_turn_rate", "rate"), &PlanetNetServer::set_turn_rate);
	ClassDB::bind_method(D_METHOD("get_turn_rate"), &PlanetNetServer::get_turn_rate);
	ClassDB::bind_method(D_METHOD("get_entity_health", "id"), &PlanetNetServer::get_entity_health);
	ClassDB::bind_method(D_METHOD("get_entity_health_max", "id"), &PlanetNetServer::get_entity_health_max);
	ClassDB::bind_method(D_METHOD("get_entity_action", "id"), &PlanetNetServer::get_entity_action);
	ClassDB::bind_method(D_METHOD("get_entity_poise", "id"), &PlanetNetServer::get_entity_poise);
	ClassDB::bind_method(D_METHOD("create_npc", "type", "position"), &PlanetNetServer::create_npc);
	ClassDB::bind_method(D_METHOD("set_entity_input", "id", "move", "yaw", "buttons", "abilities", "aim"), &PlanetNetServer::set_entity_input, DEFVAL(0), DEFVAL(Vector3()));
	ClassDB::bind_method(D_METHOD("get_entity_walker", "id"), &PlanetNetServer::get_entity_walker);
	ClassDB::bind_method(D_METHOD("set_entity_team", "id", "team"), &PlanetNetServer::set_entity_team);
	ClassDB::bind_method(D_METHOD("send_message", "peer", "channel", "text"), &PlanetNetServer::send_message);
	ClassDB::bind_method(D_METHOD("send_data", "peer", "kind", "bytes"), &PlanetNetServer::send_data);
	ClassDB::bind_method(D_METHOD("broadcast_message", "channel", "text"), &PlanetNetServer::broadcast_message);
	ClassDB::bind_method(D_METHOD("get_entity_peer", "id"), &PlanetNetServer::get_entity_peer);
	ClassDB::bind_method(D_METHOD("set_epoch", "unix_seconds"), &PlanetNetServer::set_epoch);
	ClassDB::bind_method(D_METHOD("get_epoch"), &PlanetNetServer::get_epoch);
	ClassDB::bind_method(D_METHOD("slew_epoch", "unix_seconds"), &PlanetNetServer::slew_epoch);
	ClassDB::bind_method(D_METHOD("export_entities", "ids"), &PlanetNetServer::export_entities);
	ClassDB::bind_method(D_METHOD("import_entities", "bytes", "mirror", "transform"), &PlanetNetServer::import_entities, DEFVAL(Transform3D()));
	ClassDB::bind_method(D_METHOD("is_entity_mirror", "id"), &PlanetNetServer::is_entity_mirror);
	ClassDB::bind_method(D_METHOD("is_entity_awaiting", "id"), &PlanetNetServer::is_entity_awaiting);
	ClassDB::bind_method(D_METHOD("detach_client", "peer"), &PlanetNetServer::detach_client);
	ClassDB::bind_method(D_METHOD("send_transfer", "peer", "address", "port"), &PlanetNetServer::send_transfer);
	ClassDB::bind_method(D_METHOD("is_client_standby", "peer"), &PlanetNetServer::is_client_standby);
	ClassDB::bind_method(D_METHOD("get_client_input_count", "peer"), &PlanetNetServer::get_client_input_count);
	ClassDB::bind_method(D_METHOD("get_client_key", "peer"), &PlanetNetServer::get_client_key);
	ClassDB::bind_method(D_METHOD("strike", "attacker", "target", "at", "parts"), &PlanetNetServer::strike, DEFVAL(PackedInt32Array()));
	ClassDB::bind_method(D_METHOD("strike_with", "attacker", "target", "at", "move", "power"), &PlanetNetServer::strike_with, DEFVAL(1.0));
	ClassDB::bind_method(D_METHOD("relay_hit", "hit"), &PlanetNetServer::relay_hit);
	ClassDB::bind_method(D_METHOD("set_entity_noclip", "id", "on"), &PlanetNetServer::set_entity_noclip);
	ClassDB::bind_method(D_METHOD("is_entity_noclip", "id"), &PlanetNetServer::is_entity_noclip);
	ADD_SIGNAL(MethodInfo("teleport_requested", PropertyInfo(Variant::INT, "entity_id"), PropertyInfo(Variant::VECTOR3, "point")));
	ClassDB::bind_method(D_METHOD("set_space", "space"), &PlanetNetServer::set_space);
	ClassDB::bind_method(D_METHOD("get_space"), &PlanetNetServer::get_space);
	ClassDB::bind_method(D_METHOD("set_use_terrain", "use"), &PlanetNetServer::set_use_terrain);
	ClassDB::bind_method(D_METHOD("set_water", "on"), &PlanetNetServer::set_water);
	ClassDB::bind_method(D_METHOD("get_water"), &PlanetNetServer::get_water);
	ClassDB::bind_method(D_METHOD("set_sky_shift", "offset", "from_tick", "before"), &PlanetNetServer::set_sky_shift);
	ClassDB::bind_method(D_METHOD("set_entity_sea", "id", "rough"), &PlanetNetServer::set_entity_sea);
	ClassDB::bind_method(D_METHOD("water_over", "point", "rough"), &PlanetNetServer::water_over);
	ClassDB::bind_method(D_METHOD("water_column", "point", "rough"), &PlanetNetServer::water_column);
	ClassDB::bind_method(D_METHOD("set_float_type", "type", "shape"), &PlanetNetServer::set_float_type);
	ClassDB::bind_method(D_METHOD("set_float_stick", "id", "stick"), &PlanetNetServer::set_float_stick);
	ClassDB::bind_method(D_METHOD("shove_float", "id", "velocity"), &PlanetNetServer::shove_float);
	ClassDB::bind_method(D_METHOD("get_entity_type", "id"), &PlanetNetServer::get_entity_type);
	ClassDB::bind_method(D_METHOD("get_entity_rotation", "id"), &PlanetNetServer::get_entity_rotation);
	ClassDB::bind_method(D_METHOD("get_entity_deck", "id"), &PlanetNetServer::get_entity_deck);
	ClassDB::bind_method(D_METHOD("is_entity_helm", "id"), &PlanetNetServer::is_entity_helm);
	ClassDB::bind_method(D_METHOD("get_entity_stick", "id"), &PlanetNetServer::get_entity_stick);
	ClassDB::bind_method(D_METHOD("get_deck_riders", "id"), &PlanetNetServer::get_deck_riders);
	ClassDB::bind_method(D_METHOD("get_entity_berth", "id"), &PlanetNetServer::get_entity_berth);
	ClassDB::bind_method(D_METHOD("put_aboard", "id", "vessel", "berth"), &PlanetNetServer::put_aboard);
	ClassDB::bind_method(D_METHOD("get_vessel", "id"), &PlanetNetServer::get_vessel);
	ClassDB::bind_method(D_METHOD("get_use_terrain"), &PlanetNetServer::get_use_terrain);
	ClassDB::bind_method(D_METHOD("set_uniform_down", "down"), &PlanetNetServer::set_uniform_down);
	ClassDB::bind_method(D_METHOD("set_gravity", "metres_per_second_squared"), &PlanetNetServer::set_gravity);
	ClassDB::bind_method(D_METHOD("get_gravity"), &PlanetNetServer::get_gravity);
	ClassDB::bind_method(D_METHOD("get_uniform_down"), &PlanetNetServer::get_uniform_down);
	ClassDB::bind_method(D_METHOD("save_regions", "keys", "unload"), &PlanetNetServer::save_regions);
	ClassDB::bind_method(D_METHOD("load_regions", "keys"), &PlanetNetServer::load_regions);
	ClassDB::bind_method(D_METHOD("add_world_change", "id", "point", "data"), &PlanetNetServer::add_world_change);
	ClassDB::bind_method(D_METHOD("get_entities_in_region", "key"), &PlanetNetServer::get_entities_in_region);
	ADD_SIGNAL(MethodInfo("mirror_struck", PropertyInfo(Variant::INT, "attacker"), PropertyInfo(Variant::INT, "target"), PropertyInfo(Variant::VECTOR3, "at"), PropertyInfo(Variant::PACKED_INT32_ARRAY, "parts")));
	ADD_SIGNAL(MethodInfo("command_received", PropertyInfo(Variant::INT, "peer"), PropertyInfo(Variant::INT, "entity_id"), PropertyInfo(Variant::STRING, "line")));
	BIND_CONSTANT(MESSAGE_INFO);
	BIND_CONSTANT(MESSAGE_ERROR);
	BIND_CONSTANT(MESSAGE_CHAT);
	BIND_CONSTANT(MESSAGE_SYSTEM);
	ClassDB::bind_method(D_METHOD("set_entity_awareness", "id", "level"), &PlanetNetServer::set_entity_awareness);
	ClassDB::bind_method(D_METHOD("get_entity_awareness", "id"), &PlanetNetServer::get_entity_awareness);
	ClassDB::bind_method(D_METHOD("get_entity_team", "id"), &PlanetNetServer::get_entity_team);
	BIND_CONSTANT(TEAM_PLAYERS);
	BIND_CONSTANT(TEAM_ENEMIES);
	ClassDB::bind_method(D_METHOD("set_max_rewind_ticks", "ticks"), &PlanetNetServer::set_max_rewind_ticks);
	ClassDB::bind_method(D_METHOD("get_max_rewind_ticks"), &PlanetNetServer::get_max_rewind_ticks);
	ADD_PROPERTY(PropertyInfo(Variant::INT, "max_rewind_ticks"), "set_max_rewind_ticks", "get_max_rewind_ticks");
	ClassDB::bind_method(D_METHOD("get_entity_combat", "id"), &PlanetNetServer::get_entity_combat);
	ClassDB::bind_method(D_METHOD("set_entity_loadout", "id", "moves"), &PlanetNetServer::set_entity_loadout);
	ClassDB::bind_method(D_METHOD("set_entity_weapon", "id", "weapon", "rounds", "stowed"), &PlanetNetServer::set_entity_weapon, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("set_bend", "ground_radius", "radius", "sea_radius", "fade_start", "fade_end", "relief_start", "relief_end"), &PlanetNetServer::set_bend, DEFVAL(0.0), DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("shot_path", "from", "through", "range"), &PlanetNetServer::shot_path);
	ClassDB::bind_method(D_METHOD("get_bend"), &PlanetNetServer::get_bend);
	ClassDB::bind_method(D_METHOD("set_shot_obstacles", "obstacles"), &PlanetNetServer::set_shot_obstacles);
	ClassDB::bind_method(D_METHOD("get_shot_obstacles"), &PlanetNetServer::get_shot_obstacles);
	ClassDB::bind_method(D_METHOD("set_shot_spread", "scale"), &PlanetNetServer::set_shot_spread);
	ClassDB::bind_method(D_METHOD("get_shot_spread"), &PlanetNetServer::get_shot_spread);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "shot_spread"), "set_shot_spread", "get_shot_spread");
	ClassDB::bind_method(D_METHOD("get_entity_aim", "id"), &PlanetNetServer::get_entity_aim);
	ClassDB::bind_method(D_METHOD("set_entity_look", "id", "look"), &PlanetNetServer::set_entity_look);
	ClassDB::bind_method(D_METHOD("get_entity_look", "id"), &PlanetNetServer::get_entity_look);
	ClassDB::bind_method(D_METHOD("get_entity_muzzle", "id"), &PlanetNetServer::get_entity_muzzle);
	ADD_SIGNAL(MethodInfo("shot", PropertyInfo(Variant::DICTIONARY, "shot")));
	ClassDB::bind_method(D_METHOD("set_player_hits", "on"), &PlanetNetServer::set_player_hits);
	ClassDB::bind_method(D_METHOD("get_player_hits"), &PlanetNetServer::get_player_hits);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "player_hits"), "set_player_hits", "get_player_hits");
	ADD_SIGNAL(MethodInfo("client_disconnected", PropertyInfo(Variant::INT, "peer")));
	ADD_SIGNAL(MethodInfo("world_change_requested", PropertyInfo(Variant::INT, "peer"), PropertyInfo(Variant::VECTOR3, "point"),
			PropertyInfo(Variant::PACKED_BYTE_ARRAY, "data")));
	ClassDB::bind_method(D_METHOD("commit_world_change", "point", "data"), &PlanetNetServer::commit_world_change);
	ClassDB::bind_method(D_METHOD("get_world_changes"), &PlanetNetServer::get_world_changes);
	ClassDB::bind_method(D_METHOD("get_world_change_count"), &PlanetNetServer::get_world_change_count);
	ClassDB::bind_method(D_METHOD("remove_world_changes", "ids"), &PlanetNetServer::remove_world_changes);

	BIND_CONSTANT(ENTITY_TYPE_PLAYER);
	BIND_CONSTANT(HISTORY_TICKS);
}
