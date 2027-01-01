/**************************************************************************/
/*  planet_zones.cpp                                                      */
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

#include "planet_zones.h"

#include "core/math/convex_hull.h"
#include "core/math/geometry_3d.h"
#include "core/object/class_db.h"
#include "modules/jolt_physics/jolt_physics_server_3d.h"
#include "modules/jolt_physics/misc/jolt_type_conversions.h"
#include "modules/jolt_physics/shapes/jolt_shape_3d.h"

#include <Jolt/Geometry/GJKClosestPoint.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>

namespace PlanetNet {

bool Zones::take(const Array &p_zones) {
	zones.clear();
	if (p_zones.is_empty()) {
		return true;
	}
	JoltPhysicsServer3D *server = JoltPhysicsServer3D::get_singleton();
	ERR_FAIL_NULL_V_MSG(server, false, "A body's zones are Jolt's to judge: physics/3d/physics_engine must be Jolt Physics.");
	zones.reserve(p_zones.size());
	for (const Variant &v : p_zones) {
		const Array one = v;
		ERR_FAIL_COND_V_MSG(one.size() != 3, false, "A zone is [Shape3D, Transform3D, part].");
		const Ref<Shape3D> shape = one[0];
		ERR_FAIL_COND_V(shape.is_null(), false);
		JoltShape3D *its = server->get_shape(shape->get_rid());
		ERR_FAIL_NULL_V(its, false);
		const JPH::ShapeRefC built = its->try_build();
		ERR_FAIL_COND_V_MSG(built == nullptr || built->GetType() != JPH::EShapeType::Convex, false, "A zone's shape must be a convex one.");
		const Transform3D at = one[1];
		const JPH::Vec3 scale = built->MakeScaleValid(to_jolt(at.basis.get_scale()));
		Zone z;
		z.shape.mShape = built;
		z.shape.SetWorldTransform(to_jolt_r(at.origin), to_jolt(at.basis.get_rotation_quaternion()), scale);
		z.middle = to_godot(z.shape.mShapePositionCOM);
		const JPH::AABox box = built->GetLocalBounds();
		z.reach = double((JPH::Vec3::sMax(box.mMax.Abs(), box.mMin.Abs()) * scale.Abs()).Length()) + 0.01;
		z.part = CLAMP(int(one[2]), 0, PART_COUNT - 1);
		zones.push_back(z);
	}
	return true;
}

// Where the line from `p_a` the way `p_way` (one long) goes into a shape and out of it, metres from `p_a`. Only the piece of it round
// the shape is Jolt's ray: its numbers are single precision, and one that begins a hundred metres off gives a zone as thick as a thumb
// an edge a centimetre out. That piece begins and ends outside the shape, so that there are always both its ends.
static bool _span(const JPH::TransformedShape &p_shape, const Vector3 &p_middle, double p_reach, const Vector3 &p_a, const Vector3 &p_way, double &r_in, double &r_out) {
	const double by = (p_middle - p_a).dot(p_way);
	if ((p_a + p_way * by).distance_squared_to(p_middle) > p_reach * p_reach) {
		return false;
	}
	const double from = by - p_reach;
	const JPH::RRayCast ray(to_jolt_r(p_a + p_way * from), to_jolt(p_way * (p_reach * 2.0)));
	JPH::RayCastSettings settings;
	settings.SetBackFaceMode(JPH::EBackFaceMode::CollideWithBackFaces);
	JPH::AllHitCollisionCollector<JPH::CastRayCollector> hits;
	p_shape.CastRay(ray, settings, hits);
	if (hits.mHits.size() < 2) {
		return false;
	}
	hits.Sort();
	r_in = from + double(hits.mHits.front().mFraction) * p_reach * 2.0;
	r_out = from + double(hits.mHits.back().mFraction) * p_reach * 2.0;
	return r_out > r_in;
}

bool Zones::span(uint32_t p_zone, const Vector3 &p_a, const Vector3 &p_b, double &r_in, double &r_out) const {
	const Zone &z = zones[p_zone];
	return _span(z.shape, z.middle, z.reach, p_a, (p_b - p_a).normalized(), r_in, r_out);
}

void Zones::through(const Vector3 &p_a, const Vector3 &p_b, double p_along, bool p_on, LocalVector<ShotSection> &r_sections) const {
	const double length = p_a.distance_to(p_b);
	if (length < 1e-9) {
		return;
	}
	for (uint32_t i = 0; i < zones.size(); ++i) {
		double in = 0.0;
		double out = 0.0;
		if (!span(i, p_a, p_b, in, out)) {
			continue;
		}
		in = MAX(in, 0.0);
		out = p_on ? out : MIN(out, length);
		if (out <= in) {
			continue;
		}
		ShotSection s;
		s.zone = int(i);
		s.part = zones[i].part;
		s.from = p_along + in;
		s.to = p_along + out;
		bool known = false;
		for (ShotSection &had : r_sections) {
			if (had.zone == s.zone) {
				had.from = MIN(had.from, s.from);
				had.to = MAX(had.to, s.to);
				known = true;
			}
		}
		if (!known) {
			r_sections.push_back(s);
		}
	}
}

double Zones::nearest(uint32_t p_zone, const Vector3 &p_a, const Vector3 &p_b, Vector3 &r_on_line, Vector3 &r_on_zone) const {
	struct Line {
		JPH::Vec3 a;
		JPH::Vec3 b;
		JPH::Vec3 GetSupport(JPH::Vec3Arg p_way) const { return p_way.Dot(a) > p_way.Dot(b) ? a : b; }
	};
	const Zone &z = zones[p_zone];
	// In the shape's own frame, and only the piece of the line that can be nearest: single precision, as above.
	const Vector3 near = Geometry3D::get_closest_point_to_segment(z.middle, p_a, p_b);
	const double round = near.distance_to(z.middle) + z.reach * 2.0;
	const Vector3 way = (p_b - p_a).normalized();
	const Vector3 a = near - way * MIN(round, near.distance_to(p_a));
	const Vector3 b = near + way * MIN(round, near.distance_to(p_b));
	const JPH::RMat44 into = z.shape.GetInverseCenterOfMassTransform();
	const Line line = { JPH::Vec3(into * to_jolt_r(a)), JPH::Vec3(into * to_jolt_r(b)) };
	JPH::ConvexShape::SupportBuffer buffer;
	const JPH::ConvexShape::Support *support = static_cast<const JPH::ConvexShape *>(z.shape.mShape.GetPtr())->GetSupportFunction(JPH::ConvexShape::ESupportMode::Default, buffer, z.shape.GetShapeScale());
	JPH::GJKClosestPoint gjk;
	JPH::Vec3 apart = line.a;
	if (apart.IsNearZero()) {
		apart = JPH::Vec3::sAxisX();
	}
	JPH::Vec3 on_line;
	JPH::Vec3 on_zone;
	const double off = Math::sqrt(double(gjk.GetClosestPoints(line, *support, JPH::cDefaultCollisionTolerance, FLT_MAX, apart, on_line, on_zone))) - double(support->GetConvexRadius());
	if (off <= JPH::cDefaultCollisionTolerance) {
		r_on_line = near;
		r_on_zone = near;
		return 0.0;
	}
	on_zone += (on_line - on_zone).Normalized() * support->GetConvexRadius();
	const JPH::RMat44 back = z.shape.GetCenterOfMassTransform();
	r_on_line = to_godot(back * on_line);
	r_on_zone = to_godot(back * on_zone);
	return off;
}

// A shape only for this cast, its middle at `p_middle`: the fraction along `p_a`-`p_b` where that goes into it.
static double _first_hit(JPH::ConvexShape &p_shape, const Vector3 &p_middle, const Quaternion &p_turned, double p_reach, const Vector3 &p_a, const Vector3 &p_b) {
	p_shape.SetEmbedded();
	const double length = p_a.distance_to(p_b);
	double in = 0.0;
	double out = 0.0;
	if (length < 1e-9 || !_span(JPH::TransformedShape(to_jolt_r(p_middle), to_jolt(p_turned), &p_shape, JPH::BodyID()), p_middle, p_reach, p_a, (p_b - p_a) / length, in, out)) {
		return -1.0;
	}
	return out < 0.0 || in > length ? -1.0 : MAX(in, 0.0) / length;
}

double Zones::ball_hit(const Vector3 &p_a, const Vector3 &p_b, const Vector3 &p_centre, double p_radius) {
	JPH::SphereShape ball{ float(p_radius) };
	return _first_hit(ball, p_centre, Quaternion(), p_radius + 0.01, p_a, p_b);
}

double Zones::capsule_hit(const Vector3 &p_a, const Vector3 &p_b, const Vector3 &p_lo, const Vector3 &p_hi, double p_radius) {
	const double half = p_lo.distance_to(p_hi) * 0.5;
	if (half < 1e-4) {
		return ball_hit(p_a, p_b, p_lo, p_radius);
	}
	JPH::CapsuleShape capsule{ float(half), float(p_radius) };
	return _first_hit(capsule, (p_lo + p_hi) * 0.5, Quaternion(Vector3(0, 1, 0), (p_hi - p_lo).normalized()), half + p_radius + 0.01, p_a, p_b);
}

} // namespace PlanetNet

