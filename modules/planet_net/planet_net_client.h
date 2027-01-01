/**************************************************************************/
/*  planet_net_client.h                                                   */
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

// The client side: connects, keeps a synchronised copy of the server's clock, sends input every tick,
// acknowledges snapshots, and shows each entity interpolated between its received states at a fixed
// delay behind the server.
//
// See planet-demo's docs/NETWORKING.md. The server sends only what is near, and only what changed
// since a state this client acknowledged, so entities are tracked individually: each keeps the states
// it arrived with, which are both its interpolation history and the baselines deltas refer to.
//
// The local player is predicted: the client runs the same walker as the server (planet_net_walker.h)
// a little ahead of the server's clock, so its input for a tick arrives before the server simulates
// that tick. Each snapshot carries the server's exact state after the last input it applied; when the
// prediction for that tick differs, the client takes the server's state and replays its stored
// inputs, and the visible jump is smoothed away over a tenth of a second.

#include "planet_net_link.h"
#include "planet_net_protocol.h"
#include "planet_vessel.h"
#include "planet_net_walker.h"

#include "core/object/ref_counted.h"
#include "core/templates/hash_set.h"

class PlanetNetClient : public RefCounted {
	GDCLASS(PlanetNetClient, RefCounted);

public:
	// States kept per entity. Must cover MAX_BASELINE_AGE ticks at the fastest update rate.
	static constexpr int ENTITY_HISTORY = 64;
	static constexpr int INPUT_REDUNDANCY = 4;
	// Inputs sent to a standby server, at most: every one still held (the prediction's lead and then some).
	static constexpr int STANDBY_INPUTS = 255;
	// Predicted ticks kept for reconciliation: must cover a round trip plus the lead.
	static constexpr int PREDICTION_FRAMES = 128;
	static constexpr int CLOCK_SAMPLES = 16;
	static constexpr double CLOCK_SLIP_TICKS = 1.0; // past what their round trips allow, two samples disagree

private:
	struct Sample {
		uint32_t tick = 0;
		PlanetNet::Wire wire;
		PlanetNet::EntityState state;
	};

	struct Tracked {
		LocalVector<Sample> samples; // oldest first
		mutable double shift_for = -1.0; // the drawn moment `shift` was worked out for
		mutable double shift = 0.0;
	};

	struct ClockSample {
		double rtt = 0.0;
		double offset = 0.0;
	};

	struct Frame {
		uint32_t tick = 0;
		PlanetNet::WalkerInput input;
		PlanetNet::WalkerState state; // after applying input
		uint32_t view = 0; // the tick others were being drawn at when the input was chosen
	};
	// The two predicted frames either side of the drawn moment and the place between them (false: none
	// yet, or just reset -- draw the newest).
	bool _display_pair(const Frame *&r_before, const Frame *&r_after, double &r_t) const;
	static constexpr double DISPLAY_LAG_TICKS = 1.5;

	// Two connections: the server this client plays on, and -- ahead of a switch (MSG_TRANSFER) -- the
	// next, on standby (docs/SERVER_MESH.md). A switch swaps them.
	PlanetNetLink links[2];
	int peers[2] = { 0, 0 };
	int primary = 0;
	PlanetNetLink &link() { return links[primary]; }
	const PlanetNetLink &link() const { return links[primary]; }
	PlanetNetLink &standby() { return links[1 - primary]; }
	bool standby_up = false; // connected, hello sent
	bool standby_ready = false; // welcomed with no entity: inputs go there too
	// Heard on it before its welcome with our player (CHANNEL_WORLD): handled once that is here.
	LocalVector<LocalVector<uint8_t>> standby_early;
	String standby_address;
	int standby_port = 0;
	int switch_count = 0;
	double switched_at = -1.0; // `clock` at the last switch
	HashSet<uint64_t> stale; // entities from before the last switch the new server has not mentioned yet
	void _poll_standby();
	void _promote(uint16_t p_server_id, uint64_t p_entity, const Transform3D *p_carry = nullptr);
	static bool _read_carry(PlanetNet::Reader &r_reader, Transform3D &r_carry);
	// Handed here from another zone (a welcome with a carry): the inputs of ticks before `carry_until` were
	// chosen in the old zone's frame, and are replayed turned by `carry_turn`, as the server applies them.
	bool carry_active = false;
	Basis carry_turn;
	uint32_t carry_until = 0;
	PlanetNet::WalkerInput _input_of(const Frame &p_frame) const;
	void _send_hello(PlanetNetLink &r_link, int p_peer, uint8_t p_flags);
	bool link_up = false;
	bool welcomed = false;
	// The server's move table was not this client's, and it left (planet_net_moves.h). A test sets the
	// hash it claims to have, to see that happen.
	bool move_table_refused = false;
	// The player's health, as the server last said (MSG_HEALTH; not predicted: blows are the server's).
	int health = 0;
	int health_max = 0;
	uint64_t move_hash_override = 0;
	uint64_t local_entity = 0;
	uint16_t server_id = 0;
	// The space the server runs (its welcome): 0 the planet, else a zone, whose walker has no terrain and a
	// uniform down. A change is signalled (space_changed) for the game to show the other place.
	uint64_t space = 0;
	void _read_space(PlanetNet::Reader &r_reader);
	// A word about our player this far from the prediction is a jump, not an error: taken as it is, not
	// smoothed (a zone entered, a teleport by another server's say).
	static constexpr double SNAP_DISTANCE = 25.0;
	PlanetNet::Regions regions;

