"""
Procedural 3D mesh (.obj) and audio (.wav) asset generator for Naval Battleship.

Coordinate System Convention (Right-Handed, World Units = Grid Cells):
  - Origin (0, 0, 0): Geometric center along length (X) and beam (Z), at waterline (Y = 0).
  - +X / -X: Ship length axis, spanning [-L/2, +L/2] (+X = bow / fore, -X = stern / aft).
  - +Y / -Y: Vertical up axis (Y = 0.0 is waterline; lower hull reaches ~ -0.22,
             main deck sits near +0.22..+0.25, superstructure/masts rise up to +0.65).
  - +Z / -Z: Beam / width axis, spanning [-W/2, +W/2] (+Z = starboard, -Z = port).
  - Winding & Normals: Counter-clockwise (CCW) triangle winding viewed from outside;
             all vertex normals (vn) are unit vectors pointing outward, emitted as
             Wavefront OBJ `v`, `vn`, and triangulated `f v//vn` faces.
"""

import math
import os
import pathlib
import random
import struct
import wave


SAMPLE_RATE = 44100
PEAK_NORMALIZE = 0.80


# ---------------------------------------------------------------------------
# Vector Math Helpers
# ---------------------------------------------------------------------------

def _v_sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def _v_add(a, b):
    return (a[0] + b[0], a[1] + b[1], a[2] + b[2])


def _v_scale(a, s):
    return (a[0] * s, a[1] * s, a[2] * s)


def _v_dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def _v_cross(a, b):
    return (
        a[1] * b[2] - a[2] * b[1],
        a[2] * b[0] - a[0] * b[2],
        a[0] * b[1] - a[1] * b[0],
    )


def _v_norm(a):
    length = math.sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2])
    if length < 1e-12:
        return (0.0, 1.0, 0.0)
    inv = 1.0 / length
    return (a[0] * inv, a[1] * inv, a[2] * inv)


def _clean_float(val):
    if abs(val) < 5e-7:
        return 0.0
    return val


# ---------------------------------------------------------------------------
# Mesh Container & OBJ Writer
# ---------------------------------------------------------------------------

class Mesh:
    """ Indexed triangle mesh with deduplicated positions and outward normals. """

    def __init__(self):
        self.vertices = []
        self.normals = []
        self.faces = []  # List of ((v0, vn0), (v1, vn1), (v2, vn2)) 1-based
        self._v_map = {}
        self._n_map = {}

    def _add_vertex(self, p):
        px = _clean_float(p[0])
        py = _clean_float(p[1])
        pz = _clean_float(p[2])
        key = (round(px, 6), round(py, 6), round(pz, 6))
        idx = self._v_map.get(key)
        if idx is None:
            self.vertices.append(key)
            idx = len(self.vertices)
            self._v_map[key] = idx
        return idx

    def _add_normal(self, n):
        nu = _v_norm(n)
        nx = _clean_float(nu[0])
        ny = _clean_float(nu[1])
        nz = _clean_float(nu[2])
        key = (round(nx, 6), round(ny, 6), round(nz, 6))
        idx = self._n_map.get(key)
        if idx is None:
            self.normals.append(key)
            idx = len(self.normals)
            self._n_map[key] = idx
        return idx

    def add_triangle(self, p0, p1, p2, n0=None, n1=None, n2=None):
        e1 = _v_sub(p1, p0)
        e2 = _v_sub(p2, p0)
        cross = _v_cross(e1, e2)
        area2 = math.sqrt(_v_dot(cross, cross))
        if area2 < 1e-10:
            return
        face_n = _v_scale(cross, 1.0 / area2)

        if n0 is None:
            n0 = face_n
        if n1 is None:
            n1 = n0
        if n2 is None:
            n2 = n0

        avg_n = _v_add(_v_add(n0, n1), n2)
        if _v_dot(cross, avg_n) < 0.0:
            p1, p2 = p2, p1
            n1, n2 = n2, n1

        vi0 = self._add_vertex(p0)
        vi1 = self._add_vertex(p1)
        vi2 = self._add_vertex(p2)
        if vi0 == vi1 or vi1 == vi2 or vi2 == vi0:
            return

        ni0 = self._add_normal(n0)
        ni1 = self._add_normal(n1)
        ni2 = self._add_normal(n2)
        self.faces.append(((vi0, ni0), (vi1, ni1), (vi2, ni2)))

    def add_quad(self, p0, p1, p2, p3, n0=None, n1=None, n2=None, n3=None):
        if n0 is not None and n1 is None and n2 is None and n3 is None:
            n1 = n2 = n3 = n0
        self.add_triangle(p0, p1, p2, n0, n1, n2)
        self.add_triangle(p0, p2, p3, n0, n2, n3)

    def merge(self, other):
        v_list = other.vertices
        n_list = other.normals
        for (v0, n0), (v1, n1), (v2, n2) in other.faces:
            self.add_triangle(
                v_list[v0 - 1],
                v_list[v1 - 1],
                v_list[v2 - 1],
                n_list[n0 - 1],
                n_list[n1 - 1],
                n_list[n2 - 1],
            )
        return self

    def transformed(self, dx=0.0, dy=0.0, dz=0.0, yaw_deg=0.0, pitch_deg=0.0, roll_deg=0.0):
        cy, sy = math.cos(math.radians(yaw_deg)), math.sin(math.radians(yaw_deg))
        cp, sp = math.cos(math.radians(pitch_deg)), math.sin(math.radians(pitch_deg))
        cr, sr = math.cos(math.radians(roll_deg)), math.sin(math.radians(roll_deg))

        def rot(v):
            x, y, z = v
            # Roll around X
            y, z = y * cr - z * sr, y * sr + z * cr
            # Pitch around Z
            x, y = x * cp - y * sp, x * sp + y * cp
            # Yaw around Y
            x, z = x * cy + z * sy, -x * sy + z * cy
            return (x, y, z)

        out = Mesh()
        v_rot = [
            _v_add(rot(v), (dx, dy, dz))
            for v in self.vertices
        ]
        n_rot = [rot(n) for n in self.normals]
        for (v0, n0), (v1, n1), (v2, n2) in self.faces:
            out.add_triangle(
                v_rot[v0 - 1],
                v_rot[v1 - 1],
                v_rot[v2 - 1],
                n_rot[n0 - 1],
                n_rot[n1 - 1],
                n_rot[n2 - 1],
            )
        return out

    def bounds(self):
        xs = [v[0] for v in self.vertices]
        ys = [v[1] for v in self.vertices]
        zs = [v[2] for v in self.vertices]
        return (min(xs), max(xs)), (min(ys), max(ys)), (min(zs), max(zs))

    def write_obj(self, filepath, object_name):
        lines = [
            f"# Generated by Tools/GenerateAssets.py - {object_name}",
            "# Coordinate frame: +X forward ([-L/2, +L/2]), +Y up (waterline=0), +Z starboard ([-W/2, +W/2])",
            f"o {object_name}",
        ]
        for vx, vy, vz in self.vertices:
            lines.append(f"v {vx:.6f} {vy:.6f} {vz:.6f}")
        for nx, ny, nz in self.normals:
            lines.append(f"vn {nx:.6f} {ny:.6f} {nz:.6f}")
        for (v0, n0), (v1, n1), (v2, n2) in self.faces:
            lines.append(f"f {v0}//{n0} {v1}//{n1} {v2}//{n2}")
        lines.append("")
        pathlib.Path(filepath).write_text("\n".join(lines), encoding="utf-8", newline="\n")


# ---------------------------------------------------------------------------
# Required Helper Geometry Primitives
# ---------------------------------------------------------------------------

def box(cx, cy, cz, sx, sy, sz):
    """Axis-aligned box centered at (cx, cy, cz) with dimensions (sx, sy, sz)."""
    m = Mesh()
    x0, x1 = cx - sx * 0.5, cx + sx * 0.5
    y0, y1 = cy - sy * 0.5, cy + sy * 0.5
    z0, z1 = cz - sz * 0.5, cz + sz * 0.5

    # +X (fore)
    m.add_quad((x1, y0, z1), (x1, y0, z0), (x1, y1, z0), (x1, y1, z1), (1.0, 0.0, 0.0))
    # -X (aft)
    m.add_quad((x0, y0, z0), (x0, y0, z1), (x0, y1, z1), (x0, y1, z0), (-1.0, 0.0, 0.0))
    # +Y (top)
    m.add_quad((x0, y1, z1), (x1, y1, z1), (x1, y1, z0), (x0, y1, z0), (0.0, 1.0, 0.0))
    # -Y (bottom)
    m.add_quad((x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1), (0.0, -1.0, 0.0))
    # +Z (starboard)
    m.add_quad((x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1), (0.0, 0.0, 1.0))
    # -Z (port)
    m.add_quad((x1, y0, z0), (x0, y0, z0), (x0, y1, z0), (x1, y1, z0), (0.0, 0.0, -1.0))
    return m


