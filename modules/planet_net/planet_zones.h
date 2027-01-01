/**************************************************************************/
/*  planet_zones.h                                                        */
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

// What a shot meets and a blow reaches of a body: its zones, each one of Godot's own convex shapes (CapsuleShape3D, BoxShape3D,
// SphereShape3D, ConvexPolygonShape3D ...) where it is in the body's frame, and the part of the body it is of. They are in no physics
// space: what judges has the body as its shooter saw it, some ticks ago, and asks Jolt about those shapes there (JPH::TransformedShape)
// -- the same shapes, built the same way, as the physics server collides with. Ours are only which zones there are, and when.
// See planet-demo docs/ARCHITECTURE.md, "What is Jolt's and what is ours".

#include "planet_net_body.h"

#include "core/object/object.h"
#include "core/templates/local_vector.h"
#include "core/variant/array.h"
#include "scene/resources/3d/convex_polygon_shape_3d.h"
#include "scene/resources/3d/shape_3d.h"

#include <Jolt/Jolt.h>

#include <Jolt/Physics/Collision/TransformedShape.h>

namespace PlanetNet {

class Zones {
	struct Zone {
		JPH::TransformedShape shape; // from the body's feet, in its frame
		Vector3 middle;
		double reach = 0.0; // how far from that any of it is
		int part = PART_TRUNK;
	};
	LocalVector<Zone> zones;

public:
	// As the game gives them: [Shape3D, Transform3D, part] each. Shapes Jolt has no ray's way through (a mesh) are refused.
	bool take(const Array &p_zones);
	bool is_empty() const { return zones.is_empty(); }
	uint32_t size() const { return zones.size(); }
	int part(uint32_t p_zone) const { return zones[p_zone].part; }

	// Where the line on through `p_a` and `p_b` goes into a zone and out of it, metres from `p_a`. False if it goes by.
	bool span(uint32_t p_zone, const Vector3 &p_a, const Vector3 &p_b, double &r_in, double &r_out) const;
	// Those the line `p_a`-`p_b` goes through, added to `r_sections` in metres along the shot, `p_along` of them behind `p_a`. A
	// zone already there from the piece of the path before goes on. `p_on`: the path ends in `p_b`, but not the shot.
	void through(const Vector3 &p_a, const Vector3 &p_b, double p_along, bool p_on, LocalVector<ShotSection> &r_sections) const;
	// How far a zone is from the line `p_a`-`p_b`, and where on both they are nearest; 0 where they meet.
	double nearest(uint32_t p_zone, const Vector3 &p_a, const Vector3 &p_b, Vector3 &r_on_line, Vector3 &r_on_zone) const;

	// Where the line `p_a`-`p_b` first meets a ball, or a capsule round `p_lo`-`p_hi`: the fraction along it, 0 from within it, -1
	// for not at all. For bodies that are always the same few shapes (Walker::shot_body).
	static double ball_hit(const Vector3 &p_a, const Vector3 &p_b, const Vector3 &p_centre, double p_radius);
	static double capsule_hit(const Vector3 &p_a, const Vector3 &p_b, const Vector3 &p_lo, const Vector3 &p_hi, double p_radius);
};

} // namespace PlanetNet

// The same for scripts: what a client's crosshair is on, and how near it goes by. `zones`: [Shape3D, Transform3D, part] each.
class PlanetZones : public Object {
	GDCLASS(PlanetZones, Object);

protected:
	static void _bind_methods();

public:
	// Those the line goes through between its ends: {zone, part, from, to} each, metres from `p_from`, as it comes to them.
	static Array cast(const Array &p_zones, const Vector3 &p_from, const Vector3 &p_to);
	// The point of the line `p_from`-`p_to` and the point of the shape at `p_at` that are nearest each other; one point twice where
	// they meet.
	static PackedVector3Array nearest(const Ref<Shape3D> &p_shape, const Transform3D &p_at, const Vector3 &p_from, const Vector3 &p_to);
	// The convex shape round points, however many, with only its corners in it and already Jolt's: otherwise Jolt goes through all of them
	// as the first shot meets it, some milliseconds on the server. For the worker that makes the body. (Mesh.create_convex_shape finds the
	// same corners, but only of a mesh, which it reads back from the graphics card.)
	static Ref<ConvexPolygonShape3D> convex(const PackedVector3Array &p_points);
};