	// Seconds since connect_to_server(), advanced by poll().
	double clock = 0.0;
	// The estimate of the server's clock in ticks, advanced with the local clock and steered towards
	// the lowest-round-trip sample.
	double server_time = 0.0;
	bool clock_valid = false;
	bool clock_behind = false; // the server is past the prediction: the next sample replaces the rest
	LocalVector<ClockSample> clock_samples;
	uint32_t next_clock_sample = 0;
	double ping_timer = 0.0;
	double last_rtt = 0.0;
	double smoothed_rtt = 0.0; // the round trip, filtered (a tenth of each new one)
	// How far ahead of the server's clock the prediction runs, moved toward half the smoothed round trip
	// plus the lead at LEAD_SLEW ticks a second; further off than LEAD_JUMP_TICKS, it jumps.
	double lead_offset = 0.0;
	bool lead_valid = false;
	static constexpr double LEAD_SLEW = 1.0;
	static constexpr double LEAD_JUMP_TICKS = 3.0;

	double interpolation_delay_ticks = 3.0;
	HashMap<uint64_t, Tracked> tracked;
	HashMap<uint16_t, uint64_t> handles; // bound by FULL records, released by removals
	// Newest snapshot sequence decoded, and which of the 32 before it were: sent back with input.
	uint32_t newest_seq = 0;
	uint32_t ack_bits = 0;
	uint64_t records_received = 0;
	uint64_t records_undecodable = 0;

	PlanetNet::WalkerInput input;
	uint32_t last_ack_tick = 0;