def _sloped_block(cx, cy, cz, sx_bot, sz_bot, sx_top, sz_top, sy, dx_top=0.0, dz_top=0.0):
    """Trapezoidal prism with flat top/bottom and exact outward side normals."""
    m = Mesh()
    y0, y1 = cy - sy * 0.5, cy + sy * 0.5
    bx0, bx1 = cx - sx_bot * 0.5, cx + sx_bot * 0.5
    bz0, bz1 = cz - sz_bot * 0.5, cz + sz_bot * 0.5
    tx0, tx1 = cx + dx_top - sx_top * 0.5, cx + dx_top + sx_top * 0.5
    tz0, tz1 = cz + dz_top - sz_top * 0.5, cz + dz_top + sz_top * 0.5

    b00 = (bx0, y0, bz0)
    b10 = (bx1, y0, bz0)
    b11 = (bx1, y0, bz1)
    b01 = (bx0, y0, bz1)

    t00 = (tx0, y1, tz0)
    t10 = (tx1, y1, tz0)
    t11 = (tx1, y1, tz1)
    t01 = (tx0, y1, tz1)

    m.add_quad(t01, t11, t10, t00, (0.0, 1.0, 0.0))
    m.add_quad(b00, b10, b11, b01, (0.0, -1.0, 0.0))
    m.add_quad(b11, b10, t10, t11)
    m.add_quad(b00, b01, t01, t00)
    m.add_quad(b01, b11, t11, t01)
    m.add_quad(b10, b00, t00, t10)
    return m


def _axis_frame(axis):
    ax = axis.lower()
    if ax == "x":
        return (0.0, 1.0, 0.0), (0.0, 0.0, 1.0), (1.0, 0.0, 0.0)
    if ax == "y":
        return (0.0, 0.0, 1.0), (1.0, 0.0, 0.0), (0.0, 1.0, 0.0)
    if ax == "z":
        return (1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0)
    raise ValueError(f"Unsupported axis: {axis}")


def _frustum(cx, cy, cz, r_neg, r_pos, length_or_height, axis="y", segments=16, cap_neg=True, cap_pos=True):
    """Generalized cylinder / frustum / cone along x, y, or z with smooth side normals."""
    m = Mesh()
    u_vec, v_vec, w_vec = _axis_frame(axis)
    center = (cx, cy, cz)
    half = length_or_height * 0.5
    c_neg = _v_add(center, _v_scale(w_vec, -half))
    c_pos = _v_add(center, _v_scale(w_vec, half))
    w_neg = _v_scale(w_vec, -1.0)
    dr = r_pos - r_neg

    rad_dirs = []
    side_norms = []
    p_neg_ring = []
    p_pos_ring = []

    for i in range(segments):
        theta = (2.0 * math.pi * i) / segments
        ct, st = math.cos(theta), math.sin(theta)
        r_dir = _v_add(_v_scale(u_vec, ct), _v_scale(v_vec, st))
        rad_dirs.append(r_dir)
        # Outward normal perpendicular to slanted generator (L * w + dr * r_dir)
        sn = _v_norm(_v_add(_v_scale(r_dir, length_or_height), _v_scale(w_vec, -dr)))
        side_norms.append(sn)
        p_neg_ring.append(_v_add(c_neg, _v_scale(r_dir, r_neg)))
        p_pos_ring.append(_v_add(c_pos, _v_scale(r_dir, r_pos)))

    for i in range(segments):
        j = (i + 1) % segments
        n_i = side_norms[i]
        n_j = side_norms[j]
        if r_neg <= 1e-7 and r_pos > 1e-7:
            n_tip = _v_norm(_v_add(n_i, n_j))
            m.add_triangle(c_neg, p_pos_ring[j], p_pos_ring[i], n_tip, n_j, n_i)
        elif r_pos <= 1e-7 and r_neg > 1e-7:
            n_tip = _v_norm(_v_add(n_i, n_j))
            m.add_triangle(p_neg_ring[i], p_neg_ring[j], c_pos, n_i, n_j, n_tip)
        else:
            m.add_quad(
                p_neg_ring[i],
                p_neg_ring[j],
                p_pos_ring[j],
                p_pos_ring[i],
                n_i,
                n_j,
                n_j,
                n_i,
            )

        if cap_neg and r_neg > 1e-7:
            m.add_triangle(c_neg, p_neg_ring[j], p_neg_ring[i], w_neg, w_neg, w_neg)
        if cap_pos and r_pos > 1e-7:
            m.add_triangle(c_pos, p_pos_ring[i], p_pos_ring[j], w_vec, w_vec, w_vec)

    return m


def cylinder(cx, cy, cz, radius, length_or_height, axis="y", segments=16):
    """Smooth-shaded cylinder with flat end caps centered at (cx, cy, cz)."""
    return _frustum(
        cx,
        cy,
        cz,
        radius,
        radius,
        length_or_height,
        axis=axis,
        segments=segments,
        cap_neg=True,
        cap_pos=True,
    )


def uv_sphere(cx, cy, cz, radius, rings=12, sectors=16):
    """Smooth triangulated UV sphere centered at (cx, cy, cz)."""
    m = Mesh()
    center = (cx, cy, cz)
    south_n = (0.0, -1.0, 0.0)
    north_n = (0.0, 1.0, 0.0)
    south_p = (cx, cy - radius, cz)
    north_p = (cx, cy + radius, cz)

    grid_p = []
    grid_n = []
    for r in range(1, rings):
        phi = -0.5 * math.pi + (math.pi * r) / rings
        cp, sp = math.cos(phi), math.sin(phi)
        row_p = []
        row_n = []
        for s in range(sectors):
            theta = (2.0 * math.pi * s) / sectors
            ct, st = math.cos(theta), math.sin(theta)
            n = (cp * st, sp, cp * ct)
            p = _v_add(center, _v_scale(n, radius))
            row_p.append(p)
            row_n.append(n)
        grid_p.append(row_p)
        grid_n.append(row_n)

    for s in range(sectors):
        sn = (s + 1) % sectors
        # South polar fan
        m.add_triangle(
            south_p,
            grid_p[0][sn],
            grid_p[0][s],
            south_n,
            grid_n[0][sn],
            grid_n[0][s],
        )
        # North polar fan
        m.add_triangle(
            north_p,
            grid_p[-1][s],
            grid_p[-1][sn],
            north_n,
            grid_n[-1][s],
            grid_n[-1][sn],
        )

    for r in range(len(grid_p) - 1):
        for s in range(sectors):
            sn = (s + 1) % sectors
            m.add_quad(
                grid_p[r][s],
                grid_p[r][sn],
                grid_p[r + 1][sn],
                grid_p[r + 1][s],
                grid_n[r][s],
                grid_n[r][sn],
                grid_n[r + 1][sn],
                grid_n[r + 1][s],
            )

    return m


def _ellipsoid_cap_x(cx, cy, cz, radius_yz, length_x, positive_x=True, rings=8, sectors=20):
    """Smooth hemispherical/ellipsoidal nose or tail cap along +X or -X."""
    m = Mesh()
    sign = 1.0 if positive_x else -1.0
    tip_p = (cx + sign * length_x, cy, cz)
    tip_n = (sign, 0.0, 0.0)

    grid_p = []
    grid_n = []
    for r in range(rings):
        # u = 0 at base circle (x = cx), u -> 1 toward tip
        phi = (0.5 * math.pi * r) / rings
        cphi, sphi = math.cos(phi), math.sin(phi)
        row_p = []
        row_n = []
        for s in range(sectors):
            theta = (2.0 * math.pi * s) / sectors
            ct, st = math.cos(theta), math.sin(theta)
            px = cx + sign * length_x * sphi
            py = cy + radius_yz * cphi * ct
            pz = cz + radius_yz * cphi * st
            # Ellipsoid gradient normal: (x/Lx^2, y/R^2, z/R^2)
            nx = sign * sphi / max(length_x, 1e-6)
            ny = (cphi * ct) / max(radius_yz, 1e-6)
            nz = (cphi * st) / max(radius_yz, 1e-6)
            row_p.append((px, py, pz))
            row_n.append(_v_norm((nx, ny, nz)))
        grid_p.append(row_p)
        grid_n.append(row_n)

    for r in range(rings - 1):
        for s in range(sectors):
            sn = (s + 1) % sectors
            if positive_x:
                m.add_quad(
                    grid_p[r][s],
                    grid_p[r][sn],
                    grid_p[r + 1][sn],
                    grid_p[r + 1][s],
                    grid_n[r][s],
                    grid_n[r][sn],
                    grid_n[r + 1][sn],
                    grid_n[r + 1][s],
                )
            else:
                m.add_quad(
                    grid_p[r][sn],
                    grid_p[r][s],
                    grid_p[r + 1][s],
                    grid_p[r + 1][sn],
                    grid_n[r][sn],
                    grid_n[r][s],
                    grid_n[r + 1][s],
                    grid_n[r + 1][sn],
                )

    for s in range(sectors):
        sn = (s + 1) % sectors
        if positive_x:
            m.add_triangle(
                grid_p[-1][s],
                grid_p[-1][sn],
                tip_p,
                grid_n[-1][s],
                grid_n[-1][sn],
                tip_n,
            )
        else:
            m.add_triangle(
                grid_p[-1][sn],
                grid_p[-1][s],
                tip_p,
                grid_n[-1][sn],
                grid_n[-1][s],
                tip_n,
            )

    return m


