#!/usr/bin/env python3
"""Contact sheet of a pc_run.sh folder's host_shot_*.png: sheet.py <folder> <out.png> [columns]. Needs Pillow."""
import glob
import re
import sys

from PIL import Image

W, H = 480, 270
columns = int(sys.argv[3]) if len(sys.argv) > 3 else 4
shots = sorted(glob.glob(sys.argv[1] + '/host_shot_*.png'), key=lambda p: int(re.findall(r'\d+', p)[-1]))
sheet = Image.new('RGB', (W * columns, H * max(1, (len(shots) + columns - 1) // columns)))
for i, path in enumerate(shots):
    sheet.paste(Image.open(path).convert('RGB').resize((W, H)), (i % columns * W, i // columns * H))
sheet.save(sys.argv[2])
print(len(shots), 'shots')
