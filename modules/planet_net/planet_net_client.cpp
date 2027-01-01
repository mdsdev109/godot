/**************************************************************************/
/*  planet_net_client.cpp                                                 */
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

#include "planet_net_client.h"

#include "core/object/class_db.h"

using namespace PlanetNet;

Error PlanetNetClient::connect_to_server(const String &p_address, int p_port) {
	disconnect_from_server();
	move_table_refused = false;
	peers[primary] = link().connect_to(p_address, p_port);
	if (peers[primary] == 0) {
		return ERR_CANT_CONNECT;
	}
	return OK;
}

void PlanetNetClient::disconnect_from_server() {
	const bool was = welcomed;
	links[0].close();
	links[1].close();
	peers[0] = 0;
	peers[1] = 0;
	primary = 0;
	standby_up = false;
	standby_ready = false;
	stale.clear();
	link_up = false;
	welcomed = false;
	local_entity = 0;
	clock = 0.0;
	server_time = 0.0;
	clock_valid = false;
	clock_samples.clear();
	next_clock_sample = 0;
	ping_timer = 0.0;
	smoothed_rtt = 0.0;
	lead_valid = false;
	tracked.clear();
	handles.clear();
	newest_seq = 0;
	ack_bits = 0;
	last_ack_tick = 0;
	predicting = false;
	predicted_tick = 0;
	frames.clear();
	last_confirmed_tick = 0;
	smoothing = Vector3();
	teleports_requested = 0;
	teleport_restart = false;
	carry_active = false;
	vessels.clear();
	vessels_tick = 0;
	if (was) {
		emit_signal(SNAME("disconnected"));
	}
}

void PlanetNetClient::_send_hello(PlanetNetLink &r_link, int p_peer, uint8_t p_flags) {
	Writer w;
	w.u8(MSG_HELLO);
	w.u16(PROTOCOL_VERSION);
	w.u8(p_flags);
	const CharString key = player_key.utf8();
	const int length = MIN(key.length(), 1024);
	w.u16(uint16_t(length));
	for (int i = 0; i < length; ++i) {
		w.u8(uint8_t(key[i]));
	}
	r_link.send(p_peer, CHANNEL_CONTROL, w.data(), true);
}

Error PlanetNetClient::prepare_switch(const String &p_address, int p_port) {
	ERR_FAIL_COND_V_MSG(!welcomed, ERR_UNCONFIGURED, "Connect to a server before switching.");
	if (standby_up && standby_address == p_address && standby_port == p_port) {
		return OK;
	}
	standby().close();
	standby().conditions = link().conditions;
	standby_up = false;
	standby_ready = false;
	standby_early.clear();
	standby_address = p_address;
	standby_port = p_port;
	peers[1 - primary] = standby().connect_to(p_address, p_port);
	if (peers[1 - primary] == 0) {
		return ERR_CANT_CONNECT;
	}
	standby_up = true;
	return OK;
}

void PlanetNetClient::_poll_standby() {
	if (!standby_up || !standby().is_open()) {
		return;
	}
	LocalVector<PlanetNetLink::Event> events;
	standby().poll(events);
	for (uint32_t i = 0; i < events.size(); ++i) {
		PlanetNetLink::Event &ev = events[i];
		switch (ev.kind) {
			case PlanetNetLink::EVENT_CONNECTED:
				_send_hello(standby(), peers[1 - primary], HELLO_STANDBY);
				break;
			case PlanetNetLink::EVENT_DISCONNECTED:
				standby().close();
				standby_up = false;
				standby_ready = false;
				return;
			case PlanetNetLink::EVENT_RECEIVED: {
				if (ev.data.is_empty() || ev.data[0] != MSG_WELCOME) {
					// What the world's channel brings is only ever sent to a player's own client: it overtook the
					// welcome, which is on another channel (one packet lost is enough). Kept until that is here.
					if (ev.channel == CHANNEL_WORLD) {
						standby_early.push_back(std::move(ev.data));
					}
					break; // nothing else is for a standby connection
				}
				Reader r(ev.data.ptr(), ev.data.size());
				r.u8();
				const uint16_t version = r.u16();
				const uint16_t sid = r.u16();
				const uint64_t entity = r.u64();
				const double region_radius = r.f64();
				const uint32_t region_resolution = r.u32();
				// The welcome's layout is MSG_WELCOME's (the case below): a field missing here reads every
				// one after it wrong -- the volume cell (protocol 21) once did, and switches were corrected.
				const double volume_cell = r.f64();
				const double walk_speed = r.f64();
				r.u64(); // move hash
				Transform3D carry;
				bool carried = false;
				if (entity != 0) {
					_read_space(r);
					carried = _read_carry(r, carry);
				}
				if (!r.ok() || version != PROTOCOL_VERSION) {
					standby().close();
					standby_up = false;
					standby_ready = false;
					return;
				}
				if (entity == 0) {
					standby_ready = true;
				} else {
					// The next server may be another planet's, of another size: every position it sends is an offset
					// from one of its regions. Left as they were, all there -- its people, its deer, a raft just
					// built -- was drawn kilometres off (planet-demo docs/INVARIANTS.md).
					regions.radius = region_radius;
					regions.resolution = region_resolution;
					regions.volume_cell = volume_cell;
					walker.radius = region_radius;
					walker.speed = walk_speed;
					LocalVector<LocalVector<uint8_t>> early;
					SWAP(early, standby_early);
					_promote(sid, entity, carried ? &carry : nullptr);
					for (uint32_t k = 0; k < early.size() && link().is_open(); ++k) {
						_handle(early[k]);
					}
					// What came with the welcome is the server's to us as any other: taken off the link already,
					// left here it was lost for good, reliable or not -- the sky's time, the weather put on the
					// planet and the terraformed ground, all sent as a player arrives.
					for (++i; i < events.size() && link().is_open(); ++i) {
						if (events[i].kind == PlanetNetLink::EVENT_DISCONNECTED) {
							disconnect_from_server();
							return;
						}
						if (events[i].kind == PlanetNetLink::EVENT_RECEIVED) {
							_handle(events[i].data);
						}
					}
					return;
				}
			} break;
		}
	}
}

// The next server has our player: it is the one now. Everything known carries over -- the clock (servers
// share it), the prediction (it stepped the player on the inputs sent to both), the entities (the same
// ids) -- but not the snapshot bookkeeping, which was the old server's.
bool PlanetNetClient::_read_carry(Reader &r_reader, Transform3D &r_carry) {
	if (r_reader.u8() == 0) {
		return false;
	}
	for (int i = 0; i < 3; ++i) {
		for (int j = 0; j < 3; ++j) {
			r_carry.basis.rows[i][j] = real_t(r_reader.f64());
		}
	}
	r_carry.origin.x = r_reader.f64();
	r_carry.origin.y = r_reader.f64();
	r_carry.origin.z = r_reader.f64();
	return r_reader.ok();
}

WalkerInput PlanetNetClient::_input_of(const Frame &p_frame) const {
	return carry_active && p_frame.tick < carry_until ? carry_input(p_frame.input, carry_turn) : p_frame.input;
}

void PlanetNetClient::_promote(uint16_t p_server_id, uint64_t p_entity, const Transform3D *p_carry) {
	link().close();
	peers[primary] = 0;
	primary = 1 - primary;
	standby_up = false;
	standby_ready = false;
	server_id = p_server_id;
	local_entity = p_entity;
	handles.clear();
	newest_seq = 0;
	ack_bits = 0;
	last_ack_tick = 0;
	teleports_requested = 0;
	teleport_restart = false;
	stale.clear();
	for (const KeyValue<uint64_t, Tracked> &E : tracked) {
		stale.insert(E.key);
	}
	switched_at = clock;
	++switch_count;
	_send_look();
	vessels_tick = 0; // the next word of them is this server's
	if (p_carry != nullptr) {
		HashSet<uint64_t> kept;
		// Into another zone (planet-demo docs/SYSTEM_WORLD.md, "Zone moves"): the new server has our player
		// where the old one did, carried into its frame; so is everything we predicted, and our inputs up to
		// now are replayed turned, as the server applies them -- the switch costs no correction.
		const Basis turn = p_carry->basis.orthonormalized();
		// With what it stands on, which comes too (planet-demo docs/SHIPS.md).
		predicted = carry_state(predicted, *p_carry, true);
		for (Frame &f : frames) {
			f.state = carry_state(f.state, *p_carry, true);
		}
		const Quaternion turn_q = turn.get_quaternion();
		for (KeyValue<uint64_t, VesselTrack> &V : vessels) {
			for (Vessel &v : V.value.ticks) {
				carry_vessel(v, *p_carry);
			}
			V.value.off = turn.xform(V.value.off);
			V.value.off_turn = (turn_q * V.value.off_turn * turn_q.inverse()).normalized();
		}
		// It and everyone on it are the same there, by the same ids: their states moved into the new frame, and kept
		// until the new server has said. Nothing else of the old zone's is.
		for (KeyValue<uint64_t, Tracked> &E : tracked) {
			if (E.value.samples.is_empty()) {
				continue;
			}
			const EntityState &newest = E.value.samples[E.value.samples.size() - 1].state;
			const bool aboard = newest.frame != 0 && newest.frame == predicted.deck;
			if (predicted.deck == 0 || (E.key != predicted.deck && !aboard)) {
				continue;
			}
			for (Sample &sample : E.value.samples) {
				if (sample.state.frame == 0) {
					sample.state.position = p_carry->xform(sample.state.position);
					sample.state.velocity = turn.xform(sample.state.velocity);
					sample.state.rotation = (turn_q * sample.state.rotation).normalized();
				}
			}
			kept.insert(E.key);
		}
		smoothing = turn.xform(smoothing);
		carry_active = true;
		carry_turn = turn;
		carry_until = predicted_tick + 1;
		Writer w;
		w.u8(MSG_REFRAME);
		w.u32(carry_until);
		link().send(peers[primary], CHANNEL_CONTROL, w.data(), true);
		// What the old server showed us is in the old frame: gone at once, not drawn a second and a half
		// in the wrong place.
		for (const uint64_t id : stale) {
			if (id != local_entity && !kept.has(id)) {
				tracked.erase(id);
			}
		}
		stale.clear();
		for (const uint64_t id : kept) {
			stale.insert(id);
		}
		emit_signal(SNAME("carried"), *p_carry);
	}
	emit_signal(SNAME("switched"), int(p_server_id));
}

void PlanetNetClient::_read_space(Reader &r_reader) {
	const uint64_t s = r_reader.u64();
	const bool terrain = r_reader.u8() != 0;
	Vector3 down;
	down.x = r_reader.f64();
	down.y = r_reader.f64();
	down.z = r_reader.f64();
	const double gravity = r_reader.f64();
	const bool water = r_reader.u8() != 0;
	if (!r_reader.ok()) {
		return;
	}
	walker.use_terrain = terrain;
	walker.uniform_down = down;
	walker.gravity = gravity;
	walker.water.on = water;
	if (s != space) {
		space = s;
		emit_signal(SNAME("space_changed"), int64_t(s));
	}
}

void PlanetNetClient::set_link_conditions(double p_latency_ms, double p_jitter_ms, double p_loss) {
	link().conditions.latency_ms = p_latency_ms;
	link().conditions.jitter_ms = p_jitter_ms;
	link().conditions.loss = p_loss;
}