def tapered_hull(length, height, width_mid, bow_sharpness, y_bottom=-0.22, stern_ratio=0.56, segments_x=18):
    """
    Multi-chine naval warship hull centered at (0, 0, 0) along X in [-length/2, +length/2].
    y_bottom defaults to -0.22 so height=0.47 spans [-0.22, +0.25] across the Y=0 waterline.
    """
    m = Mesh()
    half_len = length * 0.5
    half_beam = width_mid * 0.5
    y_top_base = y_bottom + height
    sharp = max(0.35, float(bow_sharpness))

    stations = []
    for i in range(segments_x + 1):
        u = i / segments_x  # 0.0 = stern (-X), 1.0 = bow (+X)
        x = -half_len + length * u

        # Longitudinal beam envelope
        if u < 0.24:
            t = u / 0.24
            s = 0.5 - 0.5 * math.cos(math.pi * t)
            beam_factor = stern_ratio + (1.0 - stern_ratio) * s
        elif u <= 0.56:
            beam_factor = 1.0
        else:
            t = (1.0 - u) / (1.0 - 0.56)
            beam_factor = max(0.015, t ** (0.85 * sharp))

        w_deck = half_beam * beam_factor
        # Slight hull flare above waterline and narrower keel
        w_wl = w_deck * (0.90 if u < 0.85 else 0.72)
        w_keel = max(0.006, w_deck * (0.42 if u < 0.80 else 0.16))

        # Subtle bow rake on keel and gentle sheer at very tip of prow
        if u > 0.82:
            rake_t = (u - 0.82) / 0.18
            y_keel = y_bottom + height * 0.28 * (rake_t * rake_t)
            y_sheer = 0.018 * (rake_t * rake_t)
        elif u < 0.12:
            stern_t = (0.12 - u) / 0.12
            y_keel = y_bottom + height * 0.22 * (stern_t * stern_t)
            y_sheer = 0.008 * stern_t
        else:
            y_keel = y_bottom
            y_sheer = 0.0

        y_deck = y_top_base + y_sheer
        y_wl = y_keel + (y_deck - y_keel) * 0.48

        # Closed 6-point cross-section loop:
        # 0: port deck, 1: stbd deck, 2: stbd waterline, 3: stbd keel, 4: port keel, 5: port waterline
        ring = [
            (x, y_deck, -w_deck),
            (x, y_deck, w_deck),
            (x, y_wl, w_wl),
            (x, y_keel, w_keel),
            (x, y_keel, -w_keel),
            (x, y_wl, -w_wl),
        ]
        stations.append(ring)

    # Precompute smooth outward normals along hull side strips (panels 1, 2, 4, 5)
    side_panels = (1, 2, 4, 5)
    station_panel_normals = [{p: [0.0, 0.0, 0.0] for p in side_panels} for _ in range(len(stations))]

    for i in range(segments_x):
        r0 = stations[i]
        r1 = stations[i + 1]
        # Crisp flat top deck (panel 0: 0 -> 1)
        m.add_quad(r0[0], r0[1], r1[1], r1[0], (0.0, 1.0, 0.0))
        # Crisp flat bottom keel (panel 3: 3 -> 4)
        m.add_quad(r0[3], r0[4], r1[4], r1[3], (0.0, -1.0, 0.0))

        for p in side_panels:
            q = (p + 1) % 6
            fn = _v_norm(_v_cross(_v_sub(r0[q], r0[p]), _v_sub(r1[p], r0[p])))
            for st_idx in (i, i + 1):
                acc = station_panel_normals[st_idx][p]
                acc[0] += fn[0]
                acc[1] += fn[1]
                acc[2] += fn[2]

    # Blend upper/lower chine normals slightly while keeping crisp gunwale & keel edges
    for i in range(segments_x):
        r0 = stations[i]
        r1 = stations[i + 1]
        for p in side_panels:
            q = (p + 1) % 6
            n0 = _v_norm(station_panel_normals[i][p])
            n1 = _v_norm(station_panel_normals[i + 1][p])
            m.add_quad(r0[p], r0[q], r1[q], r1[p], n0, n0, n1, n1)

    # Cap stern transom (-X)
    stern = stations[0]
    n_stern = (-1.0, 0.0, 0.0)
    c_stern = (
        stern[0][0],
        0.5 * (stern[0][1] + stern[3][1]),
        0.0,
    )
    for p in range(6):
        q = (p + 1) % 6
        m.add_triangle(c_stern, stern[q], stern[p], n_stern, n_stern, n_stern)

    # Cap bow stem (+X)
    bow = stations[-1]
    n_bow = (1.0, 0.0, 0.0)
    c_bow = (
        bow[0][0],
        0.5 * (bow[0][1] + bow[3][1]),
        0.0,
    )
    for p in range(6):
        q = (p + 1) % 6
        m.add_triangle(c_bow, bow[p], bow[q], n_bow, n_bow, n_bow)

    return m


# ---------------------------------------------------------------------------
# Reusable Naval Detail Sub-Assemblies
# ---------------------------------------------------------------------------

def _gun_turret(cx, y_deck, cz, size_x, size_y, size_z, barrel_count, barrel_len, barrel_radius, facing_fore=True):
    """Armored naval turret with barbette and horizontal gun barrels."""
    m = Mesh()
    sign = 1.0 if facing_fore else -1.0
    # Cylindrical barbette extending slightly below deck for seamless seating
    barbette_r = min(size_x, size_z) * 0.40
    m.merge(cylinder(cx, y_deck + 0.01, cz, barbette_r, 0.08, axis="y", segments=14))

    # Sloped armored turret house
    house_cy = y_deck + 0.03 + size_y * 0.5
    m.merge(
        _sloped_block(
            cx,
            house_cy,
            cz,
            size_x,
            size_z,
            size_x * 0.72,
            size_z * 0.76,
            size_y,
            dx_top=-sign * size_x * 0.06,
        )
    )

    # Horizontal barrels
    barrel_y = house_cy + size_y * 0.05
    start_x = cx + sign * (size_x * 0.36)
    barrel_cx = start_x + sign * (barrel_len * 0.5)

    if barrel_count == 1:
        z_offsets = [0.0]
    else:
        spread = size_z * 0.54
        z_offsets = [
            -0.5 * spread + spread * (k / (barrel_count - 1))
            for k in range(barrel_count)
        ]

    for dz in z_offsets:
        bz = cz + dz
        # Mantlet sleeve
        m.merge(
            cylinder(
                start_x + sign * 0.03,
                barrel_y,
                bz,
                barrel_radius * 1.45,
                0.08,
                axis="x",
                segments=10,
            )
        )
        # Main barrel tube
        m.merge(
            cylinder(
                barrel_cx,
                barrel_y,
                bz,
                barrel_radius,
                barrel_len,
                axis="x",
                segments=10,
            )
        )
    return m


def _radar_mast(cx, y_base, cz, y_top, base_r=0.024):
    """Tapered naval mast with yardarms and top radar scanner."""
    m = Mesh()
    h = y_top - y_base
    m.merge(_frustum(cx, y_base + h * 0.5, cz, base_r, base_r * 0.42, h, axis="y", segments=10))
    # Lower and upper radar crossbars
    m.merge(box(cx, y_base + h * 0.52, cz, 0.022, 0.018, 0.18))
    m.merge(box(cx, y_base + h * 0.78, cz, 0.018, 0.015, 0.12))
    # Rotating bar radar array near top
    m.merge(box(cx + 0.01, y_top - 0.015, cz, 0.032, 0.022, 0.14))
    return m


# ---------------------------------------------------------------------------
# 8 Required Static Mesh Generators
# ---------------------------------------------------------------------------