	PlanetNet::Walker walker;
	String player_key;
	double prediction_lead_ticks = 2.0;
	bool predicting = false;
	uint32_t predicted_tick = 0;
	PlanetNet::WalkerState predicted;
	LocalVector<Frame> frames; // oldest first
	// Teleports asked for, mod 256. Word about our player from before the server applied the latest is
	// ignored; the first from after it restarts prediction (see request_teleport).
	uint8_t teleports_requested = 0;
	uint64_t look = 0;
	void _send_look();
	HashMap<int, double> solid_types;
	HashSet<int> bodied_types;
	void _gather_bodies();
	// What floats (planet-demo docs/SWIMMING.md): its shapes, as the server has them; the decks near the player at a
	// predicted tick, as far as this client knows; and how far the sea has gone, up or down, between the moment a
	// thing in it was at `p_seconds` and the moment the sea is drawn at (`sea_drawn`, s; below 0, not said).
	HashMap<int, PlanetNet::FloatShape> float_types;
	double sea_drawn = -1.0;
	void _gather_decks(uint32_t p_tick);
	double _sea_gone(const Vector3 &p_point, double p_seconds) const;
	double _ship_shift(uint64_t p_id, const PlanetNet::FloatShape &p_shape, const PlanetNet::EntityState &p_state, double p_seconds) const;
	double _shift_of(uint64_t p_id, const PlanetNet::EntityState &p_state) const;
	double _float_shift(const PlanetNet::FloatShape &p_shape, const PlanetNet::EntityState &p_state, double p_seconds) const;
	// The vessels near the player (planet-demo docs/SHIPS.md), predicted beside it: the server's exact state of each from
	// the newest snapshot, stepped on to the predicted tick by the server's own step, each tick kept. What is drawn is
	// between two of them, at the moment the player is drawn at, with what a correction moved it fading out.
	struct VesselTrack {
		uint32_t first = 0; // the tick of ticks[0]
		LocalVector<PlanetNet::Vessel> ticks;
		Vector3 off; // drawn this far from the prediction
		Quaternion off_turn;
		const PlanetNet::Vessel *at(uint32_t p_tick) const {
			return p_tick >= first && p_tick - first < ticks.size() ? &ticks[p_tick - first] : nullptr;
		}
		PlanetNet::Vessel *at(uint32_t p_tick) {
			return p_tick >= first && p_tick - first < ticks.size() ? &ticks[p_tick - first] : nullptr;
		}
	};
	HashMap<uint64_t, VesselTrack> vessels;
	uint32_t vessels_tick = 0; // the tick of the newest word of them
	static constexpr double VESSEL_FADE = 0.18; // s a correction of one fades over
	static constexpr double VESSEL_SNAP = 12.0; // m: further, it is not smoothed
	uint64_t vessel_words = 0;
	uint64_t vessel_exact = 0;
	double vessel_worst = 0.0;
	void _step_vessels(uint32_t p_tick);
	void _steer(uint32_t p_tick, const PlanetNet::WalkerState &p_state, const PlanetNet::WalkerInput &p_input);
	void _on_vessels(uint32_t p_tick, const LocalVector<PlanetNet::Vessel> &p_words);
	double _display_moment() const { return display_target + frame_ahead_ticks - DISPLAY_LAG_TICKS; }
	bool _vessel_between(const VesselTrack &p_track, double p_moment, PlanetNet::Vessel &r_vessel) const;
	bool _drawn_vessel(uint64_t p_id, PlanetNet::Vessel &r_vessel) const;
	Vector3 _step_apart(const PlanetNet::WalkerState &p_before, const PlanetNet::WalkerState &p_after) const;
	// The decks as they are drawn, for a ray that asks what is on the screen (cast_ray).
	void _gather_drawn_decks(LocalVector<PlanetNet::Walker::Deck> &r_decks) const;
	void _push_deck(uint64_t p_id, const PlanetNet::FloatShape &p_shape, const Vector3 &p_position, const Quaternion &p_rotation, const Vector3 &p_velocity, const Vector3 &p_turning, bool p_taken, LocalVector<PlanetNet::Walker::Deck> &r_decks) const;
	bool _deck_under(const PlanetNet::EntityState &p_who, PlanetNet::EntityState &r_deck) const;
	bool _drawn_deck(uint64_t p_id, Transform3D &r_xf) const;
	bool _drawn_ship(uint64_t p_id, Transform3D &r_xf) const;
	// Something the server said happened at a place, at a tick: aboard a ship, there on it as it is drawn.
	Vector3 _drawn_point(const Vector3 &p_point, uint32_t p_tick) const;
	Vector3 _drawn_at(const PlanetNet::WalkerState &p_state, double p_tick) const;
	// set_aim_point: the ship it is on (0: the world), and where there.
	bool aim_placed = false;
	uint64_t aim_on = 0;
	Vector3 aim_place;
	void _place_aim();
	bool teleport_restart = false;
	uint32_t last_confirmed_tick = 0;
	Vector3 smoothing; // visual offset left by the last corrections, decaying to zero
	double display_target = 0.0; // the prediction's clock at the last poll (ticks, fractional)
	double frame_ahead_ticks = 0.0; // set_frame_ahead
	uint64_t prediction_compared = 0;
	uint64_t prediction_exact = 0;
	uint64_t prediction_corrections = 0;
	uint64_t prediction_resets = 0;
	double prediction_worst = 0.0;