void PlanetNetClient::send_world_change(const Vector3 &p_point, const PackedByteArray &p_data) {
	ERR_FAIL_COND_MSG(p_data.size() > 0xffff, "A world change is at most 65535 bytes.");
	if (!welcomed) {
		return;
	}
	Writer w;
	w.u8(MSG_WORLD_REQUEST);
	w.f64(double(p_point.x));
	w.f64(double(p_point.y));
	w.f64(double(p_point.z));
	w.u16(uint16_t(p_data.size()));
	for (int i = 0; i < p_data.size(); ++i) {
		w.u8(p_data[i]);
	}
	link().send(peers[primary], CHANNEL_WORLD, w.data(), true);
}

void PlanetNetClient::set_input(const Vector2 &p_move, float p_yaw, int p_buttons) {
	// Predict with exactly what the server will receive. Inputs travel as float32 and a double build's
	// Vector2 holds doubles, so an unrounded input predicts a different step on every tick it matters.
	input.move = Vector2(float(p_move.x), float(p_move.y));
	input.yaw = p_yaw;
	input.buttons = uint16_t(p_buttons);
}

void PlanetNetClient::set_ability_input(int p_abilities, const Vector3 &p_aim) {
	// As the server receives them: the slots a byte, the aim three float32s.
	input.abilities = uint8_t(p_abilities & 63);
	input.aim = Vector3(float(p_aim.x), float(p_aim.y), float(p_aim.z));
	aim_placed = false;
}

void PlanetNetClient::set_look(int64_t p_look) {
	look = uint64_t(p_look);
	if (welcomed) {
		_send_look();
	}
}

void PlanetNetClient::_send_look() {
	if (look == 0) {
		return;
	}
	Writer w;
	w.u8(MSG_LOOK);
	w.u64(look);
	link().send(peers[primary], CHANNEL_CONTROL, w.data(), true);
}

void PlanetNetClient::send_command(const String &p_line) {
	if (!welcomed || p_line.strip_edges().is_empty()) {
		return;
	}
	Writer w;
	w.u8(MSG_COMMAND);
	w.text(p_line);
	link().send(peers[primary], CHANNEL_CONTROL, w.data(), true);
}

void PlanetNetClient::request_teleport(const Vector3 &p_point) {
	if (!welcomed) {
		return;
	}
	Writer w;
	w.u8(MSG_TELEPORT);
	w.f64(double(p_point.x));
	w.f64(double(p_point.y));
	w.f64(double(p_point.z));
	link().send(peers[primary], CHANNEL_CONTROL, w.data(), true);
	++teleports_requested;
	teleport_restart = true;
	// Go there now; the server's word, when it comes, will agree to within a tick of walking.
	if (predicting) {
		predicted = walker.place(predicted, p_point);
		frames.clear();
		smoothing = Vector3();
	}
}

void PlanetNetClient::poll(double p_delta) {
	if (!link().is_open()) {
		return;
	}
	frame_ahead_ticks = 0.0; // the simulation reads its own clock
	clock += p_delta;

	LocalVector<PlanetNetLink::Event> events;
	link().poll(events);
	for (PlanetNetLink::Event &ev : events) {
		switch (ev.kind) {
			case PlanetNetLink::EVENT_CONNECTED: {
				link_up = true;
				_send_hello(link(), peers[primary], 0);
				_send_ping();
			} break;
			case PlanetNetLink::EVENT_DISCONNECTED:
				disconnect_from_server();
				return;
			case PlanetNetLink::EVENT_RECEIVED:
				_handle(ev.data);
				break;
		}
	}
	if (!link_up) {
		return;
	}
	_poll_standby();
	// After a switch, what the new server has not mentioned within a second and a half is not near any
	// more: the old server would have removed it, and the new one never had it to remove.
	if (carry_active && (frames.is_empty() || frames[0].tick >= carry_until)) {
		carry_active = false; // nothing left predicted from before the carry
	}
	if (!stale.is_empty() && clock - switched_at > 1.5) {
		for (const uint64_t id : stale) {
			if (id != local_entity) {
				tracked.erase(id);
			}
		}
		stale.clear();
	}

	_update_clock(p_delta);
	ping_timer += p_delta;
	// Fast while the clock is settling, then a steady trickle to follow drift and route changes.
	if (ping_timer >= (clock_samples.size() < CLOCK_SAMPLES / 2 ? 0.05 : 0.25)) {
		ping_timer = 0.0;
		_send_ping();
	}
	if (welcomed && clock_valid) {
		_advance_prediction(p_delta);
		_send_input();
	}
}

// The solid bodies for prediction (Walker::body_feet): every other entity of a solid type, where its
// newest state has it. Not where the server will have it at the predicted tick, which nobody here
// knows: touching another body, a prediction can be corrected.
void PlanetNetClient::_gather_bodies() {
	walker.clear_bodies();
	if (solid_types.is_empty() && bodied_types.is_empty()) {
		return;
	}
	for (const KeyValue<uint64_t, Tracked> &E : tracked) {
		if (E.key == local_entity || E.value.samples.is_empty()) {
			continue;
		}
		const EntityState &st = E.value.samples[E.value.samples.size() - 1].state;
		if (bodied_types.has(int(st.type))) {
			const BodyShape b = BodyShape::of(st.look);
			if (b.is_there() && st.frame == 0 && st.position.distance_squared_to(predicted.position) < 100.0) {
				const Vector3 facing = BodyShape::facing(st.rotation, walker.up_at(st.position));
				walker.add_body(st.position + facing * b.middle, b.radius, 0, Vector3(), facing * b.half, b.height);
			}
			continue;
		}
		const double *r = solid_types.getptr(int(st.type));
		if (r == nullptr || (st.pose & POSE_NOCLIP)) {
			continue;
		}
		if (st.frame != 0) {
			// Aboard: where on it, which is the same whenever it is asked.
			const Walker::Deck *d = walker.deck_of(st.frame);
			if (d != nullptr && (st.frame == predicted.deck || d->xf.xform(st.position).distance_squared_to(predicted.position) < 100.0)) {
				walker.add_body(Vector3(), *r, st.frame, st.position);
			}
		} else if (st.position.distance_squared_to(predicted.position) < 100.0) {
			walker.add_body(st.position, *r);
		}
	}
}

void PlanetNetClient::_push_deck(uint64_t p_id, const FloatShape &p_shape, const Vector3 &p_position, const Quaternion &p_rotation, const Vector3 &p_velocity, const Vector3 &p_turning, bool p_taken, LocalVector<Walker::Deck> &r_decks) const {
	Walker::Deck d;
	d.id = p_id;
	d.xf = p_shape.deck_xf(p_position, p_rotation);
	d.velocity = p_velocity;
	d.half_x = p_shape.half_x;
	d.half_z = p_shape.half_z;
	d.helm = p_shape.ship ? p_shape.helm : Vector3(0.0, 0.0, p_shape.half_z - 0.45);
	d.space = p_shape.space;
	d.mask = p_shape.mask;
	d.bounds = p_shape.bounds;
	d.taken = p_taken;
	Walker::deck_was(d, p_turning, 1.0 / TICK_HZ);
	r_decks.push_back(d);
}

// The decks near the player at a predicted tick, and who stands about: a vessel the server sends exactly where it is
// predicted, the server's own place for it at that tick; any other where its newest state has it, carried on to the
// tick by its velocity.
void PlanetNetClient::_gather_decks(uint32_t p_tick) {
	walker.decks.clear();
	for (const KeyValue<int, FloatShape> &F : float_types) {
		if (!F.value.deck) {
			continue;
		}
		const double near = F.value.ship ? F.value.reach + 12.0 : 12.0;
		for (const KeyValue<uint64_t, VesselTrack> &V : vessels) {
			const Vessel *v = V.value.at(p_tick);
			if (v == nullptr || int(v->type) != F.key || (V.key != predicted.deck && v->position.distance_squared_to(predicted.position) > near * near)) {
				continue;
			}
			_push_deck(V.key, F.value, v->position, v->rotation, v->velocity, ShipBody::turning(*v, F.value, walker.up_at(v->position)), v->held(p_tick) && v->helmsman != local_entity, walker.decks);
			const Vessel *before = V.value.at(p_tick - 1);
			if (before != nullptr) {
				walker.decks[walker.decks.size() - 1].was = F.value.deck_xf(before->position, before->rotation);
			}
		}
		for (const KeyValue<uint64_t, Tracked> &E : tracked) {
			if (E.value.samples.is_empty() || vessels.has(E.key)) {
				continue;
			}
			const Sample &s = E.value.samples[E.value.samples.size() - 1];
			if (int(s.state.type) != F.key || (E.key != predicted.deck && s.state.position.distance_squared_to(predicted.position) > near * near)) {
				continue;
			}
			const double on = CLAMP((double(p_tick) - double(s.tick)) / TICK_HZ, 0.0, 0.5);
			_push_deck(E.key, F.value, s.state.position + s.state.velocity * on, s.state.rotation, s.state.velocity, Vector3(),
					(s.state.pose & 1) && !(predicted.flags & FLAG_HELM), walker.decks);
		}
	}
	_gather_bodies();
}

void PlanetNetClient::_gather_drawn_decks(LocalVector<Walker::Deck> &r_decks) const {
	for (const KeyValue<uint64_t, VesselTrack> &V : vessels) {
		Vessel v;
		const FloatShape *shape = V.value.ticks.is_empty() ? nullptr : float_types.getptr(int(V.value.ticks[0].type));
		if (shape != nullptr && shape->ship && _drawn_vessel(V.key, v)) {
			_push_deck(V.key, *shape, v.position, v.rotation, v.velocity, ShipBody::turning(v, *shape, walker.up_at(v.position)), false, r_decks);
		}
	}
	for (const KeyValue<uint64_t, Tracked> &E : tracked) {
		if (E.value.samples.is_empty() || vessels.has(E.key)) {
			continue;
		}
		const FloatShape *shape = float_types.getptr(int(E.value.samples[0].state.type));
		EntityState s;
		if (shape != nullptr && shape->ship && _sample(E.key, s)) {
			_push_deck(E.key, *shape, s.position, s.rotation, s.velocity, Vector3(), false, r_decks);
		}
	}
}

// Every vessel a tick on, to `p_tick`: the server's step, on the server's state.
void PlanetNetClient::_step_vessels(uint32_t p_tick) {
	if (vessels.is_empty()) {
		return;
	}
	LocalVector<Vessel> all;
	for (KeyValue<uint64_t, VesselTrack> &V : vessels) {
		const Vessel *v = V.value.at(p_tick - 1);
		if (v == nullptr) {
			continue;
		}
		Vessel on = *v;
		if (on.helmsman != 0 && on.helmsman != local_entity && on.held(p_tick - 1)) {
			// Somebody else steers: as they last did, for as long as nothing else is known.
			on.stick_until = MAX(on.stick_until, p_tick);
		}
		all.push_back(on);
	}
	const uint32_t water_tick = walker.water.tick;
	walker.water.tick = p_tick;
	step_vessels(all, float_types, walker, p_tick, 1.0 / TICK_HZ);
	walker.water.tick = water_tick;
	for (Vessel &v : all) {
		VesselTrack &t = vessels[v.id];
		if (v.helmsman != 0 && v.helmsman != local_entity) {
			v.stick_until = p_tick + STICK_TICKS; // still at it, as the server will say if so
		}
		t.ticks.resize(p_tick - t.first);
		t.ticks.push_back(v);
		while (t.ticks.size() > uint32_t(PREDICTION_FRAMES)) {
			t.ticks.remove_at(0);
			++t.first;
		}
	}
}

