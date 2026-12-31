/**************************************************************************/
/*  planet_net_protocol.h                                                 */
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

// The wire format shared by PlanetNetServer and PlanetNetClient. See planet-demo's docs/NETWORKING.md.
//
// Everything is little-endian, which every platform the game targets is; values are copied byte for
// byte, so a double written on one machine reads back as the same double on another.

#include "planet_net_moves.h"

#include "core/math/math_funcs.h"
#include "core/math/planet_lattice.h"
#include "core/math/quaternion.h"
#include "core/math/vector3.h"
#include "core/string/ustring.h"
#include "core/templates/local_vector.h"

#include <cstdint>
#include <cstring>

namespace PlanetNet {

// Simulation ticks per second on the server, and snapshots per second to each client.
constexpr int TICK_HZ = 30;
constexpr int SNAPSHOT_HZ = 20;

// 0: reliable ordered control (hello, welcome). 1: unreliable sequenced state (snapshots, input, clock).
// 2: reliable ordered world changes, for voxel edits later.
constexpr int CHANNEL_CONTROL = 0;
constexpr int CHANNEL_STATE = 1;
constexpr int CHANNEL_WORLD = 2;
constexpr int CHANNEL_COUNT = 3;

constexpr uint16_t PROTOCOL_VERSION = 37; // 37: a hit tells which part of it; 36: a shot goes where its shooter saw it aimed, aboard or not, and is told of with its way; 34: a ship keeps the speed it is set to, and its controls can be locked; 33: it turns about all three of its axes; 31: the sea carries what is in it, guns are used in it (the same wire, another walker)

enum MessageType : uint8_t {
	MSG_HELLO = 1, // client -> server: u16 version, u8 flags (HelloFlags), u16 n, n bytes of player key
	//              (UTF-8; empty: anonymous)
	MSG_WELCOME, // server -> client: u16 version, u16 server id, u64 your entity, f64 region radius,
	//              u32 regions per face edge, f64 walk speed, u64 the move table's hash (a client whose
	//              table differs leaves: it would mispredict every move), u64 space (0 the planet, else a
	//              zone: docs/SERVER_MESH.md), u8 terrain under the walker, f64 x3 uniform down (zero:
	//              toward the planet's centre), f64 gravity, u8 whether there is water to swim in, u8 carried: 1 if your player was handed here from another
	//              zone, then f64 x12 the carry (basis rows, origin) from that zone's frame into this one's
	MSG_PING, // client -> server: f64 client clock (s)
	MSG_PONG, // server -> client: f64 client clock echoed, f64 server time (ticks)
	MSG_INPUT, // client -> server: u32 newest snapshot seq, u32 ack bits, u8 n,
	//            n x (u32 tick the input is for, f32 move x, f32 move y, f32 yaw, u16 buttons,
	//                 u8 ability slots held, f32 x3 aim offset,
	//                 u32 the tick the client was drawing others at when it chose it: lag compensation)
	MSG_WORLD_REQUEST, // client -> server, world channel: f64 x3 point, u16 n, n bytes
	MSG_WORLD_CHANGE, // server -> client, world channel: u64 id, f64 x3 point, u16 n, n bytes
	MSG_SNAPSHOT, // server -> client: u32 seq, u32 tick, u32 your last applied input tick (0: none),
	//               [if nonzero: f64 x3 your position, f64 x3 velocity, f64 x3 walk reference,
	//                u8 walk mode, u16 button latch, f64 x3 climb normal, u8 walk flags, u8 dash ticks,
	//                ... the rest of the walker's state (write_walk), u8 teleports applied],
	//               u16 n, n x record,
	//               u16 m, m x u16 removed handle
	MSG_TELEPORT, // client -> server, control: f64 x3 point. Put me on the ground there (if allowed).
	MSG_LOOK, // client -> server, control: u64 look. How my player is drawn (EntityState::look).
	MSG_HIT, // server -> client, control: u64 attacker, u64 target, u8 result (HitResult), u8 attack
	//          (WalkerAction), u16 damage, u16 health left, f64 x3 where the target was struck,
	//          u8 the reaction move it caused (0: none -- its poise took it),
	//          u8 the part of its body (a zone's; 0 for a blow or a body without zones)
	MSG_CAST, // server -> client, control: u64 caster, u8 move, f64 x3 where it lands, u32 tick it started,
	//           f64 x3 where it stopped, f32 speed, f32 x3 the way it went from the
	//           muzzle as its shooter saw it (a shot's). An aimed move (SHAPE_AREA) begun, for drawing its area through
	//           the windup (stopped: where it lands; speed 0); or a shot fired (SHAPE_SHOT), the point it was aimed
	//           through and the first surface or body on its path, as the server judged it -- for drawing it, its
	//           shooter's too. With a speed, it has not stopped: it is a bullet in flight from `stopped`, at that
	//           speed, until MSG_SHOT_END.
	MSG_HEALTH, // server -> client, control: u16 health, u16 health max. The player's own, when it changes.
	MSG_COMMAND, // client -> server, control: text (u16 n, n bytes UTF-8, at most MAX_COMMAND). A line typed
	//              at the console, raw: parsing, routing and permissions are the server's scripts'
	//              (PlanetNetServer::command_received; planet-demo net/commands/).
	MSG_MESSAGE, // server -> client, control: u8 channel, text. Something for the player to read -- a
	//              command's reply, chat (PlanetNetClient::message; MessageChannel).
	MSG_TRANSFER, // server -> client, control: text address, u16 port. Your player is moving to that
	//               server: connect there on standby and send your inputs to both (docs/SERVER_MESH.md).
	//               A welcome on the standby connection naming your entity means it is there; switch.
	MSG_DATA, // server -> client, world channel: u8 kind, u32 n, n bytes. Bulk data for the scripts, carried
	//           unread (PlanetNetClient::data_received) -- the AutoDm window a player is in, say.
	MSG_REFRAME, // client -> server, control: u32 tick. After a welcome that carried it into another zone's
	//              frame: its inputs from this tick on are chosen in the new frame; those before, in the old
	//              (the server turns them by the carry, as the client does replaying them).
	MSG_SHOT_END, // server -> client, control: u64 shooter, u32 tick it was fired, f64 x3 where it stopped, u64 what it
	//               struck (0 nothing), u32 the tick it did. A bullet in flight (MSG_CAST with a speed) has landed. To every client.
};

constexpr uint32_t MAX_DATA = 16u << 20; // bytes of one MSG_DATA

// MSG_HELLO's flags.
enum HelloFlags : uint8_t {
	// Connected ahead of a switch: welcome me with no entity, and keep my inputs until my player arrives.
	HELLO_STANDBY = 1,
};

// What a MSG_MESSAGE is: how the client shows it. The scripts' to name; these are the ones so far.
enum MessageChannel : uint8_t {
	MESSAGE_INFO = 0, // a command's output, to its sender
	MESSAGE_ERROR = 1, // a command refused or failed
	MESSAGE_CHAT = 2, // someone's words
	MESSAGE_SYSTEM = 3, // the server's own notices
};

constexpr int MAX_COMMAND = 1024; // bytes of a command line or a message's text

// What a swing did to what it reached (MSG_HIT): HitResult, planet_net_moves.h.

// Ids carry the server that created them in the top 16 bits, so they stay unique across servers.
constexpr int ENTITY_SERVER_SHIFT = 48;

// A delta may only refer to a state this many ticks old; older baselines are resent in full. The
// client keeps at least this much history per entity.
constexpr uint32_t MAX_BASELINE_AGE = 60;

// What one entity looks like to scripts.
struct EntityState {
	uint64_t id = 0;
	uint16_t type = 0;
	// The frame the position, the rotation and the velocity are in, on the wire: 0 the world's, else a vessel's, by its
	// entity (planet-demo docs/SHIPS.md) -- somebody aboard, where they stand on it. A server holds everything in the
	// world's, and a rider's place aboard in its walker (WalkerState::berth).
	uint64_t frame = 0;
	Vector3 position;
	Quaternion rotation;
	Vector3 velocity;
	// What the body is doing, for drawing it (PlanetNet::pose_of: walk mode | move << 4 | crouched << 12 |
	// an NPC's awareness << 13); 0 for
	// anything that is not a player.
	uint16_t pose = 0;
	// How a player is drawn: what it chose (the game packs its body, clothes and colours into it,
	// CharacterAvatar.pack_look); the server keeps it and passes it on without reading it. 0: unset. Of an entity of a
	// bodied type (set_bodied_type) its upper half is its BodyShape.
	uint64_t look = 0;
	// An aim, for drawing its glint (Walker::aim_word): pitch << 8 | how settled; 0 not aiming a gun.
	uint16_t aim = 0;
};

// ---------------------------------------------------------------- regions

// Regions are cells of a coarse cube-sphere grid: `resolution` cells along each face edge. A key is
// face (3 bits) | i (14 bits) | j (14 bits). Everything here goes through PlanetLattice, which is
// bit-identical on every machine, so a key and its centre mean the same thing to server and client.
// The unit of ownership and interest. On a planet's surface, a lattice cell of the cube sphere. In volume
// mode (volume_cell > 0) -- every zone that is not a planet's surface: a system's space, a bridge, an
// interior (planet-demo docs/SYSTEM_WORLD.md, "Everything is a zone") -- a cube of that edge in a 3D grid
// centred on the origin, 1024 cells a side, keyed with the top bit set so no key is ever both.
struct Regions {
	double radius = 150000.0;
	uint32_t resolution = 1;
	double volume_cell = 0.0;