	void _handle(const LocalVector<uint8_t> &p_data);
	void _on_snapshot(PlanetNet::Reader &r_reader);
	void _mark_received(uint32_t p_seq);
	void _on_pong(double p_sent_clock, double p_server_ticks);
	void _update_clock(double p_delta);
	void _send_ping();
	void _send_input();
	void _write_inputs(PlanetNet::Writer &r_writer, uint32_t p_count) const;
	void _advance_prediction(double p_delta);
	void _confirm(uint32_t p_tick, const PlanetNet::WalkerState &p_state);
	bool _sample(uint64_t p_id, PlanetNet::EntityState &r_state) const;

protected:
	static void _bind_methods();

public:
	Error connect_to_server(const String &p_address, int p_port);
	// Connects to the next server on standby, ahead of a switch (docs/SERVER_MESH.md): inputs go to both
	// until the next server says it has the player, and then it is the one. A server's MSG_TRANSFER does
	// this by itself.
	Error prepare_switch(const String &p_address, int p_port);
	bool is_switch_pending() const { return standby_up; }
	int get_switch_count() const { return switch_count; }
	int get_server_id() const { return int(server_id); }
	int64_t get_space() const { return int64_t(space); }
	void disconnect_from_server();
	// True once the server has welcomed us and assigned our entity.
	bool is_server_connected() const { return welcomed; }
	bool was_move_table_refused() const { return move_table_refused; }
	void set_move_hash_override(int64_t p_hash) { move_hash_override = uint64_t(p_hash); }
	// The move table compiled in (planet_net_moves.h), by its hash.
	static int64_t get_move_table_hash() { return int64_t(PlanetNet::moves().hash); }
	void poll(double p_delta);

	void set_link_conditions(double p_latency_ms, double p_jitter_ms, double p_loss);

	// move is (right, forward) in [-1, 1]; yaw is the heading in radians from the walker's reference
	// (get_predicted_reference); buttons are PlanetNet::WalkerButton bits: 1 jump, 2 sprint, 4 let go.
	void set_input(const Vector2 &p_move, float p_yaw, int p_buttons = 0);
	// The ability slots held (bit k: slot k) and where an aimed one goes, as an offset from the player
	// (zero: straight ahead). Held until changed, like the buttons. docs/COMBAT_DESIGN.md.
	void set_ability_input(int p_abilities, const Vector3 &p_aim);
	// Asks the server to put our player on the ground at a point (PlanetNetServer::allow_teleport).
	// The prediction moves there at once.
	void request_teleport(const Vector3 &p_point);
	// A console line to the server (MSG_COMMAND), raw; what it says back comes as `message(channel, text)`.
	void send_command(const String &p_line);
	// How our player is drawn to everyone else (EntityState::look): sent now if connected, and again on
	// every welcome, so a reconnect keeps it. 0 sends nothing.
	// Bodies the walkers cannot pass through (Walker::body_feet): entities of these types, each type its
	// radius. Server and clients must name the same, or a client predicts walking through what the
	// server stops it at. The game sets them (players, its training dummy); none by default.
	void set_solid_type(int p_type, double p_radius) {
		if (p_radius > 0.0) {
			solid_types[p_type] = p_radius;
		} else {
			solid_types.erase(p_type);
		}
	}
	Dictionary get_solid_types() const {
		Dictionary d;
		for (const KeyValue<int, double> &E : solid_types) {
			d[E.key] = E.value;
		}
		return d;
	}
	// Entities of these types have bodies of their own (PlanetNet::BodyShape, in their look): animals. As solid as the types
	// above, and shot and struck where that is. Server and clients must name the same.
	void set_bodied_type(int p_type, bool p_on = true) {
		if (p_on) {
			bodied_types.insert(p_type);
		} else {
			bodied_types.erase(p_type);
		}
	}
	bool is_bodied_type(int p_type) const { return bodied_types.has(p_type); }
	void set_look(int64_t p_look);
	int64_t get_look() const { return int64_t(look); }

	int64_t get_local_entity_id() const { return int64_t(local_entity); }
	double get_server_time_estimate() const { return server_time; }
	double get_render_time() const { return server_time - interpolation_delay_ticks + frame_ahead_ticks; }
	// Drawing: how far past the last poll this frame is drawn (seconds; the game's physics interpolation
	// fraction of a step), so what is drawn -- the player between its predicted ticks, others between
	// their states -- is where it is at the frame's moment, every frame, not at the last step's. poll()
	// sets it back to 0: the simulation reads its own clock.
	void set_frame_ahead(double p_seconds) { frame_ahead_ticks = MAX(p_seconds, 0.0) * PlanetNet::TICK_HZ; }
	double get_rtt_ms() const { return last_rtt * 1000.0; }
	void set_interpolation_delay_ms(double p_ms) { interpolation_delay_ticks = p_ms * 0.001 * PlanetNet::TICK_HZ; }
	double get_interpolation_delay_ms() const { return interpolation_delay_ticks * 1000.0 / PlanetNet::TICK_HZ; }

