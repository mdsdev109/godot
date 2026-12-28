/**************************************************************************/
/*  jolt_planet_shape_3d.h                                                */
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

#include "jolt_shape_3d.h"

#include "core/math/planet_dig.h"
#include "core/math/planet_field.h"
#include "core/math/planet_lattice.h"

class JoltPlanetShape3D final : public JoltShape3D {
	PlanetFieldData field;
	LocalVector<PlanetFootprint> exclusions;
	// The height edits' stamp over this patch (PlanetShape3D packs it): the shape rebuilds when it changes.
	int64_t edits_stamp = 0;
	uint64_t cliff_stamp = 0; // PlanetCliff::stamp as this was made: the cliffs' numbers are no field's own.
	PlanetLattice lattice;

	// Which patch of the planet this shape covers. The owning body must sit at the matching patch
	// origin, which PlanetShape3D::get_patch_origin() reports.
	int face = 0;
	uint32_t patch_i = 0;
	uint32_t patch_j = 0;
	uint32_t patches_per_axis = 1;

	virtual JPH::ShapeRefC _build() const override;

public:
	virtual ShapeType get_type() const override { return ShapeType::SHAPE_PLANET; }
	// Star-shaped, not convex. See the design doc section 2.1: any crater or gap between two peaks
	// breaks convexity, and the amplitude ceiling for a convex r = f(dir) is far below anything a
	// player could see.
	virtual bool is_convex() const override { return false; }

	virtual Variant get_data() const override;
	virtual void set_data(const Variant &p_data) override;

	virtual float get_margin() const override { return 0.0f; }
	virtual void set_margin(float p_margin) override {}

	virtual AABB get_aabb() const override;

	String to_string() const;
};