// The player at a helm after a tick: what the vessel's next goes by, as the server takes it (_take_stick).
void PlanetNetClient::_steer(uint32_t p_tick, const WalkerState &p_state, const WalkerInput &p_input) {
	if (p_state.deck == 0 || !(p_state.flags & FLAG_HELM)) {
		return;
	}
	VesselTrack *t = vessels.getptr(p_state.deck);
	Vessel *v = t != nullptr ? t->at(p_tick) : nullptr;
	if (v != nullptr) {
		v->helmsman = local_entity;
		v->stick = helm_stick(p_input);
		v->twist = helm_turn(p_input);
		v->keys = helm_keys(p_input);
		v->stick_until = p_tick + STICK_TICKS;
	}
}

bool PlanetNetClient::_vessel_between(const VesselTrack &p_track, double p_moment, Vessel &r_vessel) const {
	if (p_track.ticks.is_empty()) {
		return false;
	}
	const double last = double(p_track.first + p_track.ticks.size() - 1);
	const double m = CLAMP(p_moment, double(p_track.first), last);
	const uint32_t i = uint32_t(Math::floor(m)) - p_track.first;
	r_vessel = p_track.ticks[i];
	if (i + 1 < p_track.ticks.size()) {
		const Vessel &b = p_track.ticks[i + 1];
		const double f = m - Math::floor(m);
		r_vessel.position = r_vessel.position.lerp(b.position, f);
		r_vessel.rotation = r_vessel.rotation.slerp(b.rotation, f);
		r_vessel.velocity = r_vessel.velocity.lerp(b.velocity, f);
		r_vessel.knock = MAX(r_vessel.knock, b.knock);
	}
	return true;
}

bool PlanetNetClient::_drawn_vessel(uint64_t p_id, Vessel &r_vessel) const {
	const VesselTrack *t = vessels.getptr(p_id);
	if (t == nullptr || !_vessel_between(*t, predicting ? _display_moment() : double(t->first), r_vessel)) {
		return false;
	}
	r_vessel.position += t->off;
	r_vessel.rotation = (t->off_turn * r_vessel.rotation).normalized();
	return true;
}

// The server's word on the vessels near, as they were at `p_tick`. Where it is what was predicted, nothing is to be
// done. Otherwise it is put in, and stepped on again to the present.
void PlanetNetClient::_on_vessels(uint32_t p_tick, const LocalVector<Vessel> &p_words) {
	if (p_tick <= vessels_tick) {
		return; // an old one, come late
	}
	vessels_tick = p_tick;
	bool differs = false;
	HashSet<uint64_t> named;
	for (const Vessel &w : p_words) {
		named.insert(w.id);
		VesselTrack *t = vessels.getptr(w.id);
		const Vessel *mine = t != nullptr ? t->at(p_tick) : nullptr;
		++vessel_words;
		if (mine != nullptr && mine->same(w)) {
			++vessel_exact;
			continue;
		}
		if (mine != nullptr) {
			vessel_worst = MAX(vessel_worst, double(mine->position.distance_to(w.position)));
		}
		differs = true;
	}
	LocalVector<uint64_t> gone;
	for (const KeyValue<uint64_t, VesselTrack> &V : vessels) {
		if (!named.has(V.key)) {
			gone.push_back(V.key);
		}
	}
	for (const uint64_t id : gone) {
		vessels.erase(id);
	}
	if (!differs) {
		return;
	}
	const double moment = _display_moment();
	HashMap<uint64_t, Vessel> drawn;
	for (const Vessel &w : p_words) {
		Vessel was;
		if (_drawn_vessel(w.id, was)) {
			drawn[w.id] = was;
		}
	}
	for (const Vessel &w : p_words) {
		VesselTrack *t = vessels.getptr(w.id);
		if (t == nullptr) {
			t = &vessels.insert(w.id, VesselTrack())->value;
		}
		if (t->ticks.is_empty() || p_tick < t->first || p_tick > t->first + t->ticks.size()) {
			t->ticks.clear();
			t->first = p_tick;
		}
		t->ticks.resize(p_tick - t->first);
		t->ticks.push_back(w);
	}
	if (predicting) {
		for (uint32_t k = p_tick + 1; k <= predicted_tick && k - p_tick < uint32_t(PREDICTION_FRAMES); ++k) {
			// What the player held at its helm on the tick before, if it was there.
			if (k - 1 > p_tick) {
				for (int i = int(frames.size()) - 1; i >= 0; --i) {
					if (frames[i].tick == k - 1) {
						_steer(k - 1, frames[i].state, _input_of(frames[i]));
						break;
					}
				}
			}
			_step_vessels(k);
		}
		if (!frames.is_empty() && frames[frames.size() - 1].tick == predicted_tick) {
			_steer(predicted_tick, frames[frames.size() - 1].state, _input_of(frames[frames.size() - 1]));
		}
		// Those aboard go with it: where they are in the world is its business.
		for (Frame &f : frames) {
			const VesselTrack *t = f.state.deck != 0 ? vessels.getptr(f.state.deck) : nullptr;
			const Vessel *v = t != nullptr ? t->at(f.tick) : nullptr;
			const FloatShape *shape = v != nullptr ? float_types.getptr(int(v->type)) : nullptr;
			if (shape != nullptr) {
				f.state.position = shape->deck_xf(v->position, v->rotation).xform(f.state.berth);
			}
		}
		if (predicted.deck != 0 && !frames.is_empty() && frames[frames.size() - 1].tick == predicted_tick) {
			predicted.position = frames[frames.size() - 1].state.position;
		}
	}
	for (const Vessel &w : p_words) {
		VesselTrack &t = vessels[w.id];
		const Vessel *was = drawn.getptr(w.id);
		Vessel now;
		if (was == nullptr || !_vessel_between(t, moment, now) || was->position.distance_to(now.position) > VESSEL_SNAP) {
			t.off = Vector3();
			t.off_turn = Quaternion();
			continue;
		}
		t.off = was->position - now.position;
		t.off_turn = (was->rotation * now.rotation.inverse()).normalized();
	}
}

Dictionary PlanetNetClient::get_vessel(int64_t p_id) const {
	Dictionary d;
	Vessel v;
	if (!_drawn_vessel(uint64_t(p_id), v)) {
		return d;
	}
	const bool held = v.held(uint32_t(MAX(_display_moment(), 0.0)));
	d["helmsman"] = held ? int64_t(v.helmsman) : int64_t(0);
	d["stick"] = held ? v.stick : Vector3();
	d["turn"] = held ? v.twist : Vector3();
	d["velocity"] = v.velocity;
	const FloatShape *shape = float_types.getptr(int(v.type));
	d["spin"] = shape != nullptr && shape->ship ? double(v.whirl.y) : v.spin;
	d["whirl"] = v.whirl;
	d["throttle"] = v.throttle;
	d["locked"] = v.locked != 0;
	d["afloat"] = Math::is_nan(v.level) ? 0.0 : v.level; // a ship: how far the sea has it
	d["kept_turn"] = v.kept_twist;
	d["knock"] = v.knock;
	d["up"] = Basis(v.rotation).get_column(1);
	return d;
}

Dictionary PlanetNetClient::get_vessel_at(int64_t p_id, int p_tick) const {
	Dictionary d;
	const VesselTrack *t = vessels.getptr(uint64_t(p_id));
	const Vessel *v = t != nullptr && p_tick >= 0 ? t->at(uint32_t(p_tick)) : nullptr;
	if (v != nullptr) {
		d["position"] = v->position;
		d["rotation"] = v->rotation;
		d["velocity"] = v->velocity;
	}
	return d;
}

int64_t PlanetNetClient::get_entity_deck(int64_t p_id) const {
	const Tracked *t = tracked.getptr(uint64_t(p_id));
	return t != nullptr && !t->samples.is_empty() ? int64_t(t->samples[t->samples.size() - 1].state.frame) : 0;
}

Vector3 PlanetNetClient::get_entity_berth(int64_t p_id) const {
	EntityState e;
	Transform3D xf;
	if (_sample(uint64_t(p_id), e) && e.frame != 0 && _drawn_deck(e.frame, xf)) {
		return xf.xform_inv(e.position);
	}
	return Vector3();
}

bool PlanetNetClient::_drawn_ship(uint64_t p_id, Transform3D &r_xf) const {
	if (p_id == 0) {
		return false;
	}
	const VesselTrack *t = vessels.getptr(p_id);
	const Tracked *e = tracked.getptr(p_id);
	const int type = t != nullptr && !t->ticks.is_empty() ? int(t->ticks[0].type) : (e != nullptr && !e->samples.is_empty() ? int(e->samples[0].state.type) : -1);
	const FloatShape *shape = float_types.getptr(type);
	return shape != nullptr && shape->ship && _drawn_deck(p_id, r_xf);
}

Vector3 PlanetNetClient::_drawn_point(const Vector3 &p_point, uint32_t p_tick) const {
	for (const KeyValue<uint64_t, VesselTrack> &V : vessels) {
		const Vessel *v = V.value.at(p_tick);
		const FloatShape *shape = v != nullptr ? float_types.getptr(int(v->type)) : nullptr;
		if (shape == nullptr || !shape->ship) {
			continue;
		}
		const Vector3 at = shape->deck_xf(v->position, v->rotation).xform_inv(p_point);
		Transform3D drawn;
		if (shape->bounds.grow(1.0).has_point(at) && _drawn_deck(V.key, drawn)) {
			return drawn.xform(at);
		}
	}
	return p_point;
}

Vector3 PlanetNetClient::get_predicted_up() const {
	Transform3D ship;
	return _drawn_ship(predicted.deck, ship) ? ship.basis.get_column(1) : walker.up_at(predicted.position);
}

Vector3 PlanetNetClient::get_entity_up(int64_t p_id) const {
	EntityState e;
	if (!_sample(uint64_t(p_id), e)) {
		return get_predicted_up();
	}
	Transform3D ship;
	return _drawn_ship(e.frame, ship) ? ship.basis.get_column(1) : walker.up_at(e.position);
}

void PlanetNetClient::set_aim_point(const Vector3 &p_point) {
	aim_placed = true;
	aim_on = 0;
	aim_place = p_point;
	LocalVector<Walker::Deck> drawn;
	_gather_drawn_decks(drawn);
	for (uint32_t i = 0; i < drawn.size(); ++i) {
		const Vector3 at = drawn[i].xf.xform_inv(p_point);
		if (drawn[i].bounds.grow(Walker::ON_SHIP).has_point(at)) {
			aim_on = drawn[i].id;
			aim_place = at;
			return;
		}
	}
}