	// Asks the server to make a change to the world (see PlanetNetServer::WorldChange). It arrives back,
	// if the server accepts it, as world_change -- as do everyone else's changes near this client.
	void send_world_change(const Vector3 &p_point, const PackedByteArray &p_data);

	// Who this player is. Reconnecting with the same key restores the same entity where it was left.
	// Empty: anonymous, not saved. Stand-in for accounts, which do not exist yet.
	void set_player_key(const String &p_key) { player_key = p_key; }
	String get_player_key() const { return player_key; }

	// The holes to predict on: see PlanetNetServer::add_carve.
	void add_carve(const Vector3 &p_centre, double p_radius) {
		walker.carve_centres.push_back(p_centre);
		walker.carve_radii.push_back(p_radius);
	}
	void clear_carves() {
		walker.carve_centres.clear();
		walker.carve_radii.clear();
	}

	// Shells: solid between two radii about a centre (inner 0: a ball). Both ends must hold the same.
	void add_shell(const Vector3 &p_centre, double p_inner, double p_outer) {
		walker.shell_centres.push_back(p_centre);
		walker.shell_inner.push_back(MAX(p_inner, 0.0));
		walker.shell_outer.push_back(MAX(p_outer, p_inner));
	}
	void clear_shells() {
		walker.shell_centres.clear();
		walker.shell_inner.clear();
		walker.shell_outer.clear();
	}

	// Colliders the walker stands on and climbs, besides the analytic ground (planet_net_walker.h): a
	// physics space, which layers of it, and bodies to ignore. Server and clients must see the same
	// colliders on these layers, or predictions miss wherever they differ.
	void set_physics_space(const RID &p_space) { walker.space = p_space; }
	RID get_physics_space() const { return walker.space; }
	void set_collision_mask(uint32_t p_mask) { walker.collision_mask = p_mask; }
	uint32_t get_collision_mask() const { return walker.collision_mask; }
	void add_exclude(const RID &p_body) { walker.exclude.insert(p_body); }
	void clear_excludes() { walker.exclude.clear(); }

