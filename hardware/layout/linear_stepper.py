"""15 mm micro linear stepper on a bent steel bracket (as on the VCR cover).

    build_linear_stepper(name, origin=(0, 0, 0), facing=+1, parent=None,
                         collection=None, leads=False) -> Empty

Local frame in millimetres: X along the lead screw, from the motor face
(X = 0) into the bracket; the can sits at X < 0. Y = 0 is the screw axis in
plan (-Y is the open front edge of the base, +Y carries the screw ears and the
terminal board), Z = 0 the underside of the bracket base. facing=-1 turns the
motor 180 degrees about Z (screw pointing to -X). leads=True adds short stubs of
the four motor leads at the terminal board (the full leads are drawn by
harness.py/cables.py in the layout, so the layout keeps leads=False). Tags:
  [MEAS]     measured by the user from photos with a tape (about +-2 mm)
  [PHOTO]    read from close-up photos of one motor (2026-11-25), about +-0.5 mm
             for small features; shapes are simplified
  [TYP]      typical for 15 mm can-stack linear steppers (CHIHAI SM15xx class)
  [ASSUMED]  estimate for appearance only
No carriage/slider is fitted, as on the real motors.
"""
import math

import bpy
import bmesh

from fdd_model import _boolean, _box, _cyl, _v

BRACKET_L = 61.0        # [MEAS] motor face to the outside of the end flange
BRACKET_W = 10.0        # [ASSUMED] base strip width
BRACKET_T = 0.8         # [TYP] bent steel sheet
EAR = (6.0, 4.5)        # [ASSUMED] screw ear length (X) and reach beyond the base (Y)
EAR_X = (12.0, 47.0)    # [MEAS] screw positions along the bracket
END_FLANGE_H = 13.0     # [PHOTO] approx.: bushing hole a little above mid-height
CAN_D, CAN_L = 15.0, 12.0          # [TYP] can-stack diameter, [MEAS] length
AXIS_Z = BRACKET_T + CAN_D / 2      # screw axis height above the cover
SCREW_D = 3.0           # [TYP, PHOTO] lead screw outer diameter
SCREW_LEAD = 2.5        # [PHOTO] about 23-24 turns over 58 mm of screw: coarse, worm-like
THREAD_DEPTH = 0.45     # [ASSUMED] crest to root
BUSH_D, BUSH_L = 5.0, 2.0          # [MEAS] black end bushing
SCREW_HEAD = (5.5, 1.8)            # [ASSUMED] mounting screw head d x h

# [PHOTO] front edge of the base: a shallow recess ending in a slope, then a hole
RECESS_X = (44.5, 50.5, 54.0)      # recess start, slope start, slope end (back at full width)
RECESS_DEPTH = 2.8
BASE_HOLE = (55.5, 1.5)            # x, diameter; centred RECESS_DEPTH from the front edge
# [PHOTO] end flange: small notch at the top, wider cut-out at the bottom
FLANGE_TOP_NOTCH = (1.5, 1.0)      # width (Y), depth (Z)
FLANGE_BOTTOM_CUT = (3.0, 1.3)     # width (Y), height (Z)
# [PHOTO] motor-end plate: arch (straight sides, round top concentric with the can), two holes
MOTOR_PLATE_HOLES = ((3.3, 4.0), (-3.3, 4.0), 1.2)   # (y, z above the axis) x2, diameter
BASE_SLOT = (1.2, 2.2, -4.6, -1.9)  # [PHOTO] slot in the base in front of the plate: x0, x1, y0, y1
# [PHOTO] can rear cap: crimped rim with notches, an embossed circle and a three-fold pattern
# (120 degrees): three double ridges from the centre, three pads between them, two rivets
CAP_RIM = (6.6, 7.5, 0.25)         # inner r, outer r, height
RIM_NOTCHES = 8                    # notches between the crimp tabs
CAP_CIRCLE = (5.9, 6.2, 0.15)      # embossed circle: inner r, outer r, height
SPOKE_ANGLES = (0, 120, 240)       # degrees, seen from the rear: 0 = right, 90 = up
PAD_ANGLES = (60, 180, 300)
PAD_R = (2.0, 5.1)                 # pad inner/outer radius
PAD_HALF = 25                      # pad half-angle, degrees
PAD_H = 0.3
TAB = (3.0, 2.6, 0.6)              # length (X), width, height above the can
PAD_PITCH = 2.5                    # [ASSUMED] solder pads on the terminal board
LEAD_COLORS = ("red", "yellow", "black", "black")   # [PHOTO] top to bottom at the board
LEAD_D, LEAD_STUB = 1.0, 16.0      # [TYP] wire d, [ASSUMED] stub length