	static constexpr uint32_t MAX_RESOLUTION = (1u << 14) - 1;
	static constexpr int VOLUME_SIDE = 1024;
	static constexpr uint32_t VOLUME_FLAG = 1u << 31;

	bool is_volume() const { return volume_cell > 0.0; }

	void configure(double p_radius, double p_region_size) {
		radius = p_radius;
		const double edge = radius * Math::PI * 0.5;
		const double cells = Math::round(edge / MAX(p_region_size, 1.0));
		resolution = uint32_t(CLAMP(cells, 1.0, double(MAX_RESOLUTION)));
	}

	uint32_t key_of(const Vector3 &p_position) const {
		if (is_volume()) {
			const int half = VOLUME_SIDE / 2;
			const int i = CLAMP(int(Math::floor(p_position.x / volume_cell)) + half, 0, VOLUME_SIDE - 1);
			const int j = CLAMP(int(Math::floor(p_position.y / volume_cell)) + half, 0, VOLUME_SIDE - 1);
			const int k = CLAMP(int(Math::floor(p_position.z / volume_cell)) + half, 0, VOLUME_SIDE - 1);
			return VOLUME_FLAG | (uint32_t(i) << 20) | (uint32_t(j) << 10) | uint32_t(k);
		}
		int face = 0;
		double s = 0.0;
		double t = 0.0;
		PlanetLattice::direction_to_face(p_position.normalized(), face, s, t);
		const int i = CLAMP(int(Math::floor((s + 1.0) * 0.5 * resolution)), 0, int(resolution) - 1);
		const int j = CLAMP(int(Math::floor((t + 1.0) * 0.5 * resolution)), 0, int(resolution) - 1);
		return (uint32_t(face) << 28) | (uint32_t(i) << 14) | uint32_t(j);
	}