	// A zone's walker (PlanetNetServer::set_use_terrain, set_uniform_down): the server's, or every step
	// is mispredicted.
	void set_use_terrain(bool p_use) { walker.use_terrain = p_use; }
	bool get_use_terrain() const { return walker.use_terrain; }
	void set_uniform_down(const Vector3 &p_down) { walker.uniform_down = p_down; }
	Vector3 get_uniform_down() const { return walker.uniform_down; }
	// The zone's gravity, as its server said (PlanetNetServer::set_gravity).
	double get_gravity() const { return walker.gravity; }
	// The terrain to predict on: must be the server's field, or prediction never matches.
	void set_field(const Ref<PlanetField3D> &p_field) { walker.field = p_field; }
	Ref<PlanetField3D> get_field() const { return walker.field; }
	// Extra ticks of input lead over half the round trip, to absorb jitter.
	void set_prediction_lead_ticks(double p_ticks) { prediction_lead_ticks = p_ticks; }
	double get_prediction_lead_ticks() const { return prediction_lead_ticks; }
	bool is_predicting() const { return predicting; }
	int get_predicted_tick() const { return int(predicted_tick); }
	// The local player where it should be drawn: predicted, with corrections smoothed.
	Vector3 get_predicted_position() const { return predicted.position + smoothing; }
	// The world as the predicted player's walker sees it -- the same walker, field, colliders and rules as the
	// server's -- for whoever draws or aims for the player (PlayerRig): the game's questions about where the
	// player is go here, not to a walker of its own (planet-demo docs/ARCHITECTURE.md, "One path").
	Vector3 get_up_at(const Vector3 &p_point) const { return walker.up_at(p_point); }
	double get_ground_radius(const Vector3 &p_dir) const { return walker.ground_radius(p_dir.normalized()); }
	// The ships in the way are where they are drawn: what asks looks at the screen.
	Variant cast_ray(const Vector3 &p_from, const Vector3 &p_to) {
		LocalVector<PlanetNet::Walker::Deck> drawn;
		_gather_drawn_decks(drawn);
		SWAP(drawn, walker.decks);
		Vector3 on;
		const bool met = walker.cast(p_from, p_to, on);
		SWAP(drawn, walker.decks);
		return met ? Variant(on) : Variant();
	}
	bool in_sight(const Vector3 &p_from, const Vector3 &p_to, double p_slack) {
		LocalVector<PlanetNet::Walker::Deck> drawn;
		_gather_drawn_decks(drawn);
		SWAP(drawn, walker.decks);
		const bool seen = walker.sees(p_from, p_to, p_slack);
		SWAP(drawn, walker.decks);
		return seen;
	}
	// From the predicted player's feet, as the server judges it from the player's.
	bool can_cast_at(const Vector3 &p_point) const { return walker.can_cast_from(predicted.position, p_point); }
	bool is_inside(const Vector3 &p_point) const { return walker.inside(p_point); }
	// Guns (planet-demo docs/SHOOTER.md): the bend shots take, as the server's (set_bend there); a shot's path
	// from a muzzle through a point; a line drawn straight from an eye flattened by `amount` -- the camera's,
	// for what is under the crosshair; the first surface along a path, {point, normal, chord} or {}; and where
	// the predicted player's shot would start.
	void set_bend(double p_ground_radius, double p_radius, double p_sea_radius, double p_fade_start, double p_fade_end, double p_relief_start, double p_relief_end) {
		walker.set_bend(p_ground_radius, p_radius, p_sea_radius, p_fade_start, p_fade_end, p_relief_start, p_relief_end);
	}
	PackedVector3Array shot_path(const Vector3 &p_from, const Vector3 &p_through, double p_range) const { return walker.shot_path_points(p_from, p_through, p_range); }
	// A shot as it is to be drawn, true points (Walker::shot_line_points): fired the way `p_way`, a cast's.
	PackedVector3Array shot_line(const Vector3 &p_from, const Vector3 &p_way, const Vector3 &p_through, double p_range, bool p_above) const { return walker.shot_line_points(p_from, p_way, p_through, p_range, p_above); }
	// What is under the crosshair, each thing where it is drawn (Walker::pick), the ships as they are on the screen; and the way
	// the predicted player's shot goes to pass through a point there.
	Dictionary pick(const Vector3 &p_eye, const Vector3 &p_dir, double p_range, double p_amount) {
		LocalVector<PlanetNet::Walker::Deck> drawn;
		_gather_drawn_decks(drawn);
		SWAP(drawn, walker.decks);
		const Dictionary d = walker.pick(p_eye, p_dir, p_range, p_amount, predicted.deck);
		SWAP(drawn, walker.decks);
		return d;
	}
	Vector3 shot_way(const Vector3 &p_from, const Vector3 &p_through) {
		LocalVector<PlanetNet::Walker::Deck> drawn;
		_gather_drawn_decks(drawn);
		SWAP(drawn, walker.decks);
		const Vector3 way = walker.shot_way(p_from, p_through, predicted.deck);
		SWAP(drawn, walker.decks);
		return way;
	}
	// Where a point is drawn for an eye at `p_eye`, on the planet's own terms: a shot's end, along the line it is seen on.
	Vector3 drawn_at(const Vector3 &p_eye, const Vector3 &p_point) const { return walker.bend_at(p_eye).to_drawn(p_eye, p_point); }
	PackedVector3Array drawn_path(const Vector3 &p_eye, const Vector3 &p_dir, double p_range, double p_amount) const { return walker.drawn_path_points(p_eye, p_dir, p_range, p_amount); }
	Dictionary trace_path(const PackedVector3Array &p_points) {
		LocalVector<PlanetNet::Walker::Deck> drawn;
		_gather_drawn_decks(drawn);
		SWAP(drawn, walker.decks);
		const Dictionary d = walker.trace_points(p_points);
		SWAP(drawn, walker.decks);
		return d;
	}
	Vector3 get_predicted_muzzle() const { return walker.muzzle(predicted); }
	Dictionary get_bend() const { return walker.bend_info(); }
	Vector3 drawn_way(const Vector3 &p_from, const Vector3 &p_through) const { return walker.drawn_way(p_from, p_through); }
	// Another entity's aim, as the server says it: {pitch (radians; NAN, not aiming a gun), glint 0..1}.
	Dictionary get_entity_aim(int64_t p_id) const;
	// For drawing: between the last two predicted ticks by this frame's place between them (a tick behind
	// the newest). The game's decisions take the newest, get_predicted_position.
	Vector3 get_predicted_display_position() const;
	Quaternion get_predicted_display_rotation() const;
	Quaternion get_predicted_rotation() const { return predicted.rotation; }
	// Aboard, over the deck: a body stands still on a raft under way.
	Vector3 get_predicted_velocity() const {
		Transform3D xf;
		if (predicted.deck != 0 && _drawn_deck(predicted.deck, xf)) {
			return xf.basis.xform(predicted.drift);
		}
		return predicted.velocity;
	}
	// PlanetNet::WalkerMode: 0 on the ground, 1 in the air, 2 climbing, 3 gliding.
	int get_predicted_mode() const { return int(predicted.mode); }
	// The sea (planet-demo docs/SWIMMING.md). Whether there is any here is the server's to say (its welcome); the sky's
	// offset, as the server has it, and the moment of the sky's clock the sea is drawn at this frame, both the game's.
	bool get_water() const { return walker.water.on; }
	void set_sky_shift(double p_offset, double p_from_tick, double p_before) {
		walker.water.sky_offset = p_offset;
		walker.water.sky_from = p_from_tick;
		walker.water.sky_before = p_before;
	}
	void set_sea_drawn(double p_seconds) { sea_drawn = p_seconds < 0.0 ? -1.0 : std::fmod(p_seconds, PlanetNet::SeaWaves::ROUND_S); }
	void set_float_type(int p_type, const Dictionary &p_shape) {
		PlanetNet::FloatShape s;
		ERR_FAIL_COND(!s.take(p_shape));
		float_types[p_type] = s;
	}
	// How rough the sea is round the player, as its prediction has it; how much water is over a point in it at the
	// newest predicted tick, and at the moment drawn.
	double get_predicted_sea() const { return double(predicted.sea) / 1000.0; }
	double water_over(const Vector3 &p_point) const { return walker.wet_at(p_point, get_predicted_sea(), walker.water.seconds_at(double(predicted_tick))).over; }
	// How the sea carries what is at a point, m/s (Walker::flow_at): a body swimming is posed by how it goes through the
	// water, not over the ground.
	Vector3 water_flow_at(const Vector3 &p_point) const {
		const double seconds = walker.water.seconds_at(server_time);
		const PlanetNet::Walker::Wet wet = walker.wet_at(p_point, get_predicted_sea(), seconds);
		return wet.on ? walker.flow_at(p_point, get_predicted_sea(), seconds, wet.over - walker.float_depth) : Vector3();
	}
	double water_drawn_over(const Vector3 &p_point) const { return walker.wet_at(p_point, get_predicted_sea(), sea_drawn >= 0.0 ? sea_drawn : walker.water.seconds_at(server_time)).over; }
	double water_column(const Vector3 &p_point) const { return walker.wet_at(p_point, get_predicted_sea(), walker.water.seconds_at(double(predicted_tick))).column; }
	// What the player stands on that floats (0: nothing), its place on it, and whether it is at its oar.
	int64_t get_predicted_deck() const { return int64_t(predicted.deck); }
	Vector3 get_predicted_berth() const { return predicted.berth; }
	bool is_predicted_helm() const { return predicted.deck != 0 && (predicted.flags & PlanetNet::FLAG_HELM); }
	// Vessels: whether one is predicted here, its frame as it is drawn (its deck's: a rider's place in it is its berth),
	// and what is known of it as drawn: {helmsman, stick, turn, velocity, spin (about its up), whirl (rad/s about its own axes), throttle, locked, kept_turn, knock (m/s it last met something at), up}.
	bool is_vessel_predicted(int64_t p_id) const { return vessels.has(uint64_t(p_id)); }
	Transform3D get_deck_transform(int64_t p_id) const {
		Transform3D xf;
		_drawn_deck(uint64_t(p_id), xf);
		return xf;
	}
	Dictionary get_vessel(int64_t p_id) const;
	// The same of what a vessel is predicted at, at a tick still held: {position, rotation, velocity}, or {}.
	Dictionary get_vessel_at(int64_t p_id, int p_tick) const;
	// What another entity stands on that moves (0: nothing), and where on it, as drawn.
	int64_t get_entity_deck(int64_t p_id) const;
	Vector3 get_entity_berth(int64_t p_id) const;
	// Which way is up for whoever is aboard a ship -- its floor's -- as drawn; the world's for anyone else.
	Vector3 get_predicted_up() const;
	Vector3 get_entity_up(int64_t p_id) const;
	// What the next ticks' input aims at (set_ability_input's aim, until it is set again): what is at `p_point` on the screen.
	// Each tick is told of it as an offset from where the player is at that tick -- a ship takes them 2 m in one -- and where it
	// is then: something on a ship goes with that, anything else stays where it is.
	void set_aim_point(const Vector3 &p_point);
	bool is_predicted_crouching() const { return (predicted.flags & PlanetNet::FLAG_CROUCH) != 0; }
	// Stamina in the walker's units (0..stamina_max), and whether it is spent out and refilling.
	int get_predicted_stamina() const { return int(predicted.stamina); }
	bool is_predicted_exhausted() const { return (predicted.flags & PlanetNet::FLAG_EXHAUSTED) != 0; }
	// PlanetNet::WalkerAction (0 none, 1 dodge) and how many ticks into it.
	int get_predicted_action() const { return int(predicted.action); }
	int get_predicted_action_ticks() const { return int(predicted.action_ticks); }
	int get_predicted_poise() const { return int(predicted.poise); }
	int get_health() const { return health; }
	int get_health_max() const { return health_max; }
	// The predicted player's combat state: {poise, focus, loadout: [move ids], cooldowns: [ticks], aim}.
	Dictionary get_predicted_combat() const { return PlanetNet::combat_of(predicted); }
	// Climbing: the outward normal of the face held.
	Vector3 get_predicted_normal() const { return predicted.normal; }
	// The direction yaw is measured from at the predicted position (WalkerState::reference). A game
	// turns its camera heading into input yaw with this: atan2(heading . (reference x up), heading .
	// reference).
	Vector3 get_predicted_reference() const {
		Transform3D ship;
		if (_drawn_ship(predicted.deck, ship)) {
			return ship.basis.xform(predicted.reference); // its floor's own, as the game sees it
		}
		const PlanetNet::Walker::Deck *d = predicted.deck != 0 ? walker.deck_of(predicted.deck) : nullptr;
		return PlanetNet::Walker::transport(d != nullptr ? d->xf.basis.xform(predicted.reference) : predicted.reference, walker.up_at(predicted.position));
	}
	// The raw prediction for a tick still in the history, or Vector3() if it is not.
	Vector3 get_predicted_position_at(int p_tick) const;
	Dictionary get_prediction_stats() const;
	void reset_prediction_stats();
	// The input predicted with at a tick still in the history: {tick, move, yaw, position}, or {}.
	Dictionary get_predicted_frame(int p_tick) const;

