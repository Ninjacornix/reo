// Presentation warp (runtime/gs/performance.h, namespace warp). Include after the
// push constants (warp0..2, warpParams, warpInfo) and a `depthValues` storage buffer
// holding the shown frame's GS Z buffer (one uint per pixel, warpInfo.yz = size).
// Picture coordinates are 0..1 with y down; NDC has y up.
//   warpInfo.x == 1: rotation; rows map shown NDC (nx, ny, 1) to the rendered frame.
//   warpInfo.x == 2: depth; rows = rendered->shown camera rotation, .w = translation,
//                    warpParams = (tan x, tan y, a, b) with Z = a + b / distance.
vec2 warpRotation(vec2 picture, vec4 r0, vec4 r1, vec4 r2) {
    vec3 q = vec3(picture.x * 2.0 - 1.0, 1.0 - picture.y * 2.0, 1.0);
    vec3 v = vec3(dot(r0.xyz, q), dot(r1.xyz, q), dot(r2.xyz, q));
    if (v.z <= 1e-4) return picture;
    vec2 ndc = v.xy / v.z;
    return clamp(vec2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5), vec2(0.0), vec2(1.0));
}
// Marked by linux/overlay_mask.comp: a flat drawing such as a subtitle, not the scene.
bool warpFixed(vec2 picture, uvec2 size) {
    uvec2 at = uvec2(clamp(picture, vec2(0.0), vec2(0.99999)) * vec2(size));
    return depthValues.values[at.y * size.x + at.x] == 0xffffffffu;
}
float warpDistance(vec2 ndc, uvec2 size, vec4 params) {
    vec2 picture = clamp(vec2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5), vec2(0.0), vec2(0.99999));
    uvec2 at = uvec2(picture * vec2(size));
    float z = float(depthValues.values[at.y * size.x + at.x]);
    float d = params.w / (z - params.z);
    return (d > 1.0 && d < 1.0e6) ? d : 1.0e6;  // cleared / out of range: far away
}
// Source position of the shown ray at 1/distance `w`; `depth` is its rendered distance.
vec2 warpAt(vec3 far, vec3 near, float w, vec2 tan2, out float depth) {
    vec3 v = far + near * w;  // rendered point * w, finite at w = 0
    float z = max(v.z, 1e-4);
    depth = z / max(w, 1e-6);
    return vec2(-v.x / z / tan2.x, v.y / z / tan2.y);
}
vec2 warpDepth(vec2 picture, vec4 r0, vec4 r1, vec4 r2, vec4 params, uvec2 size) {
    mat3 m = mat3(vec3(r0.x, r1.x, r2.x), vec3(r0.y, r1.y, r2.y), vec3(r0.z, r1.z, r2.z));  // rows r0..r2
    if (warpFixed(picture, size)) return picture;
    vec2 tan2 = params.xy;
    vec2 q = vec2(picture.x * 2.0 - 1.0, 1.0 - picture.y * 2.0);
    // Walk the shown ray from near to far through the rendered depth. The first surface it
    // meets is visible. A ray that passes behind an edge without meeting one shows what that
    // edge hid in the rendered frame: use the background beside the edge, never the edge
    // itself, which would draw a second outline of the player.
    vec3 far = transpose(m) * vec3(-q.x * tan2.x, q.y * tan2.y, 1.0);
    vec3 near = -(transpose(m) * vec3(r0.w, r1.w, r2.w));
    const float nearest = 1.0 / 40.0;
    const int steps = 32;
    float depth;
    vec2 s = warpAt(far, near, 0.0, tan2, depth);
    vec2 open = s;
    bool wasOpen = true;
    for (int i = 0; i <= steps; ++i) {
        float w = nearest * float(steps - i) / float(steps);
        vec2 at = warpAt(far, near, w, tan2, depth);
        bool isOpen = depth < warpDistance(at, size, params);
        if (wasOpen && !isOpen) {
            // Refine the crossing; it is a surface when its own distance leads back to it.
            vec2 hit = at;
            for (int j = 0; j < 4; ++j) {
                float along = dot(vec3(-hit.x * tan2.x, hit.y * tan2.y, 1.0) * warpDistance(hit, size, params) - near,
                                  far) / dot(far, far);
                vec2 next = warpAt(far, near, 1.0 / max(along, 1.0), tan2, depth);
                vec2 change = abs(next - hit) * vec2(size) * 0.5;
                hit = next;
                if (max(change.x, change.y) < 0.75) { open = hit; i = steps; break; }
            }
        } else if (isOpen) open = at;
        wasOpen = isOpen;
    }
    vec2 found = clamp(vec2(open.x * 0.5 + 0.5, 0.5 - open.y * 0.5), vec2(0.0), vec2(1.0));
    return warpFixed(found, size) ? picture : found;  // No second copy of a subtitle.
}
vec2 warpPicture(vec2 picture, vec4 r0, vec4 r1, vec4 r2, vec4 params, uvec4 info) {
    if (info.x == 1u) return warpRotation(picture, r0, r1, r2);
    if (info.x == 2u && info.y > 0u && info.z > 0u) return warpDepth(picture, r0, r1, r2, params, info.yz);
    return picture;
}