Array PlanetZones::cast(const Array &p_zones, const Vector3 &p_from, const Vector3 &p_to) {
	PlanetNet::Zones zones;
	LocalVector<PlanetNet::ShotSection> sections;
	if (zones.take(p_zones)) {
		zones.through(p_from, p_to, 0.0, false, sections);
	}
	struct Sooner {
		bool operator()(const PlanetNet::ShotSection &p_l, const PlanetNet::ShotSection &p_r) const { return p_l.from != p_r.from ? p_l.from < p_r.from : p_l.zone < p_r.zone; }
	};
	sections.sort_custom<Sooner>();
	Array out;
	for (const PlanetNet::ShotSection &s : sections) {
		Dictionary d;
		d["zone"] = s.zone;
		d["part"] = s.part;
		d["from"] = s.from;
		d["to"] = s.to;
		out.push_back(d);
	}
	return out;
}

PackedVector3Array PlanetZones::nearest(const Ref<Shape3D> &p_shape, const Transform3D &p_at, const Vector3 &p_from, const Vector3 &p_to) {
	Array one;
	one.push_back(p_shape);
	one.push_back(p_at);
	one.push_back(0);
	Array all;
	all.push_back(one);
	PackedVector3Array out;
	PlanetNet::Zones zones;
	if (zones.take(all)) {
		Vector3 on_line;
		Vector3 on_zone;
		zones.nearest(0, p_from, p_to, on_line, on_zone);
		out.push_back(on_line);
		out.push_back(on_zone);
	}
	return out;
}

Ref<ConvexPolygonShape3D> PlanetZones::convex(const PackedVector3Array &p_points) {
	Geometry3D::MeshData hull;
	ERR_FAIL_COND_V(p_points.size() < 4 || ConvexHullComputer::convex_hull(p_points, hull) != OK, Ref<ConvexPolygonShape3D>());
	Ref<ConvexPolygonShape3D> shape;
	shape.instantiate();
	shape->set_points(Vector<Vector3>(hull.vertices));
	JoltPhysicsServer3D *server = JoltPhysicsServer3D::get_singleton();
	JoltShape3D *its = server != nullptr ? server->get_shape(shape->get_rid()) : nullptr;
	if (its != nullptr) {
		its->try_build();
	}
	return shape;
}

void PlanetZones::_bind_methods() {
	ClassDB::bind_static_method("PlanetZones", D_METHOD("cast", "zones", "from", "to"), &PlanetZones::cast);
	ClassDB::bind_static_method("PlanetZones", D_METHOD("nearest", "shape", "at", "from", "to"), &PlanetZones::nearest);
	ClassDB::bind_static_method("PlanetZones", D_METHOD("convex", "points"), &PlanetZones::convex);
}