// The input's aim for the tick about to be stepped: from where the walker is then to where the point is then.
void PlanetNetClient::_place_aim() {
	if (!aim_placed) {
		return;
	}
	auto deck_then = [this](uint64_t p_id, Transform3D &r_xf) {
		const Walker::Deck *d = walker.deck_of(p_id);
		if (d != nullptr) {
			r_xf = d->xf;
			return true;
		}
		const VesselTrack *t = vessels.getptr(p_id);
		const Vessel *v = t != nullptr ? t->at(predicted_tick) : nullptr;
		if (v == nullptr) {
			return _drawn_deck(p_id, r_xf);
		}
		r_xf = float_types[int(v->type)].deck_xf(v->position, v->rotation);
		return true;
	};
	Transform3D xf;
	const Vector3 at = aim_on != 0 && deck_then(aim_on, xf) ? xf.xform(aim_place) : aim_place;
	const Vector3 feet = predicted.deck != 0 && deck_then(predicted.deck, xf) ? xf.xform(predicted.berth) : predicted.position;
	const Vector3 off = at - feet;
	input.aim = Vector3(float(off.x), float(off.y), float(off.z));
}

double PlanetNetClient::_sea_gone(const Vector3 &p_point, double p_seconds) const {
	if (sea_drawn < 0.0 || !walker.water.on) {
		return 0.0;
	}
	const double rough = get_predicted_sea();
	const Walker::Wet drawn = walker.wet_at(p_point, rough, sea_drawn);
	if (!drawn.on) {
		return 0.0;
	}
	return CLAMP(drawn.surface - walker.wet_at(p_point, rough, p_seconds).surface, -3.0, 3.0);
}

double PlanetNetClient::_float_shift(const FloatShape &p_shape, const EntityState &p_state, double p_seconds) const {
	if (sea_drawn < 0.0 || !walker.water.on || walker.field.is_null()) {
		return 0.0;
	}
	Vector3 pts[5];
	const int n = p_shape.points(pts);
	const Basis b(p_state.rotation);
	double sum = 0.0;
	for (int i = 0; i < n; ++i) {
		const Vector3 p = p_state.position + b.xform(pts[i]);
		// Aground there, it does not go with the water.
		const Walker::Wet drawn = walker.wet_at(p, get_predicted_sea(), sea_drawn);
		if (drawn.on && drawn.column > p_shape.draft) {
			sum += _sea_gone(p, p_seconds);
		}
	}
	return sum / double(n);
}

// A ship's: as far as the sea has it.
double PlanetNetClient::_ship_shift(uint64_t p_id, const FloatShape &p_shape, const EntityState &p_state, double p_seconds) const {
	const VesselTrack *t = vessels.getptr(p_id);
	Vessel v;
	if (p_shape.columns.is_empty() || t == nullptr || walker.field.is_null() || !_vessel_between(*t, _display_moment(), v) || !(v.level > 0.0)) {
		return 0.0;
	}
	const Basis b(p_state.rotation);
	double sum = 0.0;
	double of = 0.0;
	for (const FloatShape::Column &c : p_shape.columns) {
		const Vector3 dir = (p_state.position + b.xform(Vector3(c.x, 0.0, c.z))).normalized();
		const double deep = walker.field->get_sea_level_radius() - walker.bed_radius(dir);
		if (deep > 0.0) {
			double rise;
			const double rough = double(v.sea) / 1000.0;
			sum += (walker.sea_top(dir, deep, rough, sea_drawn, rise) - walker.sea_top(dir, deep, rough, p_seconds, rise)) * c.area;
		}
		of += c.area;
	}
	return CLAMP(sum / of, -3.0, 3.0) * v.level;
}

// The deck a body drawn aboard one stands on: the nearest there is (POSE_ABOARD does not say which).
bool PlanetNetClient::_deck_under(const EntityState &p_who, EntityState &r_deck) const {
	if (p_who.frame != 0) {
		return _sample(p_who.frame, r_deck);
	}
	double best = 36.0;
	bool found = false;
	for (const KeyValue<uint64_t, Tracked> &E : tracked) {
		if (E.value.samples.is_empty()) {
			continue;
		}
		const FloatShape *shape = float_types.getptr(int(E.value.samples[E.value.samples.size() - 1].state.type));
		if (shape == nullptr || !shape->deck) {
			continue;
		}
		EntityState s;
		if (_sample(E.key, s) && s.position.distance_squared_to(p_who.position) < best) {
			best = s.position.distance_squared_to(p_who.position);
			r_deck = s;
			found = true;
		}
	}
	return found;
}

// How far up what is drawn of an entity goes for the sea to be under it as it is drawn: its state is from a moment
// ago (get_render_time), and the water is drawn now.
double PlanetNetClient::_shift_of(uint64_t p_id, const EntityState &p_state) const {
	if (sea_drawn < 0.0 || !walker.water.on) {
		return 0.0;
	}
	if (p_state.frame != 0) {
		return 0.0; // aboard what is drawn with the sea already (_sample)
	}
	const Tracked *t = tracked.getptr(p_id);
	// A vessel predicted is drawn at the player's own moment, the rest at theirs.
	const double moment = predicting && vessels.has(p_id) ? _display_moment() : get_render_time();
	if (t != nullptr && t->shift_for == moment) {
		return t->shift;
	}
	double shift = 0.0;
	const double then = walker.water.seconds_at(moment);
	const FloatShape *shape = float_types.getptr(int(p_state.type));
	if (shape != nullptr) {
		shift = shape->ship ? _ship_shift(p_id, *shape, p_state, then) : _float_shift(*shape, p_state, then);
	} else if (p_state.pose & POSE_ABOARD) {
		EntityState deck;
		if (_deck_under(p_state, deck)) {
			shift = _shift_of(deck.id, deck);
		}
	} else if ((p_state.pose & 7u) == MODE_SWIM) {
		shift = _sea_gone(p_state.position, then);
	} else if ((p_state.pose & 7u) == MODE_DIVE) {
		// Less, the deeper it is.
		const double deep = walker.wet_at(p_state.position, get_predicted_sea(), then).over - walker.float_depth;
		shift = _sea_gone(p_state.position, then) * CLAMP(1.0 - deep / 2.5, 0.0, 1.0);
	}
	if (t != nullptr) {
		t->shift_for = moment;
		t->shift = shift;
	}
	return shift;
}

// A deck where it is drawn this frame.
bool PlanetNetClient::_drawn_deck(uint64_t p_id, Transform3D &r_xf) const {
	EntityState s;
	if (vessels.has(p_id)) {
		Vessel v;
		if (!_drawn_vessel(p_id, v)) {
			return false;
		}
		s.type = v.type;
		s.position = v.position;
		s.rotation = v.rotation;
	} else if (!_sample(p_id, s)) {
		return false;
	}
	const FloatShape *shape = float_types.getptr(int(s.type));
	if (shape == nullptr) {
		return false;
	}
	r_xf = shape->deck_xf(s.position + walker.up_at(s.position) * _shift_of(p_id, s), s.rotation);
	return true;
}

// A predicted state where it is drawn: aboard, on the deck as that is drawn; in the water, with the sea as that is.
Vector3 PlanetNetClient::_drawn_at(const WalkerState &p_state, double p_tick) const {
	Transform3D xf;
	if (p_state.deck != 0 && _drawn_deck(p_state.deck, xf)) {
		return xf.xform(p_state.berth);
	}
	if (p_state.mode == MODE_SWIM || p_state.mode == MODE_DIVE) {
		const double then = walker.water.seconds_at(p_tick);
		double share = 1.0;
		if (p_state.mode == MODE_DIVE) {
			const double deep = walker.wet_at(p_state.position, get_predicted_sea(), then).over - walker.float_depth;
			share = CLAMP(1.0 - deep / 2.5, 0.0, 1.0);
		}
		return p_state.position + walker.up_at(p_state.position) * (_sea_gone(p_state.position, then) * share);
	}
	return p_state.position;
}

void PlanetNetClient::_advance_prediction(double p_delta) {
	// Corrections are shown as an offset that fades, not as a jump.
	smoothing *= Math::exp(-p_delta / 0.1);
	const double eased = Math::exp(-p_delta / VESSEL_FADE);
	for (KeyValue<uint64_t, VesselTrack> &V : vessels) {
		V.value.off *= eased;
		V.value.off_turn = Quaternion().slerp(V.value.off_turn, eased);
	}
	if (!predicting) {
		return;
	}
	// Run ahead of the server by half a round trip plus a margin, so this tick's input is there
	// before the server needs it.
	// The lead -- half a round trip and the margin -- moved smoothly: taken from each ping's own round
	// trip it jumped by a third of a tick four times a second (pings are read a frame late, so their
	// round trips jitter by a frame), and the player drawn from it lurched with every jump.
	const double want = 0.5 * smoothed_rtt * TICK_HZ + prediction_lead_ticks;
	if (!lead_valid || Math::abs(want - lead_offset) > LEAD_JUMP_TICKS) {
		lead_offset = want;
		lead_valid = true;
	} else {
		lead_offset += CLAMP(want - lead_offset, -p_delta * LEAD_SLEW, p_delta * LEAD_SLEW);
	}
	const double target = server_time + lead_offset;
	int steps = 0;
	while (double(predicted_tick) + 1.0 <= target && steps < 8) {
		++predicted_tick;
		++steps;
		walker.water.tick = predicted_tick;
		_step_vessels(predicted_tick);
		_gather_decks(predicted_tick);
		_place_aim();
		predicted = walker.step(predicted, input, 1.0 / TICK_HZ);
		_steer(predicted_tick, predicted, input);
		Frame f;
		f.tick = predicted_tick;
		f.input = input;
		f.state = predicted;
		f.view = uint32_t(MAX(get_render_time(), 0.0));
		frames.push_back(f);
	}
	while (frames.size() > PREDICTION_FRAMES) {
		frames.remove_at(0);
	}
	// Where the prediction's clock is, for drawing the player between ticks.
	display_target = target;
}

// The player as drawn: at the prediction's clock as of this frame (the last poll's, and how far past it the
// frame is: set_frame_ahead), less DISPLAY_LAG_TICKS, between the predicted ticks either side of that.
// Drawn at the newest tick itself, a 30 Hz walker on a 60 Hz screen stood still one frame and jumped two
// ticks' worth the next. The lag is a tick and a half, not offline's one: the prediction's clock is not in
// step with the physics steps that poll it, so half a tick more keeps the frame's moment between ticks
// already predicted, never clamped at the newest.
bool PlanetNetClient::_display_pair(const Frame *&r_before, const Frame *&r_after, double &r_t) const {
	if (frames.size() < 2 || frames[frames.size() - 1].tick != predicted_tick) {
		return false;
	}
	const double d = display_target + frame_ahead_ticks - DISPLAY_LAG_TICKS;
	const double base = Math::floor(d);
	const int64_t back = int64_t(predicted_tick) - int64_t(base); // how many frames back the earlier one is
	const int64_t i = int64_t(frames.size()) - 1 - back;
	if (back < 1 || i < 0 || frames[i].tick + 1 != frames[i + 1].tick) {
		return false;
	}
	r_before = &frames[i];
	r_after = &frames[i + 1];
	r_t = CLAMP(d - base, 0.0, 1.0);
	return true;
}