COLORS = {
    "steel": (0.75, 0.76, 0.78, 1),
    "can": (0.8, 0.81, 0.83, 1),
    "brass": (0.8, 0.62, 0.25, 1),
    "black": (0.03, 0.03, 0.03, 1),
    "pcb": (0.75, 0.4, 0.1, 1),
    "screw": (0.85, 0.85, 0.87, 1),
    "solder": (0.78, 0.78, 0.76, 1),
    "wire_red": (0.75, 0.1, 0.25, 1),
    "wire_yellow": (0.85, 0.8, 0.15, 1),
    "wire_black": (0.02, 0.02, 0.02, 1),
}


# ---- geometry helpers (mm) ------------------------------------------------------
def _prism(bm, outline, axis, a0, a1):
    """Extrude a closed outline: axis "Z" takes (x, y) points, axis "X" takes (y, z)."""
    def v(p, a):
        return _v(p[0], p[1], a) if axis == "Z" else _v(a, p[0], p[1])
    lo = [bm.verts.new(v(p, a0)) for p in outline]
    hi = [bm.verts.new(v(p, a1)) for p in outline]
    bm.faces.new(lo[::-1])
    bm.faces.new(hi)
    n = len(outline)
    for i in range(n):
        j = (i + 1) % n
        bm.faces.new((lo[i], lo[j], hi[j], hi[i]))


def _ring_x(bm, x0, x1, r_in, r_out, seg=48):
    """Annulus around the X axis at the can (y = 0, z = AXIS_Z)."""
    rows = []
    for x in (x0, x1):
        for r in (r_in, r_out):
            rows.append([bm.verts.new(_v(x, r * math.cos(2 * math.pi * k / seg),
                                         AXIS_Z + r * math.sin(2 * math.pi * k / seg))) for k in range(seg)])
    i0, o0, i1, o1 = rows
    for k in range(seg):
        m = (k + 1) % seg
        for a, b in ((o0, o1), (i1, i0), (o1, i1), (i0, o0)):
            bm.faces.new((a[k], a[m], b[m], b[k]))


def _threaded_rod(bm, x0, x1, d, lead, depth, seg=36):
    """Single-start trapezoidal thread built as a strip wound along the helix.

    Each profile corner traces a helix, so the crease edges Freestyle draws are
    continuous helical lines. Vertices beyond the ends are clamped to x0..x1.
    """
    r_out, r_root = d / 2, d / 2 - depth
    profile = [(0.0, r_out), (0.38 * lead, r_out), (0.5 * lead, r_root), (0.88 * lead, r_root)]
    turns = int(math.ceil((x1 - x0) / lead)) + 2
    n = turns * seg
    grid = []
    for k in range(n):
        t = 2 * math.pi * k / seg
        base = x0 - lead + lead * k / seg
        row = []
        for px, r in profile:
            x = min(max(base + px, x0), x1)
            row.append(bm.verts.new(_v(x, r * math.cos(t), AXIS_Z + r * math.sin(t))))
        grid.append(row)
    for k in range(n - 1):
        a, b = grid[k], grid[k + 1]
        for j in range(3):
            bm.faces.new((a[j], b[j], b[j + 1], a[j + 1]))
        if k + seg + 1 < n:                       # last flank joins the next turn's crest
            c, dnx = grid[k + seg], grid[k + seg + 1]
            bm.faces.new((a[3], b[3], dnx[0], c[0]))
    bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-7)
    for x in (x0, x1):                             # end discs
        _cyl(bm, x, 0, AXIS_Z, d, 0.02, axis="X", seg=seg)


# ---- parts ------------------------------------------------------------------------
def _base(bm):
    h = BRACKET_W / 2
    xa, xb, xc = RECESS_X
    outline = [(0, -h), (xa, -h), (xa, -h + RECESS_DEPTH), (xb, -h + RECESS_DEPTH), (xc, -h),
               (BRACKET_L, -h), (BRACKET_L, h), (0, h)]
    _prism(bm, outline, "Z", 0, BRACKET_T)                  # base with the front recess
    bmesh.ops.triangulate(bm, faces=bm.faces[:])


def _base_slot(bm):
    x0, x1, y0, y1 = BASE_SLOT
    _box(bm, x0, y0, -0.5, x1, y1, BRACKET_T + 0.5)


def _base_cut(bm):
    _cyl(bm, BASE_HOLE[0], -BRACKET_W / 2 + RECESS_DEPTH, BRACKET_T / 2, BASE_HOLE[1], BRACKET_T + 1, seg=16)


