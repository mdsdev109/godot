/**************************************************************************/
/*  planet_net_body.h                                                     */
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

#include "core/math/quaternion.h"
#include "core/math/vector3.h"

namespace PlanetNet {

// The body of what is no person: an animal, longer than it is wide, of any size. In its own frame, on its feet at the
// origin and facing -Z: a trunk lying `half` either way along it, `radius` thick, its back at `height`, on two pairs of
// legs; and a head, a ball `head_ahead` before its middle and `head_up`. What walkers cannot pass, what a shot meets and a
// blow reaches. It is said in the upper half of the entity's look, so that whoever has the entity -- a client, a server
// it is only shown on, one it is handed to -- has its body, the same to the bit. None there (0): no body, as of one dead.
struct BodyShape {
	static constexpr double HALF_STEP = 0.05;
	static constexpr double RADIUS_STEP = 0.04;
	static constexpr double HEIGHT_STEP = 0.05;
	static constexpr double HEAD_UP_STEP = 0.0625;
	static constexpr double HEAD_AHEAD_STEP = 0.1;
	static constexpr double HEAD_RADIUS_STEP = 0.03;

	double half = 0.0;
	double radius = 0.0;
	double height = 0.0;
	double head_up = 0.0;
	double head_ahead = 0.0;
	double head_radius = 0.0;

	bool is_there() const { return radius > 0.0; }
	// How far from its middle any of it is.
	double reach() const { return MAX(half + radius, head_ahead + head_radius) + MAX(height, head_up + head_radius); }

	static uint64_t _part(double p_v, double p_step, int p_bits, int p_at) {
		return uint64_t(CLAMP(int(Math::round(p_v / p_step)), 0, (1 << p_bits) - 1)) << p_at;
	}
	static double _part_of(uint64_t p_look, double p_step, int p_bits, int p_at) {
		return double((p_look >> p_at) & ((uint64_t(1) << p_bits) - 1)) * p_step;
	}
	uint64_t packed() const {
		return _part(half, HALF_STEP, 6, 32) | _part(radius, RADIUS_STEP, 5, 38) | _part(height, HEIGHT_STEP, 6, 43) |
				_part(head_up, HEAD_UP_STEP, 6, 49) | _part(head_ahead, HEAD_AHEAD_STEP, 5, 55) | _part(head_radius, HEAD_RADIUS_STEP, 4, 60);
	}
	static BodyShape of(uint64_t p_look) {
		BodyShape b;
		b.half = _part_of(p_look, HALF_STEP, 6, 32);
		b.radius = _part_of(p_look, RADIUS_STEP, 5, 38);
		b.height = _part_of(p_look, HEIGHT_STEP, 6, 43);
		b.head_up = _part_of(p_look, HEAD_UP_STEP, 6, 49);
		b.head_ahead = _part_of(p_look, HEAD_AHEAD_STEP, 5, 55);
		b.head_radius = _part_of(p_look, HEAD_RADIUS_STEP, 4, 60);
		return b;
	}
	// The way it faces, along the ground.
	static Vector3 facing(const Quaternion &p_rotation, const Vector3 &p_up) {
		const Vector3 f = p_rotation.xform(Vector3(0, 0, -1));
		return (f - p_up * f.dot(p_up)).normalized();
	}
};

} // namespace PlanetNet