Vector3 PlanetNetClient::get_predicted_display_position() const {
	const Frame *before = nullptr;
	const Frame *after = nullptr;
	double t = 0.0;
	if (!_display_pair(before, after, t)) {
		return _drawn_at(predicted, double(predicted_tick)) + smoothing;
	}
	const double moment = double(before->tick) + t;
	return _drawn_at(before->state, moment).lerp(_drawn_at(after->state, moment), t) + smoothing;
}

Quaternion PlanetNetClient::get_predicted_display_rotation() const {
	const Frame *before = nullptr;
	const Frame *after = nullptr;
	double t = 0.0;
	if (!_display_pair(before, after, t)) {
		return predicted.rotation;
	}
	return before->state.rotation.slerp(after->state.rotation, t);
}

void PlanetNetClient::_confirm(uint32_t p_tick, const WalkerState &p_state) {
	const Vector3 &p_position = p_state.position;
	if (!predicting) {
		// The first word from the server about our own player: predict from there.
		predicting = true;
		predicted_tick = p_tick;
		predicted = p_state;
		frames.clear();
		last_confirmed_tick = p_tick;
		return;
	}
	if (p_tick <= last_confirmed_tick) {
		return;
	}
	last_confirmed_tick = p_tick;
	int at = -1;
	for (int i = int(frames.size()) - 1; i >= 0; --i) {
		if (frames[i].tick == p_tick) {
			at = i;
			break;
		}
	}
	if (at < 0) {
		// The server is past our prediction, or it fell out of the history: start again from its word.
		if (p_tick >= predicted_tick || frames.is_empty() || p_tick < frames[0].tick) {
			++prediction_resets;
			clock_behind = clock_behind || p_tick > predicted_tick;
			smoothing = predicted.position.distance_to(p_position) > SNAP_DISTANCE ? Vector3() : smoothing + predicted.position - p_position;
			predicted_tick = p_tick;
			predicted = p_state;
			frames.clear();
		}
		return;
	}
	++prediction_compared;
	const bool shipmate = p_state.deck != 0 && frames[at].state.deck == p_state.deck;
	const double out = shipmate ? frames[at].state.berth.distance_to(p_state.berth) : frames[at].state.position.distance_to(p_position);
	if (out > SNAP_DISTANCE) {
		// Not a misprediction but a jump the server made: start again from its word, unsmoothed.
		++prediction_resets;
		predicted_tick = p_tick;
		predicted = p_state;
		frames.clear();
		smoothing = Vector3();
		return;
	}
	if (same_walk(frames[at].state, p_state)) {
		++prediction_exact;
		return;
	}
	// Mispredicted, almost always because the server did not have our input for some tick in time.
	// Take its state and replay everything we have predicted since.
	++prediction_corrections;
	prediction_worst = MAX(prediction_worst, out);
	const WalkerState before = predicted;
	WalkerState s = p_state;
	s.rotation = frames[at].state.rotation;
	frames[at].state = s;
	for (uint32_t i = uint32_t(at) + 1; i < frames.size(); ++i) {
		walker.water.tick = frames[i].tick;
		_gather_decks(frames[i].tick);
		s = walker.step(s, _input_of(frames[i]), 1.0 / TICK_HZ);
		frames[i].state = s;
	}
	predicted = s;
	smoothing += _step_apart(before, predicted);
}

// What a correction moved the player by: aboard the same, on it.
Vector3 PlanetNetClient::_step_apart(const WalkerState &p_before, const WalkerState &p_after) const {
	Transform3D xf;
	if (p_before.deck != 0 && p_before.deck == p_after.deck && _drawn_deck(p_after.deck, xf)) {
		return xf.basis.xform(p_before.berth - p_after.berth);
	}
	return p_before.position - p_after.position;
}

Vector3 PlanetNetClient::get_predicted_position_at(int p_tick) const {
	for (int i = int(frames.size()) - 1; i >= 0; --i) {
		if (frames[i].tick == uint32_t(p_tick)) {
			return frames[i].state.position;
		}
	}
	return Vector3();
}

Dictionary PlanetNetClient::get_predicted_frame(int p_tick) const {
	Dictionary d;
	for (int i = int(frames.size()) - 1; i >= 0; --i) {
		if (frames[i].tick == uint32_t(p_tick)) {
			d["tick"] = p_tick;
			d["move"] = frames[i].input.move;
			d["yaw"] = frames[i].input.yaw;
			d["buttons"] = frames[i].input.buttons;
			d["mode"] = frames[i].state.mode;
			d["position"] = frames[i].state.position;
			d["velocity"] = frames[i].state.velocity;
			d["stamina"] = frames[i].state.stamina;
			d["action"] = frames[i].state.action;
			break;
		}
	}
	return d;
}

void PlanetNetClient::reset_prediction_stats() {
	prediction_compared = 0;
	prediction_exact = 0;
	prediction_corrections = 0;
	prediction_resets = 0;
	prediction_worst = 0.0;
	vessel_words = 0;
	vessel_exact = 0;
	vessel_worst = 0.0;
}

Dictionary PlanetNetClient::get_prediction_stats() const {
	Dictionary d;
	d["predicting"] = predicting;
	d["predicted_tick"] = predicted_tick;
	d["compared"] = prediction_compared;
	d["exact"] = prediction_exact;
	d["corrections"] = prediction_corrections;
	d["resets"] = prediction_resets;
	d["worst_correction_m"] = prediction_worst;
	d["smoothing_m"] = smoothing.length();
	// The vessels near: how many words of them came, how many were what was predicted, the furthest out.
	d["vessel_words"] = vessel_words;
	d["vessel_exact"] = vessel_exact;
	d["vessel_worst_m"] = vessel_worst;
	return d;
}

void PlanetNetClient::_send_ping() {
	Writer w;
	w.u8(MSG_PING);
	w.f64(clock);
	link().send(peers[primary], CHANNEL_STATE, w.data(), false);
}

void PlanetNetClient::_on_pong(double p_sent_clock, double p_server_ticks) {
	const double rtt = clock - p_sent_clock;
	if (rtt < 0.0) {
		return;
	}
	last_rtt = rtt;
	smoothed_rtt = smoothed_rtt <= 0.0 ? rtt : smoothed_rtt + 0.1 * (rtt - smoothed_rtt);
	// The server read its clock about half a round trip ago. The offset maps local seconds to server
	// ticks; the sample with the shortest round trip has the least room for asymmetric delay, so it is
	// the one trusted.
	ClockSample s;
	s.rtt = rtt;
	s.offset = (p_server_ticks + 0.5 * rtt * TICK_HZ) - clock * TICK_HZ;
	// A sample is out by half its round trip at most. Two that cannot both be so were read by different clocks: this
	// one lost time between them -- the game stood still, and only so many physics steps are caught up after. The old
	// ones are then of no use, and the clock goes straight to the new. Kept until sixteen more had pushed them out, they
	// held it behind the server's for four seconds after every hitch: nothing predicted, no input sent, every button
	// dead. Likewise when the server has said how it stood at a tick this had yet to predict (_confirm).
	bool stale = clock_behind;
	for (const ClockSample &old : clock_samples) {
		stale = stale || Math::abs(old.offset - s.offset) > 0.5 * (old.rtt + s.rtt) * TICK_HZ + CLOCK_SLIP_TICKS;
	}
	if (stale) {
		clock_samples.clear();
		next_clock_sample = 0;
		clock_valid = false;
		clock_behind = false;
	}
	if (clock_samples.size() < CLOCK_SAMPLES) {
		clock_samples.push_back(s);
	} else {
		clock_samples[next_clock_sample] = s;
		next_clock_sample = (next_clock_sample + 1) % CLOCK_SAMPLES;
	}
}

void PlanetNetClient::_update_clock(double p_delta) {
	server_time += p_delta * TICK_HZ;
	if (clock_samples.is_empty()) {
		return;
	}
	const ClockSample *best = &clock_samples[0];
	for (const ClockSample &s : clock_samples) {
		if (s.rtt < best->rtt) {
			best = &s;
		}
	}
	const double target = clock * TICK_HZ + best->offset;
	const double error = target - server_time;
	if (!clock_valid || Math::abs(error) > TICK_HZ) {
		// First estimate, or more than a second out: jump rather than crawl.
		server_time = target;
		clock_valid = true;
	} else {
		// Otherwise steer, so render time never jumps backwards visibly.
		server_time += error * MIN(1.0, p_delta * 2.0);
	}
}

void PlanetNetClient::_send_input() {
	// Once per tick: the newest predicted inputs (repeated, so a lost packet costs nothing) and the
	// snapshot acknowledgements. Before prediction starts there are no inputs, only acknowledgements.
	const uint32_t now_tick = predicting ? predicted_tick : uint32_t(MAX(server_time, 0.0));
	if (now_tick == last_ack_tick) {
		return;
	}
	last_ack_tick = now_tick;
	const uint32_t n = predicting ? MIN(frames.size(), uint32_t(INPUT_REDUNDANCY)) : 0;
	Writer w;
	_write_inputs(w, n);
	link().send(peers[primary], CHANNEL_STATE, w.data(), false);
	if (standby_ready) {
		// The next server keeps them for when the player arrives there (docs/SERVER_MESH.md) -- all of them still
		// held, not the last few: it replays from the tick the old server hands the player over at, and the
		// prediction runs ahead of that by its lead, the inputs for those ticks sent before this connection
		// was up. With the last few only, it had none for them, stood the walker still there, and every move
		// cost a correction (planet-demo tests/level_gate_checks.gd).
		const uint32_t all = predicting ? MIN(frames.size(), uint32_t(STANDBY_INPUTS)) : 0;
		Writer sw;
		_write_inputs(sw, all);
		standby().send(peers[1 - primary], CHANNEL_STATE, sw.data(), false);
	}
}

void PlanetNetClient::_write_inputs(Writer &w, uint32_t p_count) const {
	w.u8(MSG_INPUT);
	w.u32(newest_seq);
	w.u32(ack_bits);
	w.u8(uint8_t(p_count));
	for (uint32_t i = frames.size() - p_count; i < frames.size(); ++i) {
		w.u32(frames[i].tick);
		w.f32(frames[i].input.move.x);
		w.f32(frames[i].input.move.y);
		w.f32(frames[i].input.yaw);
		w.u16(frames[i].input.buttons);
		w.u8(frames[i].input.abilities);
		w.f32(float(frames[i].input.aim.x));
		w.f32(float(frames[i].input.aim.y));
		w.f32(float(frames[i].input.aim.z));
		w.u32(frames[i].view);
	}
}