def _flanges(bm):
    h = BRACKET_W / 2
    r = CAN_D / 2                                                                  # motor plate: arch
    arch = [(-r, BRACKET_T), (r, BRACKET_T)] + [(r * math.cos(math.pi * k / 24), AXIS_Z + r * math.sin(math.pi * k / 24))
                                               for k in range(25)]
    _prism(bm, arch, "X", 0, BRACKET_T)
    _box(bm, BRACKET_L - BRACKET_T, -h - 1, BRACKET_T, BRACKET_L, h + 1, END_FLANGE_H + BRACKET_T)


def _flange_hole(bm):
    _cyl(bm, BRACKET_L - BRACKET_T / 2, 0, AXIS_Z, BUSH_D, BRACKET_T + 1, axis="X", seg=24)


def _motor_plate_holes(bm):
    (y1, z1), (y2, z2), d = MOTOR_PLATE_HOLES
    for y, z in ((y1, z1), (y2, z2)):
        _cyl(bm, BRACKET_T / 2, y, AXIS_Z + z, d, BRACKET_T + 1, axis="X", seg=12)


def _flange_top_notch(bm):
    nw, nd = FLANGE_TOP_NOTCH
    top = END_FLANGE_H + BRACKET_T
    _box(bm, BRACKET_L - BRACKET_T - 0.5, 1.0, top - nd, BRACKET_L + 0.5, 1.0 + nw, top + 0.5)


def _flange_bottom_cut(bm):
    cw, ch = FLANGE_BOTTOM_CUT
    _box(bm, BRACKET_L - BRACKET_T - 0.5, -cw / 2 - 0.5, BRACKET_T - 0.01,
         BRACKET_L + 0.5, cw / 2 - 0.5, BRACKET_T + ch)


def _ears(bm):
    h = BRACKET_W / 2
    for x in EAR_X:
        _box(bm, x - EAR[0] / 2, h, 0, x + EAR[0] / 2, h + EAR[1], BRACKET_T)


def _can(bm):
    _cyl(bm, -CAN_L / 2, 0, AXIS_Z, CAN_D, CAN_L, axis="X")


def _rear(r, deg):
    """Point on the rear cap seen from behind (+Y is on the left, +Z up) -> (y, z)."""
    a = math.radians(deg)
    return (-r * math.cos(a), AXIS_Z + r * math.sin(a))


def _arc_ring(bm, x0, x1, r_in, r_out, a0, a1, seg):
    """Ring sector around the X axis between angles a0..a1 (degrees, rear view)."""
    pts = [_rear(r_out, a0 + (a1 - a0) * k / seg) for k in range(seg + 1)]
    pts += [_rear(r_in, a1 - (a1 - a0) * k / seg) for k in range(seg + 1)]
    _prism(bm, pts if _ccw(pts) else pts[::-1], "X", x0, x1)


def _can_details(bm):
    """Rear cap (crimped rim, embossed circle, three-fold stamping, rivets) and side tabs."""
    x0 = -CAN_L
    r_in, r_out, rim_h = CAP_RIM
    step = 360 / RIM_NOTCHES
    for i in range(RIM_NOTCHES):                       # rim as crimp tabs with notches between
        a = i * step + 8
        _arc_ring(bm, x0 - rim_h, x0, r_in, r_out, a, a + step - 8, 6)
    c_in, c_out, c_h = CAP_CIRCLE
    _ring_x(bm, x0 - c_h, x0, c_in, c_out)
    for ang in SPOKE_ANGLES:                           # double ridges from the centre
        for off in (-0.45, 0.45):
            a, rr = math.radians(ang), (0.9, 5.4)
            nx, ny = -math.sin(a) * off, math.cos(a) * off
            quad = []
            for r0, w in ((rr[0], -0.18), (rr[1], -0.18), (rr[1], 0.18), (rr[0], 0.18)):
                u = r0 * math.cos(a) + nx - math.sin(a) * w
                v = r0 * math.sin(a) + ny + math.cos(a) * w
                quad.append((-u, AXIS_Z + v))
            _prism(bm, quad if _ccw(quad) else quad[::-1], "X", x0 - PAD_H, x0)
    for ang in PAD_ANGLES:                             # pads between the ridges
        _arc_ring(bm, x0 - PAD_H, x0, PAD_R[0], PAD_R[1], ang - PAD_HALF, ang + PAD_HALF, 10)
    for ang, r in ((90, 5.4), (270, 5.6)):             # rivets
        y, z = _rear(r, ang)
        _cyl(bm, x0 - PAD_H / 2, y, z, 1.2, PAD_H, axis="X", seg=12)
    tl, tw, th = TAB
    r = CAN_D / 2
    _box(bm, x0 + 1, -r - th, AXIS_Z - tw / 2, x0 + 1 + tl, -r + 0.5, AXIS_Z + tw / 2)   # front tab
    _box(bm, x0 + 1, -tw / 2, AXIS_Z + r - 0.5, x0 + 1 + tl, tw / 2, AXIS_Z + r + th)    # top tab