	Vector3 centre(uint32_t p_key) const {
		if (p_key & VOLUME_FLAG) {
			const int half = VOLUME_SIDE / 2;
			const int i = int((p_key >> 20) & 1023u) - half;
			const int j = int((p_key >> 10) & 1023u) - half;
			const int k = int(p_key & 1023u) - half;
			return Vector3(double(i) + 0.5, double(j) + 0.5, double(k) + 0.5) * volume_cell;
		}
		const int face = int(p_key >> 28);
		const uint32_t i = (p_key >> 14) & MAX_RESOLUTION;
		const uint32_t j = p_key & MAX_RESOLUTION;
		const double s = PlanetLattice::face_warp((2.0 * (double(i) + 0.5)) / double(resolution) - 1.0);
		const double t = PlanetLattice::face_warp((2.0 * (double(j) + 0.5)) / double(resolution) - 1.0);
		return PlanetLattice::cube_point(face, s, t).normalized() * radius;
	}

	// Approximate edge length of a region in metres, for sizing searches.
	double cell_size() const { return is_volume() ? volume_cell : radius * Math::PI * 0.5 / double(resolution); }
};

// ---------------------------------------------------------------- compact encodings

// Rotation in 32 bits: drop the largest component (recoverable from unit length) and store the other
// three in 10 bits each over [-1/sqrt2, 1/sqrt2]. About 0.1 degrees.
inline uint32_t pack_rotation(Quaternion p_q) {
	p_q.normalize();
	const float c[4] = { float(p_q.x), float(p_q.y), float(p_q.z), float(p_q.w) };
	int largest = 0;
	for (int k = 1; k < 4; ++k) {
		if (Math::abs(c[k]) > Math::abs(c[largest])) {
			largest = k;
		}
	}
	const float sign = c[largest] < 0.f ? -1.f : 1.f;
	uint32_t packed = uint32_t(largest) << 30;
	int shift = 20;
	for (int k = 0; k < 4; ++k) {
		if (k == largest) {
			continue;
		}
		const float v = CLAMP(c[k] * sign * float(Math::SQRT2), -1.f, 1.f);
		packed |= uint32_t(int(Math::round(v * 511.f)) + 511) << shift;
		shift -= 10;
	}
	return packed;
}

inline Quaternion unpack_rotation(uint32_t p_packed) {
	const int largest = int(p_packed >> 30);
	float c[4];
	float sum = 0.f;
	int shift = 20;
	for (int k = 0; k < 4; ++k) {
		if (k == largest) {
			continue;
		}
		const float v = (float(int((p_packed >> shift) & 1023u) - 511) / 511.f) / float(Math::SQRT2);
		c[k] = v;
		sum += v * v;
		shift -= 10;
	}
	c[largest] = Math::sqrt(MAX(0.f, 1.f - sum));
	return Quaternion(c[0], c[1], c[2], c[3]);
}

// An entity as it goes on the wire: position as a region and a float offset from its centre, rotation
// packed, velocity in half floats. The server keeps the last acknowledged Wire per client as the
// baseline for deltas, and the client keeps the same Wire, so both sides compare identical integers.
struct Wire {
	uint16_t type = 0;
	uint64_t frame = 0;
	uint32_t region = 0;
	float offset[3] = { 0.f, 0.f, 0.f };
	uint32_t rotation = 0;
	uint16_t velocity[3] = { 0, 0, 0 };
	uint16_t pose = 0;
	uint64_t look = 0;
	uint16_t aim = 0;

