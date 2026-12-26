/**************************************************************************/
/*  planet_bend.h                                                         */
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

// A straight line as a small planet is drawn flattened round an eye (planet-demo docs/FLATTENED_GROUND.md,
// docs/SHOOTER.md "The bend"), and where it truly runs. The renderer draws every point at its bearing from the
// eye's foot, its distance round the surface and its height, on a sphere of `drawn` radius touching the planet
// under the eye; a shot that looks straight on screen is straight in that picture, so where it truly runs bends
// down with the planet. The picture is the renderer's at its whole amount without the clamp (planet_flatten_inc
// .glsl), and part way through its fade a sphere of the curvature between (drawn_for): an approximation where the
// renderer turns points about the eye, exact on the ground, where every shot fired standing is taken.
//
// Pure functions of doubles in one frame, the planet centred at `centre`; the server judges by them and every
// client draws by them.

#include "core/math/planet_det_math.h"
#include "core/math/vector3.h"
#include "core/templates/local_vector.h"

namespace PlanetNet {

struct Bend {
	Vector3 centre;
	double radius = 0.0; // the planet's, the flattening's: the true sphere
	double drawn = 0.0; // the sphere it is drawn on round the eye; radius (or 0): not bent
	double relief = 1.0; // heights over the radius are drawn this much of themselves (planet_flatten.gd relief_at)

	bool flattened() const { return radius > 0.0 && drawn > radius * (1.0 + 1e-9); }
	bool bent() const { return flattened() || (radius > 0.0 && relief < 1.0); }

	// How high heights are drawn, against how high they are, for an eye `p_height` over the sea: as they are below the
	// start, pressed down from there to nothing at the end (planet_flatten.gd relief_at with its low at 0, the ground's
	// own: gpu_world terrain_relief). An end not past the start: always as they are.
	static double relief_at(double p_height, double p_start, double p_end) {
		if (p_end <= p_start) {
			return 1.0;
		}
		const double rest = 1.0 - CLAMP((p_height - p_start) / (p_end - p_start), 0.0, 1.0);
		return MAX(rest * rest, 0.01);
	}

	// The sphere drawn round an eye where the flattening, onto `p_ground_radius`, is at `p_amount`: curvature
	// between the true sphere's and the ground picture's.
	static double drawn_for(double p_radius, double p_ground_radius, double p_amount) {
		if (p_ground_radius <= p_radius || p_amount <= 0.0) {
			return p_radius;
		}
		const double a = MIN(p_amount, 1.0);
		return 1.0 / (a / p_ground_radius + (1.0 - a) / p_radius);
	}

	// How flattened the planet is drawn for an eye `p_height` over the sea: wholly below the fade's start, not
	// at all above its end (planet-demo system/planet_flatten.gd amount_at, gpu_world._drive_flatten).
	static double amount_at(double p_height, double p_fade_start, double p_fade_end) {
		if (p_fade_end <= p_fade_start) {
			return p_height < p_fade_start ? 1.0 : 0.0;
		}
		const double x = CLAMP((p_height - p_fade_start) / (p_fade_end - p_fade_start), 0.0, 1.0);
		return 1.0 - x * x * (3.0 - 2.0 * x);
	}

	// The eye's up, and the bearing of `p_point` from the eye's foot with the angle round to it; false where the
	// point is straight over or under the eye (no bearing: a straight line there is straight anyway).
	bool _frame(const Vector3 &p_eye, const Vector3 &p_point, const Vector3 &p_about, Vector3 &r_up, Vector3 &r_bearing, double &r_angle, double &r_far) const {
		r_up = (p_eye - centre).normalized();
		const Vector3 q = p_point - p_about;
		r_far = q.length();
		if (r_far < 1e-9) {
			return false;
		}
		const Vector3 u = q / r_far;
		Vector3 t = u - r_up * u.dot(r_up);
		const double side = t.length();
		if (side < 1e-12) {
			return false;
		}
		r_bearing = t / side;
		r_angle = PlanetDetMath::atan2(side, u.dot(r_up));
		return true;
	}

	// Where a true point is drawn for an eye at `p_eye`.
	Vector3 to_drawn(const Vector3 &p_eye, const Vector3 &p_true) const {
		if (!bent()) {
			return p_true;
		}
		Vector3 up;
		Vector3 t;
		double ang;
		double r;
		if (!_frame(p_eye, p_true, centre, up, t, ang, r)) {
			return p_true;
		}
		const double h = (r - radius) * relief;
		const double th = ang * radius / drawn;
		const Vector3 drawn_centre = centre + up * (radius - drawn);
		return drawn_centre + (t * PlanetDetMath::sin(th) + up * PlanetDetMath::cos(th)) * (drawn + h);
	}

	// Where a drawn point truly is, for an eye at `p_eye`: to_drawn's inverse.
	Vector3 to_true(const Vector3 &p_eye, const Vector3 &p_drawn) const {
		if (!bent()) {
			return p_drawn;
		}
		const Vector3 up0 = (p_eye - centre).normalized();
		const Vector3 drawn_centre = centre + up0 * (radius - drawn);
		Vector3 up;
		Vector3 t;
		double th;
		double r;
		if (!_frame(p_eye, p_drawn, drawn_centre, up, t, th, r)) {
			return p_drawn;
		}
		const double h = (r - drawn) / relief;
		const double ang = MIN(th * drawn / radius, Math::PI);
		return centre + (t * PlanetDetMath::sin(ang) + up * PlanetDetMath::cos(ang)) * (radius + h);
	}

	// The true points of the line drawn straight from `p_eye` along `p_dir` (as the eye sees it), every
	// `p_step` m of it out to `p_range`: chords of the bent path, which sag from it by step^2 / 8 times the
	// difference in curvature -- 2.5 mm at 10 m on a 5 km planet.
	void path_along(const Vector3 &p_eye, const Vector3 &p_dir, double p_range, double p_step, LocalVector<Vector3> &r_points) const {
		r_points.clear();
		const Vector3 d = p_dir.normalized();
		const int n = MAX(1, int(Math::ceil(p_range / MAX(p_step, 0.01))));
		for (int k = 0; k <= n; ++k) {
			const double along = p_range * double(k) / double(n);
			r_points.push_back(to_true(p_eye, p_eye + d * along));
		}
	}

	// The way to draw a line straight from `p_eye` so that it truly passes through `p_through`.
	Vector3 drawn_way(const Vector3 &p_eye, const Vector3 &p_through) const {
		const Vector3 d = to_drawn(p_eye, p_through) - p_eye;
		return d.length_squared() > 1e-18 ? d.normalized() : Vector3();
	}
};

} // namespace PlanetNet