def _ccw(pts):
    return sum(a[0] * b[1] - b[0] * a[1] for a, b in zip(pts, pts[1:] + pts[:1])) > 0


def _screw(bm):
    _threaded_rod(bm, 0.0, BRACKET_L - BRACKET_T, SCREW_D, SCREW_LEAD, THREAD_DEPTH)


def _bush(bm):     # sits in the end-flange hole and shows on its outer face
    x0, x1 = BRACKET_L - BRACKET_T - BUSH_L, BRACKET_L + 0.3
    _cyl(bm, (x0 + x1) / 2, 0, AXIS_Z, BUSH_D, x1 - x0, axis="X", seg=20)


def _pcb(bm):     # terminal board on the side of the can
    _box(bm, -CAN_L + 2, CAN_D / 2, AXIS_Z - 5, -2, CAN_D / 2 + 1.6, AXIS_Z + 5)


def _pad_z(i):
    return AXIS_Z + (1.5 - i) * PAD_PITCH


def _solder(bm):
    for i in range(4):
        _box(bm, -5.5, CAN_D / 2 + 1.6, _pad_z(i) - 0.7, -3.5, CAN_D / 2 + 2.2, _pad_z(i) + 0.7)


def _lead(i):
    def build(bm):
        y = CAN_D / 2 + 2.2 + LEAD_D / 2
        _cyl(bm, -4.5 - LEAD_STUB / 2, y, _pad_z(i), LEAD_D, LEAD_STUB, axis="X", seg=12)
    return build


def _heads(bm):
    for x in EAR_X:
        _cyl(bm, x, BRACKET_W / 2 + EAR[1] / 2, BRACKET_T + SCREW_HEAD[1] / 2,
             SCREW_HEAD[0], SCREW_HEAD[1], seg=16)


# part -> (builder, cutter(s) or None, material key, only with leads); several
# cutters are applied one after another (overlapping cutters in one mesh break
# the exact Boolean)
PARTS = {"bracket": (_base, (_base_cut, _base_slot), "steel", False),
         "bracket_flanges": (_flanges, (_flange_hole, _flange_top_notch, _flange_bottom_cut, _motor_plate_holes), "steel", False),
         "bracket_ears": (_ears, None, "steel", False),
         "can": (_can, None, "can", False),
         "can_details": (_can_details, None, "can", False),
         "screw": (_screw, None, "brass", False),
         "bush": (_bush, None, "black", False),
         "pcb": (_pcb, None, "pcb", False),
         "solder": (_solder, None, "solder", False),
         "heads": (_heads, None, "screw", False)}
for _i, _c in enumerate(LEAD_COLORS):
    PARTS[f"lead{_i + 1}"] = (_lead(_i), None, f"wire_{_c}", True)
_MESHES = {}


def _mesh(part):
    me = _MESHES.get(part)
    try:
        if me is not None:
            me.name
            return me
    except ReferenceError:
        pass
    build, cut, _, _ = PARTS[part]
    bm = bmesh.new()
    build(bm)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces[:])
    if cut is None:
        me = bpy.data.meshes.new("stepper_" + part)
        bm.to_mesh(me)
    else:
        for i, cutter in enumerate(cut if isinstance(cut, tuple) else (cut,)):
            cbm = bmesh.new()
            cutter(cbm)
            bmesh.ops.recalc_face_normals(cbm, faces=cbm.faces[:])
            me = _boolean(bm, cbm, "stepper_" + part)
            cbm.free()
            if i < (len(cut) - 1 if isinstance(cut, tuple) else 0):
                bm.free()
                bm = bmesh.new()
                bm.from_mesh(me)
                bpy.data.meshes.remove(me)
    bm.free()
    me.materials.clear()
    me.materials.append(None)   # one slot, filled per object
    _MESHES[part] = me
    return me


def _material(key):
    name = "stepper_" + key
    m = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    m.diffuse_color = COLORS[key]
    return m


def build_linear_stepper(name, origin=(0.0, 0.0, 0.0), facing=1, parent=None, collection=None, leads=False):
    coll = collection or bpy.context.scene.collection
    root = bpy.data.objects.new(name, None)
    root.empty_display_size = 0.005
    coll.objects.link(root)
    if parent is not None:
        root.parent = parent
    root.location = _v(*origin)
    root.rotation_euler.z = 0.0 if facing > 0 else math.pi
    for part, (_, _, key, lead_only) in PARTS.items():
        if lead_only and not leads:
            continue
        obj = bpy.data.objects.new(f"{name}.{part}", _mesh(part))
        coll.objects.link(obj)
        obj.parent = root
        obj.material_slots[0].link = "OBJECT"
        obj.material_slots[0].material = _material(key)
    return root