	static Wire encode(const EntityState &p_state, const Regions &p_regions) {
		Wire w;
		w.type = p_state.type;
		w.frame = p_state.frame;
		// In a frame, the position is that frame's already: metres from its origin.
		w.region = w.frame != 0 ? 0 : p_regions.key_of(p_state.position);
		const Vector3 d = w.frame != 0 ? p_state.position : p_state.position - p_regions.centre(w.region);
		w.offset[0] = float(d.x);
		w.offset[1] = float(d.y);
		w.offset[2] = float(d.z);
		w.rotation = pack_rotation(p_state.rotation);
		w.velocity[0] = Math::make_half_float(float(p_state.velocity.x));
		w.velocity[1] = Math::make_half_float(float(p_state.velocity.y));
		w.velocity[2] = Math::make_half_float(float(p_state.velocity.z));
		w.pose = p_state.pose;
		w.look = p_state.look;
		w.aim = p_state.aim;
		return w;
	}

	EntityState decode(uint64_t p_id, const Regions &p_regions) const {
		EntityState s;
		s.id = p_id;
		s.type = type;
		s.frame = frame;
		s.position = Vector3(offset[0], offset[1], offset[2]);
		if (frame == 0) {
			s.position = p_regions.centre(region) + s.position;
		}
		s.rotation = unpack_rotation(rotation);
		s.velocity = Vector3(Math::half_to_float(velocity[0]), Math::half_to_float(velocity[1]), Math::half_to_float(velocity[2]));
		s.pose = pose;
		s.look = look;
		s.aim = aim;
		return s;
	}
};

// Record flags. A record without FULL is a delta against the state `age` ticks earlier.
//
// Records name entities by a per-client u16 handle; a FULL record also carries the 64-bit id, which
// binds the handle on the client. The server frees a handle only once the client has acknowledged the
// entity's removal, so a handle never means two things at once. Saves 6 bytes on every delta.
enum RecordFlags : uint8_t {
	RECORD_FULL = 1 << 0,
	RECORD_KIND = 1 << 1, // type and frame
	RECORD_POSITION = 1 << 2,
	RECORD_ROTATION = 1 << 3,
	RECORD_VELOCITY = 1 << 4,
	RECORD_POSE = 1 << 5,
	RECORD_LOOK = 1 << 6, // only when it changes: a look is chosen once
	RECORD_AIM = 1 << 7, // an aim's pitch and settle (EntityState::aim)
};

// ---------------------------------------------------------------- byte streams

// FNV-1a over a byte range: the checksum that ends every saved world file.
inline uint64_t checksum(const uint8_t *p_bytes, uint32_t p_size) {
	uint64_t h = 1469598103934665603ull;
	for (uint32_t i = 0; i < p_size; ++i) {
		h = (h ^ p_bytes[i]) * 1099511628211ull;
	}
	return h;
}

class Writer {
	LocalVector<uint8_t> bytes;