	// Entities the server has told us about and not yet removed.
	PackedInt64Array get_entity_ids() const;
	bool has_entity(int64_t p_id) const { return tracked.has(uint64_t(p_id)); }
	int get_entity_type(int64_t p_id) const;
	// Server tick of the newest state received for the entity, or -1. Entities that do not change are
	// not resent, so for them this stays old by design.
	int get_entity_update_tick(int64_t p_id) const;
	// Interpolated at get_render_time().
	Vector3 get_entity_position(int64_t p_id) const;
	Quaternion get_entity_rotation(int64_t p_id) const;
	Vector3 get_entity_velocity(int64_t p_id) const;
	// What the entity's body is doing (PlanetNet::pose_of: walk mode | action << 4).
	int get_entity_pose(int64_t p_id) const;
	// The look the entity's player chose (set_look), 0 if none has reached us.
	int64_t get_entity_look(int64_t p_id) const;
	// Seconds since what is seen of it began to be so: its look and velocity are those of the next state from the last on --
	// or, after a while with none (it stood still), from the interpolation delay before that, whenever that came. Less than 0:
	// that is already here, and not yet due. What is started by it starts when the server has it start.
	double get_entity_since(int64_t p_id) const;

	Dictionary get_stats() const;

	~PlanetNetClient() {
		links[0].close();
		links[1].close();
	}
};