def build_carrier():
    """1. Carrier.obj (length 4.7, width 0.78)."""
    m = Mesh()
    # Tapered lower hull (sits slightly narrower than the overhanging flight deck)
    m.merge(tapered_hull(length=4.46, height=0.42, width_mid=0.54, bow_sharpness=1.25, y_bottom=-0.22, stern_ratio=0.62, segments_x=20))

    # Hangar sponsons flaring out from hull up to underside of flight deck
    m.merge(_sloped_block(0.05, 0.19, 0.0, 3.85, 0.50, 4.35, 0.68, 0.09))

    # Main axial flight deck spanning full length [-2.35, +2.35] = 4.70
    # Starboard edge reaches +0.39, port main deck reaches -0.31
    m.merge(_sloped_block(0.0, 0.25, 0.04, 4.56, 0.66, 4.70, 0.70, 0.05))

    # Wide angled port landing deck overhang extending port edge to -0.39 (total beam [-0.39, +0.39] = 0.78)
    angled_waist = box(0.0, 0.252, 0.0, 2.35, 0.046, 0.24).transformed(
        dx=-0.18, dy=0.0, dz=-0.168, yaw_deg=5.0
    )
    # Clip-safe sponsons & port elevator decklet within [-0.39, +0.39]
    m.merge(angled_waist)
    m.merge(box(0.55, 0.245, 0.33, 0.52, 0.035, 0.12))   # Starboard aircraft elevator
    m.merge(box(-0.95, 0.245, 0.33, 0.48, 0.035, 0.12))  # Aft starboard elevator

    # Starboard island bridge tower (+Z side)
    island_z = 0.27
    m.merge(_sloped_block(-0.28, 0.355, island_z, 0.88, 0.16, 0.76, 0.14, 0.17))
    # Navigation & flight control bridge levels
    m.merge(box(-0.14, 0.47, island_z - 0.01, 0.46, 0.08, 0.16))
    m.merge(box(-0.34, 0.465, island_z, 0.26, 0.07, 0.13))
    # Radar dome & primary radar mast rising to +0.65
    m.merge(uv_sphere(-0.02, 0.525, island_z, 0.035, rings=8, sectors=12))
    m.merge(_radar_mast(-0.32, 0.49, island_z, 0.65, base_r=0.022))

    return m


def build_battleship():
    """2. Battleship.obj (length 3.75, width 0.68)."""
    m = Mesh()
    # Armored tapered hull spanning [-1.875, +1.875] and [-0.34, +0.34]
    m.merge(tapered_hull(length=3.75, height=0.46, width_mid=0.68, bow_sharpness=1.20, y_bottom=-0.22, stern_ratio=0.58, segments_x=20))

    # Central armored citadel deckhouse
    m.merge(_sloped_block(-0.04, 0.285, 0.0, 1.56, 0.46, 1.42, 0.40, 0.11))

    # Secondary battery casemates (port & starboard amidships)
    for side in (-1.0, 1.0):
        for sx in (-0.36, 0.0, 0.34):
            m.merge(cylinder(sx, 0.345, side * 0.19, 0.045, 0.04, axis="y", segments=10))
            m.merge(cylinder(sx, 0.355, side * 0.24, 0.010, 0.09, axis="z", segments=8))

    # Tiered central superstructure (fore command tower & aft fire-control deckhouse)
    m.merge(_sloped_block(0.28, 0.39, 0.0, 0.54, 0.32, 0.44, 0.26, 0.12))
    m.merge(_sloped_block(0.32, 0.49, 0.0, 0.34, 0.24, 0.26, 0.18, 0.10))
    m.merge(box(0.34, 0.56, 0.0, 0.18, 0.06, 0.22))  # Armored bridge wings
    m.merge(_sloped_block(-0.44, 0.375, 0.0, 0.44, 0.28, 0.34, 0.22, 0.09))

    # Raked central smokestack with cap
    m.merge(
        cylinder(-0.08, 0.45, 0.0, 0.085, 0.26, axis="y", segments=16).transformed(pitch_deg=8.0)
    )
    m.merge(
        cylinder(-0.10, 0.575, 0.0, 0.092, 0.03, axis="y", segments=16).transformed(pitch_deg=8.0)
    )

    # Fire-control mast rising to +0.65
    m.merge(_radar_mast(0.26, 0.54, 0.0, 0.65, base_r=0.022))

    # Fore & aft 3-gun main battery turrets (plus superfiring 3-gun turret look / twin main turrets)
    m.merge(
        _gun_turret(
            cx=1.02,
            y_deck=0.24,
            cz=0.0,
            size_x=0.36,
            size_y=0.11,
            size_z=0.32,
            barrel_count=3,
            barrel_len=0.40,
            barrel_radius=0.018,
            facing_fore=True,
        )
    )
    m.merge(
        _gun_turret(
            cx=-1.04,
            y_deck=0.24,
            cz=0.0,
            size_x=0.36,
            size_y=0.11,
            size_z=0.32,
            barrel_count=3,
            barrel_len=0.40,
            barrel_radius=0.018,
            facing_fore=False,
        )
    )

    return m


def build_cruiser():
    """3. Cruiser.obj (length 2.8, width 0.58)."""
    m = Mesh()
    # Sleek guided-missile cruiser hull spanning [-1.40, +1.40] and [-0.29, +0.29]
    m.merge(tapered_hull(length=2.80, height=0.45, width_mid=0.58, bow_sharpness=1.45, y_bottom=-0.22, stern_ratio=0.56, segments_x=18))

    # Stealth-faceted central superstructure & bridge
    m.merge(_sloped_block(0.06, 0.285, 0.0, 1.12, 0.38, 0.96, 0.31, 0.13))
    m.merge(_sloped_block(0.26, 0.40, 0.0, 0.46, 0.28, 0.34, 0.22, 0.12, dx_top=-0.03))
    m.merge(box(0.32, 0.44, 0.0, 0.22, 0.05, 0.25))  # Bridge observation windows block

    # Exhaust stack amidships
    m.merge(_sloped_block(-0.18, 0.40, 0.0, 0.26, 0.18, 0.20, 0.14, 0.12, dx_top=-0.02))

    # Radar mast rising to +0.63
    m.merge(_radar_mast(0.16, 0.45, 0.0, 0.63, base_r=0.020))

    # Fore turret with barrel + forward VLS deck bank
    m.merge(box(0.60, 0.245, 0.0, 0.20, 0.04, 0.20))
    m.merge(
        _gun_turret(
            cx=0.86,
            y_deck=0.23,
            cz=0.0,
            size_x=0.22,
            size_y=0.085,
            size_z=0.20,
            barrel_count=1,
            barrel_len=0.28,
            barrel_radius=0.015,
            facing_fore=True,
        )
    )

    # Aft VLS missile cell deck + aft secondary turret deck
    m.merge(_sloped_block(-0.68, 0.255, 0.0, 0.38, 0.28, 0.34, 0.24, 0.06))
    for gx in (-0.77, -0.68, -0.59):
        for gz in (-0.06, 0.06):
            m.merge(box(gx, 0.29, gz, 0.06, 0.02, 0.08))
    m.merge(
        _gun_turret(
            cx=-1.02,
            y_deck=0.23,
            cz=0.0,
            size_x=0.18,
            size_y=0.075,
            size_z=0.17,
            barrel_count=1,
            barrel_len=0.20,
            barrel_radius=0.012,
            facing_fore=False,
        )
    )

    return m


