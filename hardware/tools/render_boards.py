#!/usr/bin/env python3
"""Render the populated boards for the README (docs/img/).

For every board it copies the .kicad_pcb to a temporary directory, attaches the
models from hardware/lib/3d to footprints that carry no model (the ESP32 dev
board; the DRV8833 breakout on boards generated before its footprint got the
model), points `${KIPRJMOD}/../lib/3d` at that folder, because the copy has no
project directory, and runs `kicad-cli pcb render`. The board files are never
modified.

Usage: render_boards.py [--turntable] [board ...]
  default   <board>-top.png (straight down) and <board>-angle.png (3/4 view)
  --turntable   also <board>-turn.gif, one slow turn around the vertical axis
Requires kicad-cli (KiCad 10) and, for --turntable, ffmpeg. Run
gen_module_models.py and gen_drv8833_model.py first if hardware/lib/3d is missing.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HARDWARE = Path(__file__).resolve().parent.parent
OUT = HARDWARE.parent / "docs" / "img"
MODELS = HARDWARE / "lib" / "3d"
BOARDS = ["mainboard", "fdd-module", "actuator-module", "panel"]
K3D = "${KICAD10_3DMODEL_DIR}"
SOCKET = K3D + "/Connector_PinSocket_2.54mm.3dshapes/PinSocket_1x19_P2.54mm_Vertical.step"
WROOM = K3D + "/RF_Module.3dshapes/ESP32-WROOM-32.step"
MICRO_USB = K3D + "/Connector_USB.3dshapes/USB_Micro-B_Molex_47346-0001.step"
# footprint name -> list of (model path, offset x y z in mm, rotate z in degrees, scale).
# The dev board is two official 1x19 sockets, the official ESP32-WROOM-32 module and
# a micro-USB connector on a plain carrier box from gen_module_models.py; the DRV8833
# breakout is the detailed model from gen_drv8833_model.py (no official models exist).
ATTACH = {
    "ESP32_DevKitC_38_W24.85mm": [
        (str(MODELS / "esp32-devkitc-38-carrier.wrl"), (0, 0, 0), 0, 0.3937),
        (SOCKET, (0, 0, 0), 0, 1),
        (SOCKET, (24.85, 0, 0), 0, 1),
        (WROOM, (12.7, 8.2, 10.1), 0, 1),
        (MICRO_USB, (12.7, 50.5, 10.1), 0, 1),
    ],
    "DRV8833_Module_2x6_W15.24mm": [(str(MODELS / "drv8833-module.wrl"), (0, 0, 0), 0, 0.3937)],
}
KICAD_3D = "/Applications/KiCad/KiCad.app/Contents/SharedSupport/3dmodels"
TURN_FRAMES = 24


def kicad_cli():
    return shutil.which("kicad-cli") or "/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli"


def attach_models(text):
    """Insert a (model ...) into every footprint named in ATTACH."""
    for name, models in ATTACH.items():
        model = "".join(
            f'\t(model "{path}" (offset (xyz {o[0]} {-o[1]} {o[2]})) '
            f'(scale (xyz {k} {k} {k})) (rotate (xyz 0 0 {rot})))\n'
            for path, o, rot, k in models)
        pos = 0
        while True:
            m = re.compile(r'\(footprint "surrklank:%s"' % re.escape(name)).search(text, pos)
            if not m:
                break
            depth, i = 0, m.start()
            while True:  # match parentheses outside quoted strings
                c = text[i]
                if c == '"':
                    i = text.index('"', i + 1)
                elif c == "(":
                    depth += 1
                elif c == ")":
                    depth -= 1
                    if depth == 0:
                        break
                i += 1
            if "(model" in text[m.start():i]:
                pos = i
                continue
            text = text[:i] + model + text[i:]
            pos = i + len(model)
    return text


def render(pcb, out, *, rotate="0,0,0", side="top", width=1600, height=1100, zoom="1", floor=True, quality="high"):
    env = dict(os.environ, KICAD10_3DMODEL_DIR=KICAD_3D)
    subprocess.run([kicad_cli(), "pcb", "render", "--side", side, "--quality", quality,
                    "--background", "opaque",
                    *(["--floor"] if floor else []), "--rotate", rotate, "--zoom", zoom,
                    "--width", str(width), "--height", str(height),
                    "-o", str(out), str(pcb)], check=True, env=env,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def main():
    args = sys.argv[1:]
    turntable = "--turntable" in args
    boards = [a for a in args if not a.startswith("--")] or BOARDS
    OUT.mkdir(parents=True, exist_ok=True)
    for board in boards:
        src = HARDWARE / board / f"surrklank-{board}.kicad_pcb"
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            pcb = work / src.name
            pcb.write_text(attach_models(src.read_text()).replace("${KIPRJMOD}/../lib/3d", str(MODELS)))
            render(pcb, OUT / f"{board}-top.png", floor=False, quality="basic")
            render(pcb, OUT / f"{board}-angle.png", rotate="-50,0,25")
            if turntable:
                for n in range(TURN_FRAMES):
                    render(pcb, work / f"f{n:02d}.png", rotate=f"-55,0,{n * 360 // TURN_FRAMES}",
                           width=720, height=540, zoom="0.9")
                subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-framerate", "8",
                                "-i", str(work / "f%02d.png"), "-vf",
                                "split[a][b];[a]palettegen=max_colors=96[p];[b][p]paletteuse",
                                "-loop", "0", str(OUT / f"{board}-turn.gif")], check=True)
        print("rendered", board)


main()