void PlanetNetClient::_handle(const LocalVector<uint8_t> &p_data) {
	if (p_data.is_empty()) {
		return;
	}
	Reader r(p_data.ptr(), p_data.size());
	const uint8_t type = r.u8();
	switch (type) {
		case MSG_WELCOME: {
			const uint16_t version = r.u16();
			const uint16_t sid = r.u16();
			const uint64_t entity = r.u64();
			const double region_radius = r.f64();
			const uint32_t region_resolution = r.u32();
			const double region_volume_cell = r.f64();
			const double walk_speed = r.f64();
			const uint64_t move_hash = r.u64();
			_read_space(r);
			Transform3D carry;
			const bool carried = _read_carry(r, carry);
			if (!r.ok() || version != PROTOCOL_VERSION) {
				disconnect_from_server();
				return;
			}
			if (carried) {
				// Bound to a player handed here from another zone, on a fresh connection: nothing predicted
				// to carry, and every input from here on is in this zone's frame.
				Writer w;
				w.u8(MSG_REFRAME);
				w.u32(1);
				link().send(peers[primary], CHANNEL_CONTROL, w.data(), true);
			}
			const uint64_t own_hash = move_hash_override != 0 ? move_hash_override : moves().hash;
			if (move_hash != own_hash) {
				// Another move table: every move would be mispredicted. Leave, and say why.
				ERR_PRINT(vformat("PlanetNetClient: the server's move table (%s) is not this client's (%s); leaving.",
						String::num_uint64(move_hash, 16), String::num_uint64(own_hash, 16)));
				move_table_refused = true;
				disconnect_from_server();
				return;
			}
			server_id = sid;
			local_entity = entity;
			regions.radius = region_radius;
			regions.resolution = region_resolution;
			regions.volume_cell = region_volume_cell;
			walker.radius = region_radius;
			walker.speed = walk_speed;
			welcomed = true;
			_send_look();
			emit_signal(SNAME("connected"), int64_t(entity));
		} break;
		case MSG_HIT: {
			Dictionary hit;
			hit["attacker"] = int64_t(r.u64());
			hit["target"] = int64_t(r.u64());
			hit["result"] = int(r.u8());
			hit["attack"] = int(r.u8());
			hit["damage"] = int(r.u16());
			hit["health"] = int(r.u16());
			Vector3 point;
			point.x = r.f64();
			point.y = r.f64();
			point.z = r.f64();
			hit["point"] = point;
			hit["reaction"] = int(r.u8());
			hit["part"] = int(r.u8()); // of an animal, or a head: the worst a shot reached (ZonePart)
			if (r.ok()) {
				emit_signal(SNAME("hit"), hit);
			}
		} break;
		case MSG_DATA: {
			const uint8_t kind = r.u8();
			const uint32_t n = r.u32();
			const PackedByteArray bytes = n <= MAX_DATA ? r.raw(n) : PackedByteArray();
			if (r.ok() && n <= MAX_DATA) {
				emit_signal(SNAME("data_received"), int(kind), bytes);
			}
		} break;
		case MSG_MESSAGE: {
			const uint8_t channel = r.u8();
			const String text = r.text();
			if (r.ok()) {
				emit_signal(SNAME("message"), int(channel), text);
			}
		} break;
		case MSG_TRANSFER: {
			const String address = r.text();
			const uint16_t port = r.u16();
			if (r.ok()) {
				prepare_switch(address, port);
				emit_signal(SNAME("transfer_requested"), address, int(port));
			}
		} break;
		case MSG_HEALTH: {
			const uint16_t h = r.u16();
			const uint16_t m = r.u16();
			if (r.ok()) {
				health = h;
				health_max = m;
			}
		} break;
		case MSG_SHOT_END: {
			Dictionary landed;
			landed["shooter"] = int64_t(r.u64());
			landed["tick"] = int(r.u32());
			Vector3 end;
			end.x = r.f64();
			end.y = r.f64();
			end.z = r.f64();
			landed["target"] = int64_t(r.u64());
			landed["end"] = _drawn_point(end, r.u32());
			if (r.ok()) {
				emit_signal(SNAME("shot_landed"), landed);
			}
		} break;
		case MSG_CAST: {
			Dictionary cast;
			cast["caster"] = int64_t(r.u64());
			cast["move"] = int(r.u8());
			Vector3 aim;
			aim.x = r.f64();
			aim.y = r.f64();
			aim.z = r.f64();
			cast["aim"] = aim;
			cast["tick"] = int(r.u32());
			Vector3 end;
			end.x = r.f64();
			end.y = r.f64();
			end.z = r.f64();
			cast["end"] = end;
			cast["speed"] = double(r.f32());
			Vector3 way;
			way.x = r.f32();
			way.y = r.f32();
			way.z = r.f32();
			cast["way"] = way;
			// On a ship, where on it: it has gone on since, and is drawn where it is by now.
			// A shot is judged a moment after it is begun, and is told of as it was then.
			const Move &move = moves().get(int(cast["move"]));
			const uint32_t judged = uint32_t(int(cast["tick"])) + (move.shape == SHAPE_SHOT ? uint32_t(move.hit_from) : 0u);
			cast["aim"] = _drawn_point(aim, judged);
			cast["end"] = _drawn_point(end, judged);
			if (r.ok()) {
				emit_signal(SNAME("cast"), cast);
			}
		} break;
		case MSG_WORLD_CHANGE: {
			const uint64_t id = r.u64();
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
			if (r.ok()) {
				emit_signal(SNAME("world_change"), int64_t(id), point, data);
			}
		} break;
		case MSG_PONG: {
			const double sent = r.f64();
			const double server_ticks = r.f64();
			if (r.ok()) {
				_on_pong(sent, server_ticks);
			}
		} break;
		case MSG_SNAPSHOT:
			if (welcomed) {
				_on_snapshot(r);
			}
			break;
		default:
			break;
	}
}

void PlanetNetClient::_mark_received(uint32_t p_seq) {
	if (p_seq > newest_seq) {
		const uint32_t shift = p_seq - newest_seq;
		if (newest_seq == 0 || shift > 32) {
			ack_bits = 0;
		} else {
			ack_bits = (shift == 32 ? 0u : ack_bits << shift) | (1u << (shift - 1));
		}
		newest_seq = p_seq;
	} else if (p_seq < newest_seq && newest_seq - p_seq <= 32) {
		ack_bits |= 1u << (newest_seq - p_seq - 1);
	}
}

void PlanetNetClient::_on_snapshot(Reader &r_reader) {
	const uint32_t seq = r_reader.u32();
	const uint32_t tick = r_reader.u32();
	const uint32_t applied = r_reader.u32();
	WalkerState state;
	bool ours = false;
	if (applied != 0) {
		state.position.x = r_reader.f64();
		state.position.y = r_reader.f64();
		state.position.z = r_reader.f64();
		state.velocity.x = r_reader.f64();
		state.velocity.y = r_reader.f64();
		state.velocity.z = r_reader.f64();
		read_walk(r_reader, state);
		const uint8_t teleports = r_reader.u8();
		ours = r_reader.ok() && teleports == teleports_requested;
	}
	LocalVector<Vessel> words;
	const uint8_t sent = r_reader.u8();
	for (uint8_t i = 0; i < sent && r_reader.ok(); ++i) {
		words.push_back(read_vessel(r_reader));
	}
	if (!r_reader.ok()) {
		return;
	}
	// The vessels first: the player's own state may be aboard one of them.
	_on_vessels(tick, words);
	if (ours) {
		if (teleport_restart) {
			// The first word from after our teleport: predict afresh from it, a cut like the jump itself --
			// what is between our place and the server's is not smoothed in (a teleport has no motion to hide).
			teleport_restart = false;
			smoothing = Vector3();
			predicting = false;
		}
		_confirm(applied, state);
	}
	const uint16_t n = r_reader.u16();
	if (!r_reader.ok()) {
		return;
	}
	bool complete = true;
	for (uint16_t i = 0; i < n; ++i) {
		const uint16_t handle = r_reader.u16();
		const uint8_t flags = r_reader.u8();
		uint64_t id = 0;
		if (flags & RECORD_FULL) {
			id = r_reader.u64();
			handles[handle] = id;
		} else {
			const uint64_t *bound = handles.getptr(handle);
			id = bound != nullptr ? *bound : 0;
		}
		Wire wire;
		const Sample *base = nullptr;
		Tracked *t = id != 0 ? tracked.getptr(id) : nullptr;
		if (!(flags & RECORD_FULL)) {
			const uint8_t age = r_reader.u8();
			if (t != nullptr) {
				for (const Sample &s : t->samples) {
					if (s.tick == tick - age) {
						base = &s;
						break;
					}
				}
			}
			if (base != nullptr) {
				wire = base->wire;
			}
		}
		r_reader.record_fields(flags, wire);
		if (!r_reader.ok()) {
			return;
		}
		++records_received;
		if (!(flags & RECORD_FULL) && base == nullptr) {
			// The baseline is gone. Skip the record and do not acknowledge the snapshot, so the
			// server never treats a state we do not have as our baseline.
			++records_undecodable;
			complete = false;
			continue;
		}
		if (t == nullptr) {
			t = &tracked.insert(id, Tracked())->value;
		}
		stale.erase(id);
		Sample s;
		s.tick = tick;
		s.wire = wire;
		s.state = wire.decode(id, regions);
		// In tick order; an equal tick replaces (a resend of the same state).
		uint32_t at = t->samples.size();
		while (at > 0 && t->samples[at - 1].tick > tick) {
			--at;
		}
		if (at > 0 && t->samples[at - 1].tick == tick) {
			t->samples[at - 1] = s;
		} else {
			t->samples.insert(at, s);
		}
		while (t->samples.size() > ENTITY_HISTORY) {
			t->samples.remove_at(0);
		}
	}
	const uint16_t m = r_reader.u16();
	for (uint16_t i = 0; i < m; ++i) {
		const uint16_t handle = r_reader.u16();
		if (!r_reader.ok()) {
			return;
		}
		const uint64_t *bound = handles.getptr(handle);
		if (bound != nullptr) {
			tracked.erase(*bound);
			handles.erase(handle);
		}
	}
	if (r_reader.ok() && complete) {
		_mark_received(seq);
	}
}

// An entity as it is drawn: between its states at the render time -- or, for a vessel predicted here, where its
// prediction is drawn. In the world always: somebody aboard is at their place on the vessel as that is drawn, whatever
// it has done since their state was sent; `frame` says which it is.
bool PlanetNetClient::_sample(uint64_t p_id, EntityState &r_state) const {
	const Tracked *t = tracked.getptr(p_id);
	if (t == nullptr || t->samples.is_empty()) {
		return false;
	}
	const LocalVector<Sample> &s = t->samples;
	Vessel v;
	if (_drawn_vessel(p_id, v)) {
		r_state = s[s.size() - 1].state;
		r_state.position = v.position;
		r_state.rotation = v.rotation;
		r_state.velocity = v.velocity;
		r_state.pose = (r_state.pose & ~1u) | (v.held(uint32_t(MAX(_display_moment(), 0.0))) ? 1u : 0u);
		return true;
	}
	const double time = get_render_time();
	const auto in_world = [this](EntityState &r_s) {
		Transform3D xf;
		if (r_s.frame != 0 && _drawn_deck(r_s.frame, xf)) {
			r_s.position = xf.xform(r_s.position);
			r_s.velocity = xf.basis.xform(r_s.velocity);
			r_s.rotation = xf.basis.get_rotation_quaternion() * r_s.rotation;
		}
	};
	for (int i = int(s.size()) - 2; i >= 0; --i) {
		if (double(s[i].tick) <= time && time <= double(s[i + 1].tick)) {
			const double f = (time - double(s[i].tick)) / double(s[i + 1].tick - s[i].tick);
			EntityState a = s[i].state;
			r_state = s[i + 1].state;
			const bool crossed = a.frame != r_state.frame; // got on or off between the two
			if (crossed) {
				in_world(a);
				in_world(r_state);
			}
			r_state.position = a.position.lerp(r_state.position, f);
			r_state.rotation = a.rotation.slerp(r_state.rotation, f);
			if (!crossed) {
				in_world(r_state);
			}
			return true;
		}
	}
	// Before the first state: hold it. After the last: extrapolate by velocity for at most half a
	// second, then hold. Entities the server has not changed are simply not resent, so "after the last"
	// is normal for anything standing still; for moving ones it means a lost update on a tight budget,
	// where dead reckoning errs far less than stopping (measured: 0.65 m worst at a quarter second).
	if (time < double(s[0].tick)) {
		r_state = s[0].state;
		in_world(r_state);
		return true;
	}
	r_state = s[s.size() - 1].state;
	const double ahead = CLAMP((time - double(s[s.size() - 1].tick)) / TICK_HZ, 0.0, 0.5);
	r_state.position += r_state.velocity * ahead;
	in_world(r_state);
	return true;
}

