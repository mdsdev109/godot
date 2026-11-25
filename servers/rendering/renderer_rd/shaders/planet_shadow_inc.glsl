// Planet terrain shadow: how much of a directional light a point sees past a planet's ground, read from a texture the
// game makes by marching toward the light over the ground's heights (planet-demo's terrain_shadows.gd and
// docs/LIGHTING.md, "Shadows"). Multiplied into that light's shadow for every material, so the ground's shadows reach
// whatever stands on it with nothing in the material; the shadow map then need hold only those things.
//
// The texture: two cascades side by side, near on the left, each a square of the ground round an anchor laid out by
// distance round the planet and bearing from it (an azimuthal equidistant map), `extent` across. Per texel:
//   r  how much of the light the ground there sees;
//   g  how far over the ground a point must be raised to see half of it (negative: by how much it is clear);
//   b  how far more, past that, to see all of it -- the penumbra's half width there;
//   a  the ground's height over the anchor's sphere.
// Heights in the texture's metres; `height_scale` takes them to the scene's units.
//
// Kept apart from the scene shader so it reads alone; works in any frame given the anchor's in it -- view space
// there, so nothing planet-sized forms.

// Where a point is in the cascades: its distance round the sphere from the anchor along east and north, from the angle
// at the centre (no planet-sized number formed), and its height over the sphere. p and the anchor's point (xyz; w the
// sphere's radius) in one frame; east, north, up the anchor's.
vec2 planet_shadow_arc(vec3 p, vec4 anchor, vec3 east, vec3 north, vec3 up, out float r_height) {
	vec3 r = p - anchor.xyz;
	vec2 flat_m = vec2(dot(r, east), dot(r, north));
	float across = length(flat_m);
	float along_up = anchor.w + dot(r, up);
	float ang = atan(across, along_up);
	r_height = length(vec2(across, along_up)) - anchor.w;
	return across > 0.0 ? flat_m * (anchor.w * ang / across) : vec2(0.0);
}

// A cascade's coordinates in the texture: `half_index` 0 the near, 1 the far, kept a texel inside its half so
// filtering never reads the other; `texel` one texel of a half, in its own coordinates.
vec2 planet_shadow_uv(vec2 arc, float extent, float half_index, vec2 texel) {
	vec2 uv = clamp(vec2(0.5 + arc.x / extent, 0.5 - arc.y / extent), texel * 0.5, 1.0 - texel * 0.5);
	return vec2((uv.x + half_index) * 0.5, uv.y);
}

// How much of the light a point `height` over the sphere sees, from its texel `t` (heights in the texture's metres).
// A point at the ground sees what the ground does; raised over it, more, as the march's ray clears what is in the way.
// `margin` is how far over the ground a point must be before that counts, past the texels' error in the ground's
// height -- so the ground itself reads only `r`.
float planet_shadow_seen(vec4 t, float height, float margin) {
	float over = height - t.a - margin;
	float raised = clamp(0.5 + 0.5 * (over - t.g) / max(t.b, 0.01), 0.0, 1.0);
	return over > 0.0 ? max(t.r, raised) : t.r;
}