def build_submarine():
    """4. Submarine.obj (length 2.8, width 0.48)."""
    m = Mesh()
    hull_r = 0.205
    hull_cy = -0.015  # Spans [-0.22, +0.19] vertically for realistic awash waterline silhouette

    # Central horizontal cylindrical pressure hull: x in [-0.62, +0.96] (length 1.58)
    m.merge(
        _frustum(
            0.17,
            hull_cy,
            0.0,
            hull_r,
            hull_r,
            1.58,
            axis="x",
            segments=22,
            cap_neg=False,
            cap_pos=False,
        )
    )

    # Smooth hemispherical/teardrop bow: x from +0.96 to +1.40 (length 0.44 -> +1.40 exact)
    m.merge(_ellipsoid_cap_x(0.96, hull_cy, 0.0, hull_r, 0.44, positive_x=True, rings=8, sectors=22))

    # Conical hydrodynamic stern tailcone: x from -0.62 to -1.36 + rounded prop boss to -1.40
    m.merge(
        _frustum(
            -0.99,
            hull_cy,
            0.0,
            0.036,
            hull_r,
            0.74,
            axis="x",
            segments=22,
            cap_neg=False,
            cap_pos=False,
        )
    )
    m.merge(_ellipsoid_cap_x(-1.36, hull_cy, 0.0, 0.036, 0.04, positive_x=False, rings=4, sectors=16))

    # Streamlined dorsal casing strip along upper hull
    m.merge(_sloped_block(0.16, hull_cy + hull_r - 0.015, 0.0, 1.75, 0.14, 1.55, 0.10, 0.05))

    # Dorsal conning tower (sail)
    sail_x = 0.30
    m.merge(_sloped_block(sail_x, 0.31, 0.0, 0.46, 0.13, 0.36, 0.10, 0.28, dx_top=-0.02))
    # Rounded sail leading edge
    m.merge(cylinder(sail_x + 0.18, 0.31, 0.0, 0.052, 0.27, axis="y", segments=12))
    # Periscopes & snorkel masts
    m.merge(cylinder(sail_x + 0.04, 0.51, 0.0, 0.014, 0.15, axis="y", segments=10))
    m.merge(cylinder(sail_x - 0.06, 0.49, 0.018, 0.011, 0.11, axis="y", segments=10))

    # Sail dive planes spanning full width [-0.24, +0.24] = 0.48
    m.merge(_sloped_block(sail_x + 0.03, 0.33, 0.0, 0.16, 0.48, 0.12, 0.48, 0.024, dx_top=-0.01))

    # Stern cruciform fins (horizontal planes [-0.24, +0.24], vertical rudders [-0.24, +0.22])
    fin_x = -1.18
    m.merge(_sloped_block(fin_x, hull_cy, 0.0, 0.20, 0.48, 0.12, 0.48, 0.024, dx_top=-0.02))
    m.merge(box(fin_x, hull_cy + 0.005, 0.0, 0.17, 0.45, 0.024))

    return m


def build_destroyer():
    """5. Destroyer.obj (length 1.85, width 0.50)."""
    m = Mesh()
    # Fast escort tapered hull spanning [-0.925, +0.925] and [-0.25, +0.25]
    m.merge(tapered_hull(length=1.85, height=0.42, width_mid=0.50, bow_sharpness=1.55, y_bottom=-0.20, stern_ratio=0.58, segments_x=16))

    # Compact sloped bridge & hangar block
    m.merge(_sloped_block(0.06, 0.275, 0.0, 0.72, 0.33, 0.58, 0.26, 0.13, dx_top=-0.02))
    m.merge(_sloped_block(0.20, 0.385, 0.0, 0.30, 0.24, 0.22, 0.19, 0.10, dx_top=-0.02))

    # Compact funnel & mast
    m.merge(cylinder(-0.08, 0.38, 0.0, 0.052, 0.12, axis="y", segments=12).transformed(pitch_deg=7.0))
    m.merge(_radar_mast(0.14, 0.43, 0.0, 0.57, base_r=0.016))

    # Fore gun turret
    m.merge(
        _gun_turret(
            cx=0.55,
            y_deck=0.22,
            cz=0.0,
            size_x=0.18,
            size_y=0.075,
            size_z=0.17,
            barrel_count=1,
            barrel_len=0.22,
            barrel_radius=0.013,
            facing_fore=True,
        )
    )

    # Aft helicopter hangar step + raised flat helipad deck
    m.merge(box(-0.24, 0.265, 0.0, 0.22, 0.09, 0.28))
    m.merge(_sloped_block(-0.62, 0.228, 0.0, 0.56, 0.34, 0.54, 0.36, 0.032))

    return m


def build_buoy_marker():
    """6. BuoyMarker.obj (radius 0.22, height 0.55)."""
    m = Mesh()
    # Total Y span: [-0.12, +0.43] -> height = 0.55; max radius = 0.22
    # Submerged counterweight keel ring & octagonal flotation collar across waterline
    m.merge(_frustum(0.0, -0.07, 0.0, 0.13, 0.22, 0.10, axis="y", segments=8))
    m.merge(cylinder(0.0, 0.015, 0.0, 0.22, 0.07, axis="y", segments=8))
    m.merge(_frustum(0.0, 0.08, 0.0, 0.22, 0.13, 0.06, axis="y", segments=8))

    # Tapered cylindrical/octagonal marker peg column
    m.merge(_frustum(0.0, 0.205, 0.0, 0.11, 0.058, 0.19, axis="y", segments=12))
    # Lantern gallery collar
    m.merge(cylinder(0.0, 0.305, 0.0, 0.078, 0.024, axis="y", segments=12))

    # Top beacon sphere reaching +0.43 (0.355 + 0.075 = 0.43; 0.43 - (-0.12) = 0.55)
    m.merge(uv_sphere(0.0, 0.355, 0.0, 0.075, rings=10, sectors=16))

    return m


def build_projectile():
    """7. Projectile.obj (length 0.35, radius 0.08)."""
    m = Mesh()
    # Centered along X in [-0.175, +0.175] (total length 0.35), max radius 0.08
    # Slight boat-tail base [-0.175, -0.135]
    m.merge(_frustum(-0.155, 0.0, 0.0, 0.066, 0.078, 0.04, axis="x", segments=16, cap_neg=True, cap_pos=False))
    # Copper driving band & cylindrical shell body [-0.135, +0.025]
    m.merge(_frustum(-0.115, 0.0, 0.0, 0.080, 0.080, 0.04, axis="x", segments=16, cap_neg=True, cap_pos=True))
    m.merge(_frustum(-0.045, 0.0, 0.0, 0.078, 0.078, 0.14, axis="x", segments=16, cap_neg=False, cap_pos=False))
    # Two-stage ogive/conical artillery nose [+0.025, +0.175]
    m.merge(_frustum(0.065, 0.0, 0.0, 0.078, 0.046, 0.08, axis="x", segments=16, cap_neg=False, cap_pos=False))
    m.merge(_frustum(0.140, 0.0, 0.0, 0.046, 0.0, 0.07, axis="x", segments=16, cap_neg=False, cap_pos=False))
    return m


def build_explosion_sphere():
    """8. ExplosionSphere.obj (radius 0.5, 12x16 UV sphere)."""
    return uv_sphere(0.0, 0.0, 0.0, radius=0.5, rings=12, sectors=16)


# ---------------------------------------------------------------------------
# Audio DSP Helpers & WAV Writer (16-bit Mono 44100 Hz PCM)
# ---------------------------------------------------------------------------

def _one_pole_lowpass(samples, cutoff_hz):
    rc = 1.0 / (2.0 * math.pi * max(cutoff_hz, 1.0))
    dt = 1.0 / SAMPLE_RATE
    alpha = dt / (rc + dt)
    out = [0.0] * len(samples)
    y = 0.0
    for i, x in enumerate(samples):
        y += alpha * (x - y)
        out[i] = y
    return out


def _one_pole_highpass(samples, cutoff_hz):
    lp = _one_pole_lowpass(samples, cutoff_hz)
    return [x - l for x, l in zip(samples, lp)]


def _apply_edge_envelope(samples, attack_s=0.004, release_s=0.035):
    n = len(samples)
    n_att = min(n, max(1, int(attack_s * SAMPLE_RATE)))
    n_rel = min(n, max(1, int(release_s * SAMPLE_RATE)))
    out = list(samples)
    for i in range(n_att):
        w = 0.5 - 0.5 * math.cos(math.pi * (i / n_att))
        out[i] *= w
    for i in range(n_rel):
        idx = n - 1 - i
        w = 0.5 - 0.5 * math.cos(math.pi * (i / n_rel))
        out[idx] *= w
    return out


def _multi_tap_reverb(samples, taps):
    """Lightweight feedback-free multi-tap reflections [(delay_s, gain), ...]."""
    n = len(samples)
    out = list(samples)
    for delay_s, gain in taps:
        d = int(delay_s * SAMPLE_RATE)
        if d <= 0 or d >= n:
            continue
        for i in range(d, n):
            out[i] += samples[i - d] * gain
    return out