PackedInt64Array PlanetNetClient::get_entity_ids() const {
	PackedInt64Array ids;
	for (const KeyValue<uint64_t, Tracked> &E : tracked) {
		ids.push_back(int64_t(E.key));
	}
	return ids;
}

int PlanetNetClient::get_entity_type(int64_t p_id) const {
	const Tracked *t = tracked.getptr(uint64_t(p_id));
	return (t != nullptr && !t->samples.is_empty()) ? int(t->samples[t->samples.size() - 1].state.type) : 0;
}

int PlanetNetClient::get_entity_update_tick(int64_t p_id) const {
	const Tracked *t = tracked.getptr(uint64_t(p_id));
	return (t != nullptr && !t->samples.is_empty()) ? int(t->samples[t->samples.size() - 1].tick) : -1;
}

Vector3 PlanetNetClient::get_entity_position(int64_t p_id) const {
	EntityState e;
	if (!_sample(uint64_t(p_id), e)) {
		return Vector3();
	}
	return e.position + walker.up_at(e.position) * _shift_of(uint64_t(p_id), e);
}

Quaternion PlanetNetClient::get_entity_rotation(int64_t p_id) const {
	EntityState e;
	return _sample(uint64_t(p_id), e) ? e.rotation : Quaternion();
}

Vector3 PlanetNetClient::get_entity_velocity(int64_t p_id) const {
	EntityState e;
	if (!_sample(uint64_t(p_id), e)) {
		return Vector3();
	}
	if (e.frame != 0) {
		return e.velocity; // over it already
	}
	if ((e.pose & POSE_ABOARD) && !float_types.has(int(e.type))) {
		// Over what it stands on.
		EntityState deck;
		if (_deck_under(e, deck)) {
			const Vector3 up = walker.up_at(e.position);
			const Vector3 v = e.velocity - deck.velocity;
			return v - up * v.dot(up);
		}
	}
	return e.velocity;
}

int PlanetNetClient::get_entity_pose(int64_t p_id) const {
	EntityState e;
	return _sample(uint64_t(p_id), e) ? int(e.pose) : 0;
}

Dictionary PlanetNetClient::get_entity_aim(int64_t p_id) const {
	EntityState e;
	return PlanetNet::aim_info(_sample(uint64_t(p_id), e) ? e.aim : 0);
}

double PlanetNetClient::get_entity_since(int64_t p_id) const {
	const Tracked *t = tracked.getptr(uint64_t(p_id));
	if (t == nullptr || t->samples.is_empty()) {
		return 0.0;
	}
	const LocalVector<Sample> &s = t->samples;
	const double time = get_render_time();
	uint32_t next = s.size() - 1;
	while (next > 0 && double(s[next - 1].tick) >= time) {
		--next;
	}
	const double due = double(s[next].tick) - interpolation_delay_ticks;
	return (time - (next > 0 ? MAX(due, double(s[next - 1].tick)) : due)) / TICK_HZ;
}

int64_t PlanetNetClient::get_entity_look(int64_t p_id) const {
	EntityState e;
	return _sample(uint64_t(p_id), e) ? int64_t(e.look) : 0;
}

Dictionary PlanetNetClient::get_stats() const {
	Dictionary d;
	d["connected"] = welcomed;
	d["rtt_ms"] = get_rtt_ms();
	d["server_time"] = server_time;
	d["entities"] = tracked.size();
	d["newest_snapshot_seq"] = newest_seq;
	d["records_received"] = records_received;
	d["records_undecodable"] = records_undecodable;
	d["bytes_sent"] = link().get_bytes_sent();
	d["bytes_received"] = link().get_bytes_received();
	return d;
}

