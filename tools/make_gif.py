#!/usr/bin/env python3
"""Turn frames from `tools/cyd.py anim:...` into a GIF, doubled in size with sharp pixels.

    python3 tools/make_gif.py FRAME_DIR OUT.gif [MS_PER_FRAME]

Needs Pillow (the system python has it; the PlatformIO one doesn't).
"""
import sys
from pathlib import Path

from PIL import Image

frames_dir, out = Path(sys.argv[1]), Path(sys.argv[2])
ms = int(sys.argv[3]) if len(sys.argv) > 3 else 40
frames = [Image.open(p).convert("RGB") for p in sorted(frames_dir.glob("frame*.png"))]
frames = [f.resize((f.width * 2, f.height * 2), Image.NEAREST) for f in frames]
# One palette for every frame, so still parts don't shimmer.
sheet = Image.new("RGB", (frames[0].width, frames[0].height * min(8, len(frames))))
for i, f in enumerate(frames[:: max(1, len(frames) // 8)][:8]):
    sheet.paste(f, (0, i * f.height))
pal = sheet.quantize(colors=255, method=Image.Quantize.MEDIANCUT)
q = [f.quantize(palette=pal, dither=Image.Dither.NONE) for f in frames]
q[0].save(out, save_all=True, append_images=q[1:], duration=ms, loop=0, optimize=False, disposal=1)
print(f"{out}: {len(q)} frames, {out.stat().st_size // 1024} KB")