	template <typename T>
	void put(const T &p_value) {
		const uint32_t at = bytes.size();
		bytes.resize(at + sizeof(T));
		std::memcpy(bytes.ptr() + at, &p_value, sizeof(T));
	}

public:
	void u8(uint8_t p_v) { put(p_v); }
	void u16(uint16_t p_v) { put(p_v); }
	void u32(uint32_t p_v) { put(p_v); }
	void u64(uint64_t p_v) { put(p_v); }
	void f32(float p_v) { put(p_v); }
	void f64(double p_v) { put(p_v); }
	// A string: u16 length, then its UTF-8 bytes, cut to MAX_COMMAND.
	void text(const String &p_text) {
		const CharString utf8 = p_text.utf8();
		const uint16_t n = uint16_t(MIN(utf8.length(), MAX_COMMAND));
		u16(n);
		for (uint16_t i = 0; i < n; ++i) {
			u8(uint8_t(utf8[i]));
		}
	}

	// A snapshot record: the fields of `p_now` that differ from `p_base` (all of them without one).
	// Returns false, writing nothing, when there is a baseline and nothing differs.
	bool record(uint16_t p_handle, uint64_t p_id, const Wire &p_now, const Wire *p_base, uint8_t p_age) {
		uint8_t flags = 0;
		if (p_base == nullptr) {
			flags = RECORD_FULL | RECORD_KIND | RECORD_POSITION | RECORD_ROTATION | RECORD_VELOCITY | RECORD_POSE | RECORD_LOOK | RECORD_AIM;
		} else {
			if (p_now.type != p_base->type || p_now.frame != p_base->frame) {
				flags |= RECORD_KIND;
			}
			if (p_now.region != p_base->region || std::memcmp(p_now.offset, p_base->offset, sizeof(p_now.offset)) != 0) {
				flags |= RECORD_POSITION;
			}
			if (p_now.rotation != p_base->rotation) {
				flags |= RECORD_ROTATION;
			}
			if (std::memcmp(p_now.velocity, p_base->velocity, sizeof(p_now.velocity)) != 0) {
				flags |= RECORD_VELOCITY;
			}
			if (p_now.pose != p_base->pose) {
				flags |= RECORD_POSE;
			}
			if (p_now.look != p_base->look) {
				flags |= RECORD_LOOK;
			}
			if (p_now.aim != p_base->aim) {
				flags |= RECORD_AIM;
			}
			if (flags == 0) {
				return false;
			}
		}
		u16(p_handle);
		u8(flags);
		if (flags & RECORD_FULL) {
			u64(p_id);
		} else {
			u8(p_age);
		}
		if (flags & RECORD_KIND) {
			u16(p_now.type);
			u64(p_now.frame);
		}
		if (flags & RECORD_POSITION) {
			u32(p_now.region);
			f32(p_now.offset[0]);
			f32(p_now.offset[1]);
			f32(p_now.offset[2]);
		}
		if (flags & RECORD_ROTATION) {
			u32(p_now.rotation);
		}
		if (flags & RECORD_VELOCITY) {
			u16(p_now.velocity[0]);
			u16(p_now.velocity[1]);
			u16(p_now.velocity[2]);
		}
		if (flags & RECORD_POSE) {
			u16(p_now.pose);
		}
		if (flags & RECORD_LOOK) {
			u64(p_now.look);
		}
		if (flags & RECORD_AIM) {
			u16(p_now.aim);
		}
		return true;
	}