def _write_wav_mono16(filepath, samples, peak=PEAK_NORMALIZE):
    max_abs = max((abs(s) for s in samples), default=0.0)
    scale = (peak * 32767.0 / max_abs) if max_abs > 1e-9 else 0.0
    pcm = [max(-32767, min(32767, int(round(s * scale)))) for s in samples]
    raw_bytes = struct.pack("<" + "h" * len(pcm), *pcm)

    os.makedirs(os.path.dirname(filepath), exist_ok=True)
    with wave.open(str(filepath), "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(SAMPLE_RATE)
        wf.writeframes(raw_bytes)


# ---------------------------------------------------------------------------
# 8 Required Naval Sound Effect Synthesizers
# ---------------------------------------------------------------------------

def synth_cannon_fire(rng):
    """1. cannon_fire.wav (~0.85s): 140Hz->45Hz punch + filtered noise burst + booming tail."""
    n = int(0.85 * SAMPLE_RATE)
    dt = 1.0 / SAMPLE_RATE
    two_pi = 2.0 * math.pi
    sin = math.sin
    exp = math.exp
    tanh = math.tanh

    out = [0.0] * n
    phase_punch = 0.0
    phase_sub = 0.0
    lp_burst = 0.0
    lp_boom = 0.0

    for i in range(n):
        t = i * dt
        # Sharp low-mid transient punch: 140 Hz -> 45 Hz pitch drop
        f_punch = 45.0 + 95.0 * exp(-t * 18.0)
        phase_punch += two_pi * f_punch * dt
        env_punch = exp(-t * 9.5)
        punch = tanh(1.7 * (sin(phase_punch) + 0.35 * sin(2.0 * phase_punch))) * env_punch

        # Time-varying low-pass filtered muzzle blast noise
        wn = rng.uniform(-1.0, 1.0)
        cutoff = 260.0 + 3200.0 * exp(-t * 24.0)
        alpha = dt / (1.0 / (two_pi * cutoff) + dt)
        lp_burst += alpha * (wn - lp_burst)
        env_burst = exp(-t * 16.0) + 0.32 * exp(-((t - 0.028) ** 2) / 0.00045)
        burst = tanh(1.9 * lp_burst) * env_burst * 0.85

        # Booming low-frequency reverberant tail
        f_sub = 34.0 + 18.0 * exp(-t * 4.0)
        phase_sub += two_pi * f_sub * dt
        alpha_boom = dt / (1.0 / (two_pi * 150.0) + dt)
        lp_boom += alpha_boom * (wn - lp_boom)
        env_tail = (1.0 - exp(-t * 40.0)) * exp(-t * 4.2)
        boom = (0.55 * sin(phase_sub) + 0.75 * lp_boom) * env_tail

        out[i] = 1.10 * punch + 0.85 * burst + 0.65 * boom

    out = _multi_tap_reverb(out, [(0.043, 0.26), (0.097, 0.16), (0.173, 0.09)])
    return _apply_edge_envelope(out, attack_s=0.002, release_s=0.045)


def synth_water_splash(rng):
    """2. water_splash.wav (~0.75s): band-modulated noise splash + 400-1100Hz bubbly sine blips."""
    n = int(0.75 * SAMPLE_RATE)
    dt = 1.0 / SAMPLE_RATE
    two_pi = 2.0 * math.pi
    sin = math.sin
    exp = math.exp

    raw_noise = [rng.uniform(-1.0, 1.0) for _ in range(n)]
    low_plunge = _one_pole_highpass(_one_pole_lowpass(raw_noise, 950.0), 180.0)
    spray_band = _one_pole_highpass(_one_pole_lowpass(raw_noise, 3400.0), 550.0)

    out = [0.0] * n
    lfo_p1 = rng.uniform(0.0, two_pi)
    lfo_p2 = rng.uniform(0.0, two_pi)

    for i in range(n):
        t = i * dt
        # Initial entry plunge + rising spray wash with ripple modulation
        env_plunge = (1.0 - exp(-t * 95.0)) * exp(-t * 11.0)
        env_spray = (1.0 - exp(-max(0.0, t - 0.025) * 28.0)) * exp(-max(0.0, t - 0.025) * 5.2)
        mod = 0.68 + 0.22 * sin(two_pi * 17.0 * t + lfo_p1) + 0.16 * sin(two_pi * 29.0 * t + lfo_p2)
        out[i] = 0.90 * low_plunge[i] * env_plunge + 0.85 * spray_band[i] * env_spray * mod

    # Overlay 32 high-frequency bubbly water droplet blips (400 - 1100 Hz upward chirps)
    for _ in range(32):
        t0 = rng.uniform(0.02, 0.66)
        dur = rng.uniform(0.020, 0.052)
        f0 = rng.uniform(400.0, 1100.0)
        amp = rng.uniform(0.10, 0.28) * exp(-t0 * 1.4)
        i0 = int(t0 * SAMPLE_RATE)
        ilen = min(n - i0, int(dur * SAMPLE_RATE))
        phase = 0.0
        for k in range(ilen):
            u = k / max(1, ilen)
            # Physical air-bubble pitch rise as bubble reaches water surface
            freq = f0 * (1.0 + 0.38 * (u * u))
            phase += two_pi * freq * dt
            env = math.sin(math.pi * u) * exp(-2.4 * u)
            out[i0 + k] += amp * sin(phase) * env

    out = _multi_tap_reverb(out, [(0.031, 0.20), (0.068, 0.11)])
    return _apply_edge_envelope(out, attack_s=0.003, release_s=0.040)


def synth_explosion_hit(rng):
    """3. explosion_hit.wav (~1.2s): sub-bass (90->28Hz) + mid crunch overdrive + crackling debris."""
    n = int(1.20 * SAMPLE_RATE)
    dt = 1.0 / SAMPLE_RATE
    two_pi = 2.0 * math.pi
    sin = math.sin
    exp = math.exp
    tanh = math.tanh

    wn = [rng.uniform(-1.0, 1.0) for _ in range(n)]
    mid_noise = _one_pole_highpass(_one_pole_lowpass(wn, 1650.0), 140.0)
    high_noise = _one_pole_highpass(_one_pole_lowpass(wn, 4600.0), 850.0)
    rumble_noise = _one_pole_lowpass(wn, 190.0)

    # Sparse stochastic debris crackle impulses
    crackle = [0.0] * n
    t_cursor = 0.045
    while t_cursor < 1.12:
        idx = int(t_cursor * SAMPLE_RATE)
        burst_len = min(n - idx, int(rng.uniform(0.004, 0.016) * SAMPLE_RATE))
        burst_amp = rng.uniform(0.25, 0.85) * exp(-t_cursor * 2.1)
        for k in range(burst_len):
            crackle[idx + k] += high_noise[idx + k] * burst_amp * exp(-k / (0.004 * SAMPLE_RATE))
        t_cursor += rng.uniform(0.008, 0.038) * (1.0 + 1.4 * t_cursor)

    out = [0.0] * n
    p_sub = 0.0
    p_sub2 = 0.0
    for i in range(n):
        t = i * dt
        # Heavy detonation sub-bass 90 Hz -> 28 Hz
        f_sub = 28.0 + 62.0 * exp(-t * 8.5)
        p_sub += two_pi * f_sub * dt
        p_sub2 += two_pi * (0.5 * f_sub) * dt
        sub = (0.82 * sin(p_sub) + 0.38 * sin(p_sub2)) * exp(-t * 3.1)

        # Mid-range crunch overdrive
        metallic = 0.25 * sin(two_pi * 168.0 * t) + 0.18 * sin(two_pi * 263.0 * t)
        crunch_in = (1.35 * mid_noise[i] + metallic) * exp(-t * 6.8)
        crunch = tanh(2.9 * crunch_in) * 0.72

        # Rumble + crackling shrapnel tail
        rumble = rumble_noise[i] * (1.0 - exp(-t * 30.0)) * exp(-t * 2.4) * 0.85
        out[i] = sub + crunch + rumble + 0.55 * crackle[i]

    out = _multi_tap_reverb(out, [(0.058, 0.24), (0.134, 0.15), (0.241, 0.08)])
    return _apply_edge_envelope(out, attack_s=0.002, release_s=0.055)


def synth_ship_sinking(rng):
    """4. ship_sinking.wav (~2.2s): muffled blast + metallic FM sweep (180->75Hz) + rising bubble warbles."""
    n = int(2.20 * SAMPLE_RATE)
    dt = 1.0 / SAMPLE_RATE
    two_pi = 2.0 * math.pi
    sin = math.sin
    exp = math.exp
    tanh = math.tanh

    wn = [rng.uniform(-1.0, 1.0) for _ in range(n)]
    muffled_noise = _one_pole_lowpass(wn, 380.0)
    water_churn = _one_pole_highpass(_one_pole_lowpass(wn, 1100.0), 160.0)

    out = [0.0] * n
    p_blast = 0.0
    p_blast2 = 0.0
    p_car1 = 0.0
    p_mod1 = 0.0
    p_car2 = 0.0
    p_mod2 = 0.0

    for i in range(n):
        t = i * dt
        # Initial & secondary muffled underwater bulkhead blasts
        f_b1 = 30.0 + 58.0 * exp(-t * 9.0)
        p_blast += two_pi * f_b1 * dt
        blast1 = (0.75 * sin(p_blast) + 0.90 * muffled_noise[i]) * exp(-t * 5.8)

        t2 = max(0.0, t - 0.30)
        e2 = (1.0 - exp(-t2 * 80.0)) * exp(-t2 * 6.5) if t > 0.30 else 0.0
        f_b2 = 34.0 + 42.0 * exp(-t2 * 10.0)
        p_blast2 += two_pi * f_b2 * dt
        blast2 = 0.45 * (0.65 * sin(p_blast2) + 0.80 * muffled_noise[i]) * e2

        # Groaning metallic low-mid FM sweep: 180 Hz -> 75 Hz
        u = min(1.0, max(0.0, (t - 0.10) / 1.85))
        f_c1 = 180.0 - 105.0 * (u ** 0.78)
        f_m1 = f_c1 * 1.414
        f_c2 = f_c1 * 1.333
        f_m2 = f_c2 * 2.236
        p_mod1 += two_pi * f_m1 * dt
        p_car1 += two_pi * f_c1 * dt
        p_mod2 += two_pi * f_m2 * dt
        p_car2 += two_pi * f_c2 * dt

        groan_env = math.sin(math.pi * u) ** 1.15 if 0.10 <= t <= 1.95 else 0.0
        mod_idx = 1.65 * groan_env * (0.75 + 0.25 * sin(two_pi * 3.2 * t))
        groan_raw = 0.65 * sin(p_car1 + mod_idx * sin(p_mod1)) + 0.35 * sin(p_car2 + 0.9 * mod_idx * sin(p_mod2))
        groan = tanh(1.4 * groan_raw) * groan_env * 0.52

        # Churning underwater wash
        churn_env = (1.0 - exp(-t * 3.5)) * exp(-max(0.0, t - 0.5) * 1.35)
        churn = water_churn[i] * churn_env * 0.28

        out[i] = blast1 + blast2 + groan + churn

    # Smooth low-pass on hull groan + blasts so it sounds submerged and rich
    out = _one_pole_lowpass(out, 1450.0)

    # Rising underwater bubble warbles (38 air pockets escaping as vessel submerges)
    for _ in range(38):
        t0 = rng.uniform(0.22, 2.02)
        dur = rng.uniform(0.055, 0.155)
        f_start = rng.uniform(230.0, 620.0)
        f_rise = rng.uniform(1.30, 1.75)
        warble_hz = rng.uniform(18.0, 34.0)
        amp = rng.uniform(0.08, 0.22) * (1.0 - 0.35 * (t0 / 2.2))
        i0 = int(t0 * SAMPLE_RATE)
        ilen = min(n - i0, int(dur * SAMPLE_RATE))
        phase = 0.0
        for k in range(ilen):
            u = k / max(1, ilen)
            freq = f_start * (1.0 + (f_rise - 1.0) * (u ** 1.3)) * (1.0 + 0.06 * sin(two_pi * warble_hz * k * dt))
            phase += two_pi * freq * dt
            env = math.sin(math.pi * u) * exp(-1.2 * u)
            out[i0 + k] += amp * sin(phase) * env

    out = _multi_tap_reverb(out, [(0.067, 0.22), (0.149, 0.14)])
    return _apply_edge_envelope(out, attack_s=0.004, release_s=0.110)


def synth_sonar_ping(_rng):
    """5. sonar_ping.wav (~0.9s): 1280 Hz pure ping + subtle 2560 Hz harmonic, 5ms attack, reverb decay."""
    n = int(0.90 * SAMPLE_RATE)
    dt = 1.0 / SAMPLE_RATE
    two_pi = 2.0 * math.pi
    sin = math.sin
    exp = math.exp

    n_att = max(1, int(0.005 * SAMPLE_RATE))  # Crisp 5ms smooth attack
    out = [0.0] * n

    for i in range(n):
        t = i * dt
        if i < n_att:
            att = 0.5 - 0.5 * math.cos(math.pi * (i / n_att))
        else:
            att = 1.0

        # Dual-stage smooth reverberant exponential decay
        env_main = att * (0.74 * exp(-t * 5.0) + 0.26 * exp(-t * 2.5))
        env_harm = att * exp(-t * 9.5)
        env_body = att * exp(-t * 18.0)

        # Primary 1280 Hz ping + subtle stereo-chorus shimmer + 2560 Hz harmonic
        fundamental = 0.86 * sin(two_pi * 1280.0 * t) + 0.14 * sin(two_pi * 1280.9 * t)
        harmonic = 0.13 * sin(two_pi * 2560.0 * t)
        hull_touch = 0.04 * sin(two_pi * 640.0 * t)

        out[i] = fundamental * env_main + harmonic * env_harm + hull_touch * env_body

    # Subtle underwater acoustic reflections
    out = _multi_tap_reverb(out, [(0.071, 0.18), (0.148, 0.10), (0.243, 0.055)])
    return _apply_edge_envelope(out, attack_s=0.005, release_s=0.055)


def _add_brass_note(buf, start_s, dur_s, freq_hz, amp, vibrato=True):
    """Synthesize a warm additive saw/triangle brass note into buf."""
    n = len(buf)
    dt = 1.0 / SAMPLE_RATE
    two_pi = 2.0 * math.pi
    sin = math.sin
    exp = math.exp

    i0 = max(0, int(start_s * SAMPLE_RATE))
    ilen = min(n - i0, int(dur_s * SAMPLE_RATE))
    if ilen <= 0:
        return

    att_s = min(0.028, dur_s * 0.22)
    rel_s = min(0.085, dur_s * 0.30)
    n_att = max(1, int(att_s * SAMPLE_RATE))
    n_rel = max(1, int(rel_s * SAMPLE_RATE))

    # Precompute harmonic weights (blend of saw 1/k and triangle 1/k^2 with natural rolloff)
    harmonics = []
    max_k = min(10, int(12000.0 / max(freq_hz, 1.0)))
    for k in range(1, max_k + 1):
        saw_w = 1.0 / k
        tri_w = (1.0 / (k * k)) if (k % 2 == 1) else 0.0
        w = (0.68 * saw_w + 0.32 * tri_w) * exp(-0.14 * (k - 1))
        harmonics.append((k, w))

    phase = 0.0
    for j in range(ilen):
        t_local = j * dt
        # Gentle brass vibrato on sustained notes
        vib = 1.0 + (0.0032 * sin(two_pi * 5.3 * t_local) * min(1.0, t_local / 0.22) if vibrato else 0.0)
        phase += two_pi * freq_hz * vib * dt

        if j < n_att:
            env = 0.5 - 0.5 * math.cos(math.pi * (j / n_att))
        elif j > ilen - n_rel:
            rem = ilen - j
            env = 0.5 - 0.5 * math.cos(math.pi * (rem / n_rel))
        else:
            env = 1.0

        # Subtle sustain taper
        env *= 0.72 + 0.28 * exp(-t_local * 1.6)
        # Brass brightness bloom on note onset
        bright_open = min(1.0, t_local / 0.035)

        sample = 0.0
        for k, w in harmonics:
            hw = w * (1.0 if k <= 2 else (0.35 + 0.65 * bright_open))
            sample += hw * sin(k * phase)

        buf[i0 + j] += amp * env * sample


def synth_victory_fanfare(_rng):
    """6. victory_fanfare.wav (~2.3s): brass C-E-G-C5 arpeggio into sustained C major chord."""
    n = round(2.30 * SAMPLE_RATE)
    out = [0.0] * n

    c3, g3 = 130.81, 196.00
    c4, e4, g4, c5 = 261.63, 329.63, 392.00, 523.25

    # Uplifting C4 -> E4 -> G4 arpeggio pickup
    _add_brass_note(out, 0.02, 0.21, c4, 0.52, vibrato=False)
    _add_brass_note(out, 0.21, 0.21, e4, 0.56, vibrato=False)
    _add_brass_note(out, 0.40, 0.22, g4, 0.62, vibrato=False)

    # Grand C5 arrival + full sustained C-Major brass ensemble chord
    _add_brass_note(out, 0.61, 1.60, c5, 0.58, vibrato=True)
    _add_brass_note(out, 0.61, 1.60, g4, 0.40, vibrato=True)
    _add_brass_note(out, 0.61, 1.60, e4, 0.38, vibrato=True)
    _add_brass_note(out, 0.61, 1.60, c4, 0.42, vibrato=True)
    _add_brass_note(out, 0.61, 1.60, g3, 0.32, vibrato=False)
    _add_brass_note(out, 0.61, 1.60, c3, 0.38, vibrato=False)

    # Gentle warm brass low-pass & concert hall reflections
    out = _one_pole_lowpass(out, 2800.0)
    out = _multi_tap_reverb(out, [(0.053, 0.22), (0.117, 0.14), (0.193, 0.08)])
    return _apply_edge_envelope(out, attack_s=0.008, release_s=0.090)


def _add_foghorn_note(buf, start_s, dur_s, freq_hz, amp, end_droop=0.0):
    """Deep naval diaphone foghorn voice dominated by rich odd harmonics."""
    n = len(buf)
    dt = 1.0 / SAMPLE_RATE
    two_pi = 2.0 * math.pi
    sin = math.sin
    exp = math.exp

    i0 = max(0, int(start_s * SAMPLE_RATE))
    ilen = min(n - i0, int(dur_s * SAMPLE_RATE))
    if ilen <= 0:
        return

    n_att = max(1, int(min(0.055, dur_s * 0.25) * SAMPLE_RATE))
    n_rel = max(1, int(min(0.110, dur_s * 0.32) * SAMPLE_RATE))

    # Rich odd harmonics (1, 3, 5, 7, 9, 11) + subtle warm 2nd/4th body + sub-octave touch
    partials = [
        (0.5, 0.18),
        (1.0, 1.00),
        (2.0, 0.16),
        (3.0, 0.62),
        (4.0, 0.08),
        (5.0, 0.38),
        (7.0, 0.23),
        (9.0, 0.13),
        (11.0, 0.07),
    ]

    p_a = 0.0
    p_b = 0.4
    for j in range(ilen):
        u = j / max(1, ilen)
        droop = 1.0 - end_droop * (u ** 2.4)
        f_inst = freq_hz * droop
        # Slight dual-horn maritime detune (+ / - 0.28 Hz)
        p_a += two_pi * (f_inst - 0.28) * dt
        p_b += two_pi * (f_inst + 0.28) * dt

        if j < n_att:
            env = 0.5 - 0.5 * math.cos(math.pi * (j / n_att))
        elif j > ilen - n_rel:
            rem = ilen - j
            env = 0.5 - 0.5 * math.cos(math.pi * (rem / n_rel))
        else:
            env = 1.0
        env *= 0.82 + 0.18 * exp(-j * dt * 1.4)

        s = 0.0
        for mult, weight in partials:
            s += weight * (0.55 * sin(mult * p_a) + 0.45 * sin(mult * p_b))
        buf[i0 + j] += amp * env * s


def synth_defeat_horn(rng):
    """7. defeat_horn.wav (~1.8s): deep naval foghorn minor fall (G2 -> Eb2 -> C2) with rich odd harmonics."""
    n = int(1.80 * SAMPLE_RATE)
    out = [0.0] * n

    g2 = 98.00
    eb2 = 77.78
    c2 = 65.41

    _add_foghorn_note(out, 0.02, 0.48, g2, 0.62, end_droop=0.008)
    _add_foghorn_note(out, 0.46, 0.48, eb2, 0.66, end_droop=0.010)
    _add_foghorn_note(out, 0.90, 0.86, c2, 0.74, end_droop=0.028)

    # Subtle breathy harbor fog air resonance
    air = _one_pole_lowpass([rng.uniform(-1.0, 1.0) for _ in range(n)], 320.0)
    for i in range(n):
        t = i / SAMPLE_RATE
        air_env = math.sin(math.pi * min(1.0, t / 1.78)) * 0.06
        out[i] += air[i] * air_env

    out = _one_pole_lowpass(out, 980.0)
    out = _multi_tap_reverb(out, [(0.079, 0.24), (0.167, 0.15)])
    return _apply_edge_envelope(out, attack_s=0.015, release_s=0.095)


def synth_ocean_ambient(rng):
    """8. ocean_ambient.wav (~4.0s): gentle, seamlessly loopable slow-modulated pink/brown surf waves."""
    loop_s = 4.00
    xfade_s = 1.00
    n_out = int(loop_s * SAMPLE_RATE)
    n_xfade = int(xfade_s * SAMPLE_RATE)
    n_total = n_out + n_xfade
    two_pi = 2.0 * math.pi
    sin = math.sin
    cos = math.cos

    # Paul Kellet 3-pole pink-like noise + leaky integrator brown-noise warmth
    pink = [0.0] * n_total
    brown = [0.0] * n_total
    b0 = b1 = b2 = 0.0
    br = 0.0
    for i in range(n_total):
        w = rng.uniform(-1.0, 1.0)
        b0 = 0.99765 * b0 + w * 0.0990460
        b1 = 0.96300 * b1 + w * 0.2965164
        b2 = 0.57000 * b2 + w * 1.0526913
        p = (b0 + b1 + b2 + w * 0.1848) * 0.22
        br = 0.988 * br + w * 0.028
        pink[i] = p
        brown[i] = br

    deep_swell = _one_pole_lowpass(brown, 155.0)
    mid_surf = _one_pole_highpass(_one_pole_lowpass(pink, 880.0), 170.0)
    foam_air = _one_pole_highpass(_one_pole_lowpass(pink, 2100.0), 650.0)

    # Modulate with harmonics of the 4.0s loop period so wave cycles align naturally
    raw = [0.0] * n_total
    for i in range(n_total):
        t = i / SAMPLE_RATE
        swell_mod = 0.62 + 0.26 * sin(two_pi * 0.25 * t) + 0.12 * sin(two_pi * 0.50 * t + 0.9)
        crest = 0.50 + 0.50 * sin(two_pi * 0.25 * t - 0.55)
        foam_mod = 0.22 + 0.58 * (crest * crest) + 0.14 * sin(two_pi * 0.50 * t + 0.3)
        raw[i] = 0.85 * deep_swell[i] * swell_mod + 0.62 * mid_surf[i] * foam_mod + 0.22 * foam_air[i] * (crest ** 3)

    # Seamless raised-cosine loop crossfade: out[N-1] = raw[N-1] meets out[0] = raw[N] continuously
    out = [0.0] * n_out
    for i in range(n_xfade):
        alpha = 0.5 - 0.5 * cos(math.pi * (i / n_xfade))
        out[i] = (1.0 - alpha) * raw[n_out + i] + alpha * raw[i]
    for i in range(n_xfade, n_out):
        out[i] = raw[i]

    # Remove any DC offset before normalization
    mean_val = sum(out) / len(out)
    return [s - mean_val for s in out]


# ---------------------------------------------------------------------------
# Entry Point
# ---------------------------------------------------------------------------

def main():
    repo_root = pathlib.Path(__file__).resolve().parent.parent
    meshes_dir = repo_root / "Content" / "Meshes"
    audio_dir = repo_root / "Content" / "Audio"
    os.makedirs(meshes_dir, exist_ok=True)
    os.makedirs(audio_dir, exist_ok=True)

    mesh_builders = [
        ("Carrier.obj", "Carrier", build_carrier),
        ("Battleship.obj", "Battleship", build_battleship),
        ("Cruiser.obj", "Cruiser", build_cruiser),
        ("Submarine.obj", "Submarine", build_submarine),
        ("Destroyer.obj", "Destroyer", build_destroyer),
        ("BuoyMarker.obj", "BuoyMarker", build_buoy_marker),
        ("Projectile.obj", "Projectile", build_projectile),
        ("ExplosionSphere.obj", "ExplosionSphere", build_explosion_sphere),
    ]

    print("Generating 3D static meshes in Content\\Meshes\\ ...")
    for filename, obj_name, builder in mesh_builders:
        mesh = builder()
        out_path = meshes_dir / filename
        mesh.write_obj(out_path, obj_name)
        bx, by, bz = mesh.bounds()
        size_kb = out_path.stat().st_size / 1024.0
        print(
            f"  [OBJ] {filename:<20s} | tris={len(mesh.faces):4d} | "
            f"X=[{bx[0]:6.3f},{bx[1]:6.3f}] (L={bx[1]-bx[0]:.3f}) | "
            f"Y=[{by[0]:6.3f},{by[1]:6.3f}] | "
            f"Z=[{bz[0]:6.3f},{bz[1]:6.3f}] (W={bz[1]-bz[0]:.3f}) | {size_kb:6.1f} KB"
        )

    rng = random.Random(42)
    audio_builders = [
        ("cannon_fire.wav", synth_cannon_fire),
        ("water_splash.wav", synth_water_splash),
        ("explosion_hit.wav", synth_explosion_hit),
        ("ship_sinking.wav", synth_ship_sinking),
        ("sonar_ping.wav", synth_sonar_ping),
        ("victory_fanfare.wav", synth_victory_fanfare),
        ("defeat_horn.wav", synth_defeat_horn),
        ("ocean_ambient.wav", synth_ocean_ambient),
    ]

    print("Generating 16-bit 44100 Hz PCM audio in Content\\Audio\\ ...")
    for filename, synth_fn in audio_builders:
        samples = synth_fn(rng)
        out_path = audio_dir / filename
        _write_wav_mono16(out_path, samples, peak=PEAK_NORMALIZE)
        dur_s = len(samples) / SAMPLE_RATE
        size_kb = out_path.stat().st_size / 1024.0
        print(f"  [WAV] {filename:<20s} | {dur_s:4.2f}s ({len(samples):6d} samples) | {size_kb:6.1f} KB")

    print("Asset generation complete.")


if __name__ == "__main__":
    main()