void PlanetNetClient::_bind_methods() {
	ClassDB::bind_method(D_METHOD("connect_to_server", "address", "port"), &PlanetNetClient::connect_to_server);
	ClassDB::bind_method(D_METHOD("disconnect_from_server"), &PlanetNetClient::disconnect_from_server);
	ClassDB::bind_method(D_METHOD("is_server_connected"), &PlanetNetClient::is_server_connected);
	ClassDB::bind_method(D_METHOD("poll", "delta"), &PlanetNetClient::poll);
	ClassDB::bind_method(D_METHOD("set_link_conditions", "latency_ms", "jitter_ms", "loss"), &PlanetNetClient::set_link_conditions);
	ClassDB::bind_method(D_METHOD("set_input", "move", "yaw", "buttons"), &PlanetNetClient::set_input, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("set_physics_space", "space"), &PlanetNetClient::set_physics_space);
	ClassDB::bind_method(D_METHOD("get_physics_space"), &PlanetNetClient::get_physics_space);
	ClassDB::bind_method(D_METHOD("set_collision_mask", "mask"), &PlanetNetClient::set_collision_mask);
	ClassDB::bind_method(D_METHOD("get_collision_mask"), &PlanetNetClient::get_collision_mask);
	ClassDB::bind_method(D_METHOD("add_exclude", "body"), &PlanetNetClient::add_exclude);
	ClassDB::bind_method(D_METHOD("clear_excludes"), &PlanetNetClient::clear_excludes);
	ClassDB::bind_method(D_METHOD("request_teleport", "point"), &PlanetNetClient::request_teleport);
	ClassDB::bind_method(D_METHOD("send_command", "line"), &PlanetNetClient::send_command);
	ADD_SIGNAL(MethodInfo("message", PropertyInfo(Variant::INT, "channel"), PropertyInfo(Variant::STRING, "text")));
	ADD_SIGNAL(MethodInfo("data_received", PropertyInfo(Variant::INT, "kind"), PropertyInfo(Variant::PACKED_BYTE_ARRAY, "bytes")));
	ClassDB::bind_method(D_METHOD("set_look", "look"), &PlanetNetClient::set_look);
	ClassDB::bind_method(D_METHOD("set_solid_type", "type", "radius"), &PlanetNetClient::set_solid_type);
	ClassDB::bind_method(D_METHOD("get_solid_types"), &PlanetNetClient::get_solid_types);
	ClassDB::bind_method(D_METHOD("set_bodied_type", "type", "on"), &PlanetNetClient::set_bodied_type, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("is_bodied_type", "type"), &PlanetNetClient::is_bodied_type);
	ClassDB::bind_method(D_METHOD("get_look"), &PlanetNetClient::get_look);
	ClassDB::bind_method(D_METHOD("get_entity_look", "id"), &PlanetNetClient::get_entity_look);
	ClassDB::bind_method(D_METHOD("get_entity_since", "id"), &PlanetNetClient::get_entity_since);
	ClassDB::bind_method(D_METHOD("get_predicted_velocity"), &PlanetNetClient::get_predicted_velocity);
	ClassDB::bind_method(D_METHOD("get_predicted_mode"), &PlanetNetClient::get_predicted_mode);
	ClassDB::bind_method(D_METHOD("is_predicted_crouching"), &PlanetNetClient::is_predicted_crouching);
	ClassDB::bind_method(D_METHOD("get_predicted_stamina"), &PlanetNetClient::get_predicted_stamina);
	ClassDB::bind_method(D_METHOD("is_predicted_exhausted"), &PlanetNetClient::is_predicted_exhausted);
	ClassDB::bind_method(D_METHOD("get_predicted_action"), &PlanetNetClient::get_predicted_action);
	ClassDB::bind_method(D_METHOD("get_predicted_action_ticks"), &PlanetNetClient::get_predicted_action_ticks);
	ClassDB::bind_method(D_METHOD("get_predicted_poise"), &PlanetNetClient::get_predicted_poise);
	ClassDB::bind_method(D_METHOD("get_health"), &PlanetNetClient::get_health);
	ClassDB::bind_method(D_METHOD("get_health_max"), &PlanetNetClient::get_health_max);
	ClassDB::bind_method(D_METHOD("set_ability_input", "abilities", "aim"), &PlanetNetClient::set_ability_input);
	ClassDB::bind_method(D_METHOD("get_predicted_combat"), &PlanetNetClient::get_predicted_combat);
	ClassDB::bind_method(D_METHOD("get_predicted_normal"), &PlanetNetClient::get_predicted_normal);
	ClassDB::bind_method(D_METHOD("get_local_entity_id"), &PlanetNetClient::get_local_entity_id);
	ClassDB::bind_method(D_METHOD("get_server_time_estimate"), &PlanetNetClient::get_server_time_estimate);
	ClassDB::bind_method(D_METHOD("get_render_time"), &PlanetNetClient::get_render_time);
	ClassDB::bind_method(D_METHOD("get_rtt_ms"), &PlanetNetClient::get_rtt_ms);
	ClassDB::bind_method(D_METHOD("set_interpolation_delay_ms", "ms"), &PlanetNetClient::set_interpolation_delay_ms);
	ClassDB::bind_method(D_METHOD("get_interpolation_delay_ms"), &PlanetNetClient::get_interpolation_delay_ms);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "interpolation_delay_ms", PROPERTY_HINT_RANGE, "0,500,1,suffix:ms"), "set_interpolation_delay_ms", "get_interpolation_delay_ms");
	ClassDB::bind_method(D_METHOD("add_carve", "centre", "radius"), &PlanetNetClient::add_carve);
	ClassDB::bind_method(D_METHOD("clear_carves"), &PlanetNetClient::clear_carves);
	ClassDB::bind_method(D_METHOD("add_shell", "centre", "inner_radius", "outer_radius"), &PlanetNetClient::add_shell);
	ClassDB::bind_method(D_METHOD("clear_shells"), &PlanetNetClient::clear_shells);
	ClassDB::bind_method(D_METHOD("set_player_key", "key"), &PlanetNetClient::set_player_key);
	ClassDB::bind_method(D_METHOD("get_player_key"), &PlanetNetClient::get_player_key);
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "player_key"), "set_player_key", "get_player_key");
	ClassDB::bind_method(D_METHOD("set_field", "field"), &PlanetNetClient::set_field);
	ClassDB::bind_method(D_METHOD("get_field"), &PlanetNetClient::get_field);
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "field", PROPERTY_HINT_RESOURCE_TYPE, "PlanetField3D"), "set_field", "get_field");
	ADD_PROPERTY(PropertyInfo(Variant::RID, "physics_space"), "set_physics_space", "get_physics_space");
	ADD_PROPERTY(PropertyInfo(Variant::INT, "collision_mask", PROPERTY_HINT_LAYERS_3D_PHYSICS), "set_collision_mask", "get_collision_mask");
	ClassDB::bind_method(D_METHOD("set_prediction_lead_ticks", "ticks"), &PlanetNetClient::set_prediction_lead_ticks);
	ClassDB::bind_method(D_METHOD("get_prediction_lead_ticks"), &PlanetNetClient::get_prediction_lead_ticks);
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "prediction_lead_ticks", PROPERTY_HINT_RANGE, "-10,10,0.1"), "set_prediction_lead_ticks", "get_prediction_lead_ticks");
	ClassDB::bind_method(D_METHOD("is_predicting"), &PlanetNetClient::is_predicting);
	ClassDB::bind_method(D_METHOD("get_predicted_tick"), &PlanetNetClient::get_predicted_tick);
	ClassDB::bind_method(D_METHOD("get_predicted_position"), &PlanetNetClient::get_predicted_position);
	ClassDB::bind_method(D_METHOD("get_up_at", "point"), &PlanetNetClient::get_up_at);
	ClassDB::bind_method(D_METHOD("get_ground_radius", "direction"), &PlanetNetClient::get_ground_radius);
	ClassDB::bind_method(D_METHOD("cast_ray", "from", "to"), &PlanetNetClient::cast_ray);
	ClassDB::bind_method(D_METHOD("in_sight", "from", "to", "slack"), &PlanetNetClient::in_sight);
	ClassDB::bind_method(D_METHOD("can_cast_at", "point"), &PlanetNetClient::can_cast_at);
	ClassDB::bind_method(D_METHOD("set_bend", "ground_radius", "radius", "sea_radius", "fade_start", "fade_end", "relief_start", "relief_end"), &PlanetNetClient::set_bend, DEFVAL(0.0), DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("shot_path", "from", "through", "range"), &PlanetNetClient::shot_path);
	ClassDB::bind_method(D_METHOD("shot_line", "from", "way", "through", "range", "above"), &PlanetNetClient::shot_line);
	ClassDB::bind_method(D_METHOD("pick", "eye", "dir", "range", "amount"), &PlanetNetClient::pick);
	ClassDB::bind_method(D_METHOD("shot_way", "from", "through"), &PlanetNetClient::shot_way);
	ClassDB::bind_method(D_METHOD("drawn_at", "eye", "point"), &PlanetNetClient::drawn_at);
	ClassDB::bind_method(D_METHOD("drawn_path", "eye", "dir", "range", "amount"), &PlanetNetClient::drawn_path);
	ClassDB::bind_method(D_METHOD("trace_path", "points"), &PlanetNetClient::trace_path);
	ClassDB::bind_method(D_METHOD("get_predicted_muzzle"), &PlanetNetClient::get_predicted_muzzle);
	ClassDB::bind_method(D_METHOD("get_bend"), &PlanetNetClient::get_bend);
	ClassDB::bind_method(D_METHOD("drawn_way", "from", "through"), &PlanetNetClient::drawn_way);
	ClassDB::bind_method(D_METHOD("get_entity_aim", "id"), &PlanetNetClient::get_entity_aim);
	ClassDB::bind_method(D_METHOD("is_inside", "point"), &PlanetNetClient::is_inside);
	ClassDB::bind_method(D_METHOD("get_predicted_rotation"), &PlanetNetClient::get_predicted_rotation);
	ClassDB::bind_method(D_METHOD("get_predicted_display_position"), &PlanetNetClient::get_predicted_display_position);
	ClassDB::bind_method(D_METHOD("set_frame_ahead", "seconds"), &PlanetNetClient::set_frame_ahead);
	ClassDB::bind_method(D_METHOD("get_predicted_display_rotation"), &PlanetNetClient::get_predicted_display_rotation);
	ClassDB::bind_method(D_METHOD("get_predicted_reference"), &PlanetNetClient::get_predicted_reference);
	ClassDB::bind_method(D_METHOD("get_predicted_position_at", "tick"), &PlanetNetClient::get_predicted_position_at);
	ClassDB::bind_method(D_METHOD("get_prediction_stats"), &PlanetNetClient::get_prediction_stats);
	ClassDB::bind_method(D_METHOD("get_predicted_frame", "tick"), &PlanetNetClient::get_predicted_frame);
	ClassDB::bind_method(D_METHOD("reset_prediction_stats"), &PlanetNetClient::reset_prediction_stats);
	ClassDB::bind_method(D_METHOD("get_entity_ids"), &PlanetNetClient::get_entity_ids);
	ClassDB::bind_method(D_METHOD("has_entity", "id"), &PlanetNetClient::has_entity);
	ClassDB::bind_method(D_METHOD("get_entity_type", "id"), &PlanetNetClient::get_entity_type);
	ClassDB::bind_method(D_METHOD("get_entity_update_tick", "id"), &PlanetNetClient::get_entity_update_tick);
	ClassDB::bind_method(D_METHOD("get_entity_position", "id"), &PlanetNetClient::get_entity_position);
	ClassDB::bind_method(D_METHOD("get_entity_rotation", "id"), &PlanetNetClient::get_entity_rotation);
	ClassDB::bind_method(D_METHOD("get_entity_velocity", "id"), &PlanetNetClient::get_entity_velocity);
	ClassDB::bind_method(D_METHOD("get_entity_pose", "id"), &PlanetNetClient::get_entity_pose);
	ClassDB::bind_method(D_METHOD("was_move_table_refused"), &PlanetNetClient::was_move_table_refused);
	ClassDB::bind_method(D_METHOD("set_move_hash_override", "hash"), &PlanetNetClient::set_move_hash_override);
	ClassDB::bind_static_method("PlanetNetClient", D_METHOD("get_move_table_hash"), &PlanetNetClient::get_move_table_hash);
	ClassDB::bind_method(D_METHOD("get_stats"), &PlanetNetClient::get_stats);

	ADD_SIGNAL(MethodInfo("connected", PropertyInfo(Variant::INT, "entity_id")));
	ADD_SIGNAL(MethodInfo("world_change", PropertyInfo(Variant::INT, "id"), PropertyInfo(Variant::VECTOR3, "point"),
			PropertyInfo(Variant::PACKED_BYTE_ARRAY, "data")));
	ClassDB::bind_method(D_METHOD("send_world_change", "point", "data"), &PlanetNetClient::send_world_change);
	ADD_SIGNAL(MethodInfo("disconnected"));
	ADD_SIGNAL(MethodInfo("switched", PropertyInfo(Variant::INT, "server_id")));
	// Just before "switched", when the move was into another zone: the transform from the old zone's frame
	// into the new one's, the servers', which carried the player and its prediction.
	ADD_SIGNAL(MethodInfo("carried", PropertyInfo(Variant::TRANSFORM3D, "carry")));
	ADD_SIGNAL(MethodInfo("space_changed", PropertyInfo(Variant::INT, "space")));
	ClassDB::bind_method(D_METHOD("get_space"), &PlanetNetClient::get_space);
	ADD_SIGNAL(MethodInfo("transfer_requested", PropertyInfo(Variant::STRING, "address"), PropertyInfo(Variant::INT, "port")));
	ClassDB::bind_method(D_METHOD("prepare_switch", "address", "port"), &PlanetNetClient::prepare_switch);
	ClassDB::bind_method(D_METHOD("set_use_terrain", "use"), &PlanetNetClient::set_use_terrain);
	ClassDB::bind_method(D_METHOD("get_water"), &PlanetNetClient::get_water);
	ClassDB::bind_method(D_METHOD("set_sky_shift", "offset", "from_tick", "before"), &PlanetNetClient::set_sky_shift);
	ClassDB::bind_method(D_METHOD("set_sea_drawn", "seconds"), &PlanetNetClient::set_sea_drawn);
	ClassDB::bind_method(D_METHOD("set_float_type", "type", "shape"), &PlanetNetClient::set_float_type);
	ClassDB::bind_method(D_METHOD("get_predicted_sea"), &PlanetNetClient::get_predicted_sea);
	ClassDB::bind_method(D_METHOD("water_over", "point"), &PlanetNetClient::water_over);
	ClassDB::bind_method(D_METHOD("water_flow_at", "point"), &PlanetNetClient::water_flow_at);
	ClassDB::bind_method(D_METHOD("water_drawn_over", "point"), &PlanetNetClient::water_drawn_over);
	ClassDB::bind_method(D_METHOD("water_column", "point"), &PlanetNetClient::water_column);
	ClassDB::bind_method(D_METHOD("get_predicted_deck"), &PlanetNetClient::get_predicted_deck);
	ClassDB::bind_method(D_METHOD("is_vessel_predicted", "id"), &PlanetNetClient::is_vessel_predicted);
	ClassDB::bind_method(D_METHOD("get_deck_transform", "id"), &PlanetNetClient::get_deck_transform);
	ClassDB::bind_method(D_METHOD("get_vessel", "id"), &PlanetNetClient::get_vessel);
	ClassDB::bind_method(D_METHOD("get_vessel_at", "id", "tick"), &PlanetNetClient::get_vessel_at);
	ClassDB::bind_method(D_METHOD("get_entity_deck", "id"), &PlanetNetClient::get_entity_deck);
	ClassDB::bind_method(D_METHOD("get_entity_berth", "id"), &PlanetNetClient::get_entity_berth);
	ClassDB::bind_method(D_METHOD("set_aim_point", "point"), &PlanetNetClient::set_aim_point);
	ClassDB::bind_method(D_METHOD("get_predicted_up"), &PlanetNetClient::get_predicted_up);
	ClassDB::bind_method(D_METHOD("get_entity_up", "id"), &PlanetNetClient::get_entity_up);
	ClassDB::bind_method(D_METHOD("get_predicted_berth"), &PlanetNetClient::get_predicted_berth);
	ClassDB::bind_method(D_METHOD("is_predicted_helm"), &PlanetNetClient::is_predicted_helm);
	ClassDB::bind_method(D_METHOD("get_use_terrain"), &PlanetNetClient::get_use_terrain);
	ClassDB::bind_method(D_METHOD("set_uniform_down", "down"), &PlanetNetClient::set_uniform_down);
	ClassDB::bind_method(D_METHOD("get_gravity"), &PlanetNetClient::get_gravity);
	ClassDB::bind_method(D_METHOD("get_uniform_down"), &PlanetNetClient::get_uniform_down);
	ClassDB::bind_method(D_METHOD("is_switch_pending"), &PlanetNetClient::is_switch_pending);
	ClassDB::bind_method(D_METHOD("get_switch_count"), &PlanetNetClient::get_switch_count);
	ClassDB::bind_method(D_METHOD("get_server_id"), &PlanetNetClient::get_server_id);
	// A swing the server judged, involving something this client sees: {attacker, target, result
	// (PlanetNet::HitResult: 1 struck, 2 blocked, 3 guard broken, 4 dodged), attack, damage, health, point}.
	ADD_SIGNAL(MethodInfo("hit", PropertyInfo(Variant::DICTIONARY, "hit")));
	ADD_SIGNAL(MethodInfo("cast", PropertyInfo(Variant::DICTIONARY, "cast")));
	// A bullet in flight (a cast with a speed) has landed: {shooter, tick it was fired, end, target (0 none)}.
	ADD_SIGNAL(MethodInfo("shot_landed", PropertyInfo(Variant::DICTIONARY, "landed")));
}