	void raw(const uint8_t *p_bytes, uint32_t p_n) {
		const uint32_t at = bytes.size();
		bytes.resize(at + p_n);
		if (p_n > 0) {
			std::memcpy(bytes.ptr() + at, p_bytes, p_n);
		}
	}
	const LocalVector<uint8_t> &data() const { return bytes; }
	uint32_t size() const { return bytes.size(); }
	void truncate(uint32_t p_size) { bytes.resize(p_size); }
	void patch_u16(uint32_t p_at, uint16_t p_v) { std::memcpy(bytes.ptr() + p_at, &p_v, sizeof(p_v)); }
	void clear() { bytes.clear(); }
};

// Reads until something runs past the end, after which every read returns zero and ok() is false.
// Callers check ok() once at the end rather than after every field.
class Reader {
	const uint8_t *bytes = nullptr;
	uint32_t size = 0;
	uint32_t at = 0;
	bool good = true;

	template <typename T>
	T get() {
		T v{};
		if (!good || at + sizeof(T) > size) {
			good = false;
			return v;
		}
		std::memcpy(&v, bytes + at, sizeof(T));
		at += sizeof(T);
		return v;
	}

public:
	Reader(const uint8_t *p_bytes, uint32_t p_size) :
			bytes(p_bytes), size(p_size) {}

	uint8_t u8() { return get<uint8_t>(); }
	uint16_t u16() { return get<uint16_t>(); }
	uint32_t u32() { return get<uint32_t>(); }
	uint64_t u64() { return get<uint64_t>(); }
	// n raw bytes, or empty (and not ok) if they run past the end.
	PackedByteArray raw(uint32_t p_n) {
		PackedByteArray out;
		if (!good || p_n > size - at) {
			good = false;
			return out;
		}
		out.resize(p_n);
		std::memcpy(out.ptrw(), bytes + at, p_n);
		at += p_n;
		return out;
	}
	float f32() { return get<float>(); }
	double f64() { return get<double>(); }
	String text() {
		const uint16_t n = u16();
		if (!good || n > MAX_COMMAND || at + n > size) {
			good = false;
			return String();
		}
		String s = String::utf8(reinterpret_cast<const char *>(bytes + at), n);
		at += n;
		return s;
	}

	// The fields a record carries, applied over `r_wire` (which holds the baseline, or anything for a
	// FULL record). Separate statements throughout: argument evaluation order is unspecified.
	void record_fields(uint8_t p_flags, Wire &r_wire) {
		if (p_flags & RECORD_KIND) {
			r_wire.type = u16();
			r_wire.frame = u64();
		}
		if (p_flags & RECORD_POSITION) {
			r_wire.region = u32();
			r_wire.offset[0] = f32();
			r_wire.offset[1] = f32();
			r_wire.offset[2] = f32();
		}
		if (p_flags & RECORD_ROTATION) {
			r_wire.rotation = u32();
		}
		if (p_flags & RECORD_VELOCITY) {
			r_wire.velocity[0] = u16();
			r_wire.velocity[1] = u16();
			r_wire.velocity[2] = u16();
		}
		if (p_flags & RECORD_POSE) {
			r_wire.pose = u16();
		}
		if (p_flags & RECORD_LOOK) {
			r_wire.look = u64();
		}
		if (p_flags & RECORD_AIM) {
			r_wire.aim = u16();
		}
	}

	bool ok() const { return good; }
};

} // namespace PlanetNet
